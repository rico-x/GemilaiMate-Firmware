#include "GitHubOTA.h"
#include "EspHttpTransport.h"
#include "ReleaseChannel.h"
#include "ResumableDownloader.h"
#include "ca_bundle.h"
#include "common.h"
#include "semver.h"
#include <Protocol.h>
#include <esp_ota_ops.h>
#include <esp_task_wdt.h>
#include <sdkconfig.h>

// Flash erases park core 0 and slow every other task, so IDLE0 and the AsyncTCP service task (both watched by
// the 5 s task watchdog) can miss their deadline mid-update (seen twice in field coredumps). Widen the timeout for
// the update instead of unsubscribing anyone: a real hang still reboots, just later.
struct OtaWatchdogRelax {
    static constexpr uint32_t UPDATE_TIMEOUT_S = 60;
    OtaWatchdogRelax() { esp_task_wdt_init(UPDATE_TIMEOUT_S, true); }
    ~OtaWatchdogRelax() { esp_task_wdt_init(CONFIG_ESP_TASK_WDT_TIMEOUT_S, true); }
};

static_assert(gm_proto::PROTOCOL_VERSION == gm_ota::controllerProtocol,
              "Set gm_ota::controllerSeries and controllerProtocol to the GaggiMate release this display speaks to");

namespace {
bool newerRelease(const String &candidate, const String &installed) {
    const char *current = installed.c_str();
    if (installed.startsWith("v"))
        ++current;
    semver_t latest{}, running{};
    const bool newer = semver_parse(candidate.c_str(), &latest) == 0 &&
                       semver_parse(current, &running) == 0 && semver_compare(latest, running) > 0;
    semver_free(&latest);
    semver_free(&running);
    return newer;
}

bool controllerUpdate(const String &candidate, const String &installed) {
    if (candidate.length() && !gm_ota::compatibleController(candidate.c_str())) {
        ESP_LOGI("GitHubOTA", "Controller %s is outside the supported %.*s series", candidate.c_str(),
                 static_cast<int>(gm_ota::controllerSeries.size()), gm_ota::controllerSeries.data());
        return false;
    }
    return newerRelease(candidate, installed);
}
} // namespace

GitHubOTA::GitHubOTA(const String &displayVersion, bool nightly, const String &displayAsset, const String &vanillaAsset,
                     const phase_callback_t &phaseCallback, const progress_callback_t &progressCallback)
    : displayVersion(displayVersion), displayAsset(displayAsset), vanillaAsset(vanillaAsset), nightly(nightly),
      _phase_callback(phaseCallback), _progress_callback(progressCallback) {
    _wifi_client.setCACertBundle(gm_ca_bundle);
    if (vanillaAsset.length())
        vanillaRelease = Release{gm_ota::vanillaBaseVersion.data(),
                                 gm_ota::releaseDirectory(true, gm_ota::vanillaBaseVersion).c_str(), true};
}

void GitHubOTA::init() {
    _controller_ota.init([this](int progress) { _progress_callback(PHASE_CONTROLLER_FW, progress); });
}

GitHubOTA::Release GitHubOTA::checkRelease(bool controller, bool nightly) {
    if (nightly) {
        String directory = gm_ota::nightlyDirectory(controller).c_str();
        String version = get_updated_version_via_txt_file(_wifi_client, directory);
        return version.startsWith("v") ? Release{version.substring(1), directory} : Release{};
    }

    String url = String((controller ? gm_ota::controllerReleases : gm_ota::displayReleases).data()) + "latest";
    const String redirect = get_redirect_location(_wifi_client, url);
    const auto release = gm_ota::stableRelease(controller, redirect.c_str());
    return release ? Release{release->version.c_str(), release->directory.c_str()} : Release{};
}

void GitHubOTA::checkForUpdates() {
    bool channel;
    {
        std::lock_guard<std::mutex> lock(releaseMutex);
        channel = nightly;
    }
    auto display = checkRelease(false, channel);
    auto controller = checkRelease(true, channel);
    auto vanilla = channel ? checkRelease(true, false) : controller;
    std::lock_guard<std::mutex> lock(releaseMutex);
    if (vanillaAsset.length() && vanilla.version.length() && gm_ota::compatibleController(vanilla.version.c_str())) {
        vanilla.available = true;
        vanillaRelease = std::move(vanilla);
    }
    if (channel != nightly)
        return; // the channel changed during the check; the next check uses the new one
    display.available = newerRelease(display.version, displayVersion);
    displayRelease = std::move(display);
    controller.available = controllerUpdate(controller.version, controllerVersion);
    controllerRelease = std::move(controller);
}

GitHubOTA::Release GitHubOTA::getRelease(bool controller) const {
    std::lock_guard<std::mutex> lock(releaseMutex);
    return controller ? controllerRelease : displayRelease;
}

