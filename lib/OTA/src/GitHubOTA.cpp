#include "GitHubOTA.h"
#include "ChunkReader.h"
#include "DisplayImageTarget.h"
#include "EspHttpTransport.h"
#include "GitHubReleaseList.h"
#include "ReleaseChannel.h"
#include "ResumableDownloader.h"
#include "Sha256.h"
#include "ca_bundle.h"
#include "common.h"
#include "semver.h"
#include <Protocol.h>
#include <esp_app_format.h>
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

// available: a newer verified image; blocked: a newer image this display must not install (see Release::check).
void evaluateController(GitHubOTA::Release &release, const String &installed) {
    const bool newer = newerRelease(release.version, installed);
    const bool compatible = release.check == static_cast<uint8_t>(gm_ota::ControllerCheck::Compatible);
    if (newer && !compatible)
        ESP_LOGI("GitHubOTA", "Controller %s is not installable: check %u", release.version.c_str(),
                 static_cast<unsigned>(release.check));
    release.available = newer && compatible && release.sha256.length();
    release.blocked = newer && !compatible;
}

// Newest first, one page is ~24 KB per release before filtering. GaggiMate has ~30 releases; the cap bounds the walk.
constexpr char CONTROLLER_RELEASE_LIST[] = "https://api.github.com/repos/jniebuhr/gaggimate/releases?per_page=30";
constexpr size_t RELEASE_LIST_MAX_PAGES = 5;
} // namespace

GitHubOTA::GitHubOTA(const String &displayVersion, bool nightly, const String &displayAsset, const String &vanillaAsset,
                     const phase_callback_t &phaseCallback, const progress_callback_t &progressCallback, bool separateController)
    : displayVersion(displayVersion), displayAsset(displayAsset), vanillaAsset(vanillaAsset), nightly(nightly),
      separateController(separateController), _phase_callback(phaseCallback), _progress_callback(progressCallback) {
    _wifi_client.setCACertBundle(gm_ca_bundle);
    if (vanillaAsset.length())
        vanillaRelease = Release{gm_ota::vanillaBaseVersion.data(),
                                 gm_ota::releaseDirectory(true, gm_ota::vanillaBaseVersion).c_str(), true};
}

void GitHubOTA::init() {
    _controller_ota.init([this](int progress) { _progress_callback(PHASE_CONTROLLER_FW, progress); });
}

GitHubOTA::Release GitHubOTA::locateRelease(bool controller, bool nightly) {
    Release release;
    if (nightly) {
        release.directory = gm_ota::nightlyDirectory(controller).c_str();
    } else {
        String url = String((controller ? gm_ota::controllerReleases : gm_ota::displayReleases).data()) + "latest";
        const String redirect = get_redirect_location(_wifi_client, url);
        const auto stable = gm_ota::stableRelease(controller, redirect.c_str());
        if (!stable)
            return {};
        release.version = stable->version.c_str();
        release.directory = stable->directory.c_str();
    }
    return release;
}

GitHubOTA::Release GitHubOTA::checkOfficialController(Release release, bool nightly) {
    if (release.directory.isEmpty())
        return {};
    if (nightly) {
        const String version = get_updated_version_via_txt_file(_wifi_client, release.directory);
        if (!version.startsWith("v"))
            return {};
        release.version = version.substring(1);
    }
    release.asset = gm_ota::officialControllerAsset.data();
    // The version alone does not pin the image: only listed images, checked against their SHA-256, are installed.
    release.check = static_cast<uint8_t>(gm_ota::checkController(release.version.c_str()));
    if (const auto *verified = gm_ota::findVerifiedController(release.version.c_str())) {
        release.sha256 = String(verified->sha256.data(), verified->sha256.size());
        release.protocol = verified->protocol;
    }
    return release;
}

// The GemilaiMate controller build of the same release as the display's. Releases up to v1.10.3 have none.
GitHubOTA::Release GitHubOTA::checkOwnController(Release release, bool nightly) {
    if (release.directory.isEmpty())
        return {};
    const String manifest = get_text_file(_wifi_client, release.directory + gm_ota::ownControllerManifest.data());
    const auto entry = gm_ota::ownControllerOffer(manifest.c_str(), nightly, release.version.c_str());
    if (!entry)
        return {};
    release.version = entry->version.c_str();
    release.sha256 = entry->sha256.c_str();
    release.asset = gm_ota::ownControllerAsset.data();
    release.protocol = *entry->protocol;
    release.check = static_cast<uint8_t>(release.protocol == gm_ota::controllerProtocol ? gm_ota::ControllerCheck::Compatible
                                                                                        : gm_ota::ControllerCheck::OtherProtocol);
    return release;
}

GitHubOTA::Release GitHubOTA::checkDisplay(Release release, bool nightly) {
    if (release.directory.isEmpty())
        return {};
    // The display manifest names the build and the SHA-256 of each image, so the install later gets the build shown
    // now or fails. Every channel needs it: until it is read and checked there is no display update on offer.
    const String manifest = get_text_file(_wifi_client, release.directory + "manifest.txt");
    const auto entry = gm_ota::displayOffer(manifest.c_str(), displayAsset.c_str(), nightly, release.version.c_str());
    if (!entry) {
        ESP_LOGW("GitHubOTA", "%smanifest.txt %s: no display update offered", release.directory.c_str(),
                 manifest.isEmpty() ? "not read" : "has no matching entry");
        return {};
    }
    release.version = entry->version.c_str();
    release.sha256 = entry->sha256.c_str();
    return release;
}

bool GitHubOTA::checkVanillaRelease(Release &release) {
    const auto fetchPage = [this](const std::string &url) -> std::optional<gm_ota::ReleasePage> {
        HTTPClient https;
        https.useHTTP10(true); // no chunked encoding, so the body is plain JSON
        https.setUserAgent("GemilaiMate");
        if (!https.begin(_wifi_client, url.c_str()))
            return std::nullopt;
        https.addHeader("Accept", "application/vnd.github+json");
        const char *headers[] = {"Link"};
        https.collectHeaders(headers, 1);
        const int httpCode = https.GET();
        if (httpCode != HTTP_CODE_OK) {
            ESP_LOGW("GitHubOTA", "GaggiMate release list %s: HTTP %d", url.c_str(), httpCode);
            https.end();
            return std::nullopt;
        }
        gm_ota::ChunkReader body(https.getStream(), [] { vTaskDelay(1); });
        auto releases = gm_ota::parseReleaseList(body);
        const String link = https.header("Link");
        https.end();
        if (!releases)
            return std::nullopt;
        return gm_ota::ReleasePage{std::move(*releases), gm_ota::nextPageUrl(link.c_str())};
    };
    // A later page can hold the release that fits (newer series and nightlies come first), so read them all.
    const auto releases = gm_ota::collectReleases(fetchPage, CONTROLLER_RELEASE_LIST, RELEASE_LIST_MAX_PAGES);
    if (!releases)
        return false;
    const auto version = gm_ota::vanillaVersion(*releases, vanillaAsset.c_str());
    release = Release{version.c_str(), gm_ota::releaseDirectory(true, version).c_str(), true};
    return true;
}

void GitHubOTA::checkForUpdates() {
    bool channel;
    {
        std::lock_guard<std::mutex> lock(releaseMutex);
        channel = nightly;
    }
    const auto own = locateRelease(false, channel);
    auto display = checkDisplay(own, channel);
    Release ownBuild, officialBuild;
    if (separateController) {
        ownBuild = checkOwnController(own, channel);
        officialBuild = checkOfficialController(locateRelease(true, channel), channel);
    }
    Release vanilla;
    // The release list is ~240 KB, so it is read once after start and then every few hours. Without it the previous
    // target stays: the base release after a restart, or what was found before.
    const bool vanillaDue = vanillaAsset.length() && (!vanillaChecked || millis() - lastVanillaCheck > VANILLA_CHECK_INTERVAL_MS);
    const bool vanillaFound = vanillaDue && checkVanillaRelease(vanilla);
    std::lock_guard<std::mutex> lock(releaseMutex);
    if (vanillaFound) {
        vanillaRelease = std::move(vanilla);
        vanillaChecked = true;
        lastVanillaCheck = millis();
    }
    if (channel != nightly)
        return; // the channel changed during the check; the next check uses the new one
    display.available = newerRelease(display.version, displayVersion) && display.sha256.length();
    displayRelease = std::move(display);
    ownControllerRelease = std::move(ownBuild);
    officialControllerRelease = std::move(officialBuild);
    evaluateControllers();
}