bool GitHubOTA::isUpdateAvailable(bool controller) const {
    std::lock_guard<std::mutex> lock(releaseMutex);
    return (controller ? controllerRelease : displayRelease).available;
}

void GitHubOTA::setPhase(uint8_t phase) { _phase_callback(phase); }

void GitHubOTA::update(bool controller, bool display, OtaSender *controllerLink) {
    const auto release = getRelease(controller);
    if (controller == display || !release.available || !release.directory.startsWith("https://") ||
        (controller && !controllerLink)) {
        setPhase(PHASE_FAILED);
        return;
    }

    OtaWatchdogRelax watchdogRelax;
    setPhase(controller ? PHASE_CONTROLLER_FW : PHASE_DISPLAY_FW);
    const bool ok = controller ? _controller_ota.update(controllerLink, release.directory + "board-firmware.bin")
                               : flashDisplayFirmware(release.directory + displayAsset);
    finishDisplayFlash(ok);
}

GitHubOTA::Release GitHubOTA::getVanillaRelease() const {
    std::lock_guard<std::mutex> lock(releaseMutex);
    return vanillaRelease;
}

void GitHubOTA::installVanillaDisplay() {
    const auto release = getVanillaRelease();
    if (!release.available || !release.directory.startsWith("https://")) {
        setPhase(PHASE_FAILED);
        return;
    }
    OtaWatchdogRelax watchdogRelax;
    setPhase(PHASE_DISPLAY_FW);
    finishDisplayFlash(flashDisplayFirmware(release.directory + vanillaAsset));
}

void GitHubOTA::finishDisplayFlash(bool ok) {
    setPhase(ok ? PHASE_FINISHED : PHASE_FAILED);
    if (ok) {
        // App-only OTA leaves the settings, profiles and shot history on their existing partitions.
        delay(1000);
        ESP.restart();
    }
}

void GitHubOTA::setNightly(bool enabled) {
    std::lock_guard<std::mutex> lock(releaseMutex);
    if (enabled != nightly) {
        nightly = enabled;
        displayRelease = {};
        controllerRelease = {};
    }
}

bool GitHubOTA::flashDisplayFirmware(const String &url) {
    const char *TAG = "flashDisplayFirmware";
    ESP_LOGI(TAG, "Download URL: %s", url.c_str());

    const esp_partition_t *partition = esp_ota_get_next_update_partition(nullptr);
    if (partition == nullptr) {
        ESP_LOGE(TAG, "No OTA partition available");
        return false;
    }
    esp_ota_handle_t handle = 0;
    auto abort = [&]() {
        if (handle != 0) {
            esp_ota_abort(handle);
            handle = 0;
        }
    };

    DownloadSink sink;
    // Erasing the whole image range once up front (cooperatively, in yielding slices) beats one sector erase per
    // 4 KB write: far fewer core-0 stalls during the download. Unknown size falls back to erase-as-you-go.
    sink.prepare = [&](size_t total) {
        abort();
        esp_err_t err = esp_ota_begin(partition, total > 0 ? total : OTA_WITH_SEQUENTIAL_WRITES, &handle);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "esp_ota_begin(%u) failed: %s", static_cast<unsigned>(total), esp_err_to_name(err));
            handle = 0;
        }
        return err == ESP_OK;
    };
    sink.write = [&](const uint8_t *data, size_t len) {
        if (handle == 0) {
            return false;
        }
        esp_err_t err = esp_ota_write(handle, data, len);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "esp_ota_write failed: %s", esp_err_to_name(err));
        }
        return err == ESP_OK;
    };
    sink.restart = [&]() {
        abort(); // the next full response prepares a fresh handle
        return true;
    };
    EspHttpTransport transport;
    EspDownloadEnv env;
    ResumableDownloader downloader(transport, env, url.c_str(), sink, [this](size_t received, size_t total) {
        if (total > 0 || received == 0) {
            _progress_callback(PHASE_DISPLAY_FW, total > 0 ? static_cast<int>((static_cast<uint64_t>(received) * 100) / total) : 0);
        }
    });
    if (!downloader.run() || downloader.received() == 0 || handle == 0) {
        abort();
        return false;
    }

    // esp_ota_end verifies the complete image (header, checksum, appended SHA-256) before it can be booted.
    esp_err_t err = esp_ota_end(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Image verification failed: %s", esp_err_to_name(err));
        return false;
    }
    err = esp_ota_set_boot_partition(partition);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition failed: %s", esp_err_to_name(err));
        return false;
    }
    ESP_LOGI(TAG, "Wrote %u bytes to %s", static_cast<unsigned>(downloader.received()), partition->label);
    return true;
}

void GitHubOTA::setControllerVersion(const String &version) {
    std::lock_guard<std::mutex> lock(releaseMutex);
    controllerVersion = version;
    controllerRelease.available = controllerUpdate(controllerRelease.version, controllerVersion);
}