void GitHubOTA::evaluateControllers() {
    controllerRelease = ownController ? ownControllerRelease : officialControllerRelease;
    evaluateController(controllerRelease, controllerVersion);
    controllerSwitch = {};
    if (controllerVersion.isEmpty())
        return; // which build it runs is not known yet
    if (!ownController) {
        controllerSwitch = ownControllerRelease;
    } else if (const auto *official = gm_ota::officialControllerRelease()) {
        controllerSwitch.version = String(official->version.data(), official->version.size());
        controllerSwitch.directory = gm_ota::releaseDirectory(true, official->version).c_str();
        controllerSwitch.sha256 = String(official->sha256.data(), official->sha256.size());
        controllerSwitch.asset = gm_ota::officialControllerAsset.data();
        controllerSwitch.protocol = official->protocol;
        controllerSwitch.check = static_cast<uint8_t>(gm_ota::ControllerCheck::Compatible);
    }
    const bool compatible = controllerSwitch.check == static_cast<uint8_t>(gm_ota::ControllerCheck::Compatible);
    controllerSwitch.available = compatible && controllerSwitch.sha256.length();
    controllerSwitch.blocked = !compatible;
}

GitHubOTA::Release GitHubOTA::getRelease(bool controller) const {
    std::lock_guard<std::mutex> lock(releaseMutex);
    return controller ? controllerRelease : displayRelease;
}

GitHubOTA::Release GitHubOTA::getControllerSwitch() const {
    std::lock_guard<std::mutex> lock(releaseMutex);
    return controllerSwitch;
}

bool GitHubOTA::isUpdateAvailable(bool controller) const {
    std::lock_guard<std::mutex> lock(releaseMutex);
    return (controller ? controllerRelease : displayRelease).available;
}

void GitHubOTA::setPhase(uint8_t phase) { _phase_callback(phase); }

void GitHubOTA::update(bool controller, OtaSender *controllerLink, const String &version, const String &sha256) {
    // A copy: a check during the install cannot swap the image, and the install never takes another one.
    install(getRelease(controller), controller, controllerLink, version, sha256);
}

void GitHubOTA::switchController(OtaSender *controllerLink, const String &version, const String &sha256) {
    install(getControllerSwitch(), true, controllerLink, version, sha256);
}

void GitHubOTA::install(const Release &release, bool controller, OtaSender *controllerLink, const String &version,
                        const String &sha256) {
    if (!release.available || !gm_ota::sameOffer(release.version.c_str(), release.sha256.c_str(), version.c_str(), sha256.c_str())) {
        ESP_LOGW("GitHubOTA", "%s %s was chosen, %s is on offer: not installed", controller ? "Controller" : "Display",
                 version.c_str(), release.available ? release.version.c_str() : "nothing");
        setPhase(PHASE_STALE);
        return;
    }
    if (!release.directory.startsWith("https://") || (controller && !controllerLink)) {
        setPhase(PHASE_FAILED);
        return;
    }

    if (release.sha256.isEmpty()) {
        setPhase(PHASE_FAILED); // only images with a checked SHA-256 are installed
        return;
    }

    OtaWatchdogRelax watchdogRelax;
    setPhase(controller ? PHASE_CONTROLLER_FW : PHASE_DISPLAY_FW);
    imageChanged = false;
    const bool ok =
        controller ? _controller_ota.update(controllerLink, release.directory + release.asset, release.sha256)
                   : flashDisplayFirmware(release.directory + displayAsset, release.sha256);
    if (!ok && (controller ? _controller_ota.imageChanged() : imageChanged)) {
        // Another build replaced the chosen one: nothing was booted; the next check offers what is there now.
        forgetRelease(controller);
        setPhase(PHASE_STALE);
        return;
    }
    finishDisplayFlash(ok);
}

void GitHubOTA::forgetRelease(bool controller) {
    std::lock_guard<std::mutex> lock(releaseMutex);
    if (controller) {
        ownControllerRelease = {};
        officialControllerRelease = {};
        evaluateControllers();
    } else {
        displayRelease = {};
    }
}

GitHubOTA::Release GitHubOTA::getVanillaRelease() const {
    std::lock_guard<std::mutex> lock(releaseMutex);
    return vanillaRelease;
}

void GitHubOTA::installVanillaDisplay(const String &version) {
    const auto release = getVanillaRelease();
    if (!release.available || release.version != version) {
        ESP_LOGW("GitHubOTA", "GaggiMate %s was chosen for the rollback, %s is on offer", version.c_str(), release.version.c_str());
        setPhase(PHASE_STALE);
        return;
    }
    if (!release.directory.startsWith("https://")) {
        setPhase(PHASE_FAILED);
        return;
    }
    OtaWatchdogRelax watchdogRelax;
    setPhase(PHASE_DISPLAY_FW);
    finishDisplayFlash(flashDisplayFirmware(release.directory + vanillaAsset, ""));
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
        ownControllerRelease = {};
        officialControllerRelease = {};
        evaluateControllers();
    }
}

bool GitHubOTA::flashDisplayFirmware(const String &url, const String &sha256) {
    const char *TAG = "flashDisplayFirmware";
    ESP_LOGI(TAG, "Download URL: %s", url.c_str());
    Sha256 digest;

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
        digest.reset();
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
        digest.add(data, len);
        return err == ESP_OK;
    };
    sink.restart = [&]() {
        abort(); // the next full response prepares a fresh handle
        digest.reset();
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
    if (sha256.length()) {
        const String received = digest.hex();
        if (received != sha256) {
            // A newer build replaced the image since the check: never boot something the user was not shown.
            ESP_LOGE(TAG, "SHA-256 %s does not match the release (%s)", received.c_str(), sha256.c_str());
            imageChanged = true;
            abort();
            return false;
        }
    }

    // esp_ota_end verifies the complete image (header, checksum, appended SHA-256) before it can be booted.
    esp_err_t err = esp_ota_end(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Image verification failed: %s", esp_err_to_name(err));
        return false;
    }
    // A valid image for another display board must not boot: the GUITION panel and the LilyGo/AMOLED/Waveshare
    // panels need different firmware, the official GaggiMate image knows no GUITION driver, and only a Compact
    // Standalone image controls the machine.
    static_assert(sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t) + sizeof(esp_app_desc_t) ==
                      gm_ota::IMAGE_TARGET_OFFSET,
                  "image layout");
    uint8_t target[gm_ota::IMAGE_TARGET_SIZE] = {};
    err = esp_partition_read(partition, gm_ota::IMAGE_TARGET_OFFSET, target, sizeof(target));
    if (err != ESP_OK || !gm_ota::imageFitsDevice(target, sizeof(target), gm_ota::DEVICE_TARGET)) {
        ESP_LOGE(TAG, "Image is for another board (%.*s), keeping the running firmware", static_cast<int>(sizeof(target)),
                 gm_ota::isMarkedImage(target, sizeof(target)) ? reinterpret_cast<const char *>(target) : "no target");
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

void GitHubOTA::setControllerVersion(const String &version, bool ownBuild) {
    std::lock_guard<std::mutex> lock(releaseMutex);
    controllerVersion = version;
    ownController = ownBuild;
    evaluateControllers();
}
