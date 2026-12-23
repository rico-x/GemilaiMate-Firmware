#ifdef GM_VOICE_SATELLITE
#include "VoiceSatellitePlugin.h"
#include <Arduino.h>
#include <WiFi.h>
#include <display/core/Controller.h>
#include <display/drivers/GuitionJC3636W518C/PdmMicrophone.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <lwip/sockets.h>
#include <new>

using gm_voice::State;

VoiceSatellitePlugin VoiceSatellite;

namespace {
constexpr char LOG_TAG[] = "VoiceSatellite";
constexpr uint32_t STACK_BYTES = 4096;
constexpr UBaseType_t PRIORITY = 1;    // that of the UI loop, below BLE, Wi-Fi and lwIP
constexpr BaseType_t CORE = 1;         // the web server and the radio stacks run on core 0
constexpr uint32_t WARMUP_BLOCKS = 15; // the microphone starts with a 300 ms transient
constexpr uint32_t FLAT_BLOCKS = 100;  // 2 s of one and the same value
constexpr uint32_t MAX_TIMEOUTS = 5;   // of 200 ms each
constexpr uint32_t REPORT_MS = 1000;
constexpr uint32_t STABLE_MS = 60000; // a capture this long clears the retry delay
constexpr uint32_t RELAUNCH_MS = 30000;
constexpr uint32_t UPDATE_WAIT_MS = 500;
// Wi-Fi and BLE fail without internal memory (InternalHeap.h), so the microphone gives its share back first.
constexpr uint32_t INTERNAL = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
constexpr size_t MIN_FREE_START = 28 * 1024;
constexpr size_t MIN_FREE_RUN = 16 * 1024;
constexpr size_t MIN_BLOCK = 6 * 1024;

bool memoryLeft(size_t minimum) {
    return heap_caps_get_free_size(INTERNAL) >= minimum && heap_caps_get_largest_free_block(INTERNAL) >= MIN_BLOCK;
}

// The last sendto() failed only because Wi-Fi had no buffer free.
bool outOfBuffers() { return errno == ENOMEM || errno == ENOBUFS || errno == EAGAIN; }

struct Buffers {
    gm_voice::SendQueue queue;
    int16_t block[gm_voice::BLOCK_SAMPLES];
};
} // namespace

void VoiceSatellitePlugin::setup(Controller *_controller, PluginManager *pluginManager) {
    controller = _controller;
    // Comes from the web server's task; loop() reads the settings.
    pluginManager->on("settings:changed", [this](Event const &) { settingsChanged = true; });
    pluginManager->on("ota:update:start", [this](Event const &) {
        updating = true;
        // The download needs the memory: give the task time to close the microphone.
        for (const unsigned long from = millis(); capturing && millis() - from < UPDATE_WAIT_MS;)
            delay(10);
    });
    pluginManager->on("ota:update:end", [this](Event const &) { updating = false; });
}

bool VoiceSatellitePlugin::isEnabled() const { return controller != nullptr && controller->getSettings().isVoiceEnabled(); }

bool VoiceSatellitePlugin::isMicrophoneOn() const { return controller != nullptr && controller->getSettings().isVoiceMicOn(); }

void VoiceSatellitePlugin::setMicrophoneOn(bool on) {
    controller->getSettings().setVoiceMicOn(on);
    settingsChanged = true;
}

VoiceSatellitePlugin::Config VoiceSatellitePlugin::readConfig() const {
    const auto &settings = controller->getSettings();
    Config read;
    IPAddress address;
    read.enabled = settings.isVoiceEnabled() && settings.isVoiceMicOn() && address.fromString(settings.getVoiceServerIp());
    read.address = address;
    read.port = settings.getVoiceServerPort();
    read.device = settings.getVoiceDeviceId();
    read.gain = settings.getVoiceGain();
    read.pauseBrew = settings.isVoicePauseBrew();
    read.pauseGrind = settings.isVoicePauseGrind();
    return read;
}

void VoiceSatellitePlugin::loop() {
    if (settingsChanged) {
        const Config wanted = readConfig();
        if (wanted == config) { // some other setting was saved
            settingsChanged = false;
        } else if (running) {
            stopRequested = true; // the task reads the configuration without a lock
        } else {
            settingsChanged = false;
            config = wanted;
            launchAfter = millis();
            fault = Fault::None;
        }
    }
    if (!config.enabled)
        return;
    brewing = controller->isBrewActive();
    grinding = controller->isGrindActive();
    if (running || updating || WiFi.status() != WL_CONNECTED || static_cast<long>(millis() - launchAfter) < 0)
        return;
    stopRequested = false;
    running = true;
    if (xTaskCreatePinnedToCore(taskEntry, "VoiceSatellite", STACK_BYTES, this, PRIORITY, nullptr, CORE) != pdPASS) {
        running = false;
        fault = Fault::LowMemory;
        launchAfter = millis() + RELAUNCH_MS;
        ESP_LOGW(LOG_TAG, "No memory for the task");
    }
}

void VoiceSatellitePlugin::taskEntry(void *self) {
    auto *plugin = static_cast<VoiceSatellitePlugin *>(self);
    plugin->run();
    plugin->running = false;
    vTaskDelete(nullptr);
}

void VoiceSatellitePlugin::run() {
    void *memory = heap_caps_malloc(sizeof(Buffers), MALLOC_CAP_SPIRAM);
    const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (memory == nullptr || sock < 0) {
        fault = memory == nullptr ? Fault::LowMemory : Fault::Socket;
        launchAfter = millis() + RELAUNCH_MS;
        heap_caps_free(memory);
        if (sock >= 0)
            close(sock);
        return;
    }
    auto *buffers = new (memory) Buffers;
    sockaddr_in target = {};
    target.sin_family = AF_INET;
    target.sin_port = htons(config.port);
    target.sin_addr.s_addr = config.address;

    PdmMicrophone microphone;
    gm_voice::InputFilter filter;
    uint32_t stream = 0, sequence = 0, streamDropped = 0;
    uint32_t warmup = 0, timeouts = 0, flat = 0, failures = 0;
    uint32_t openedAt = 0, failedAt = 0, reportedAt = 0;
    uint32_t windowBlocks = 0;
    uint16_t windowPeak = 0;
    int64_t busyUs = 0, windowFrom = esp_timer_get_time();
    State reported = State::Off;
    fault = Fault::None;

    const auto report = [&](State current) {
        uint8_t packet[gm_voice::STATE_PACKET_BYTES];
        gm_voice::writeState(packet, config.device, stream, sequence, current, streamDropped, millis());
        if (WiFi.status() == WL_CONNECTED &&
            sendto(sock, packet, sizeof(packet), MSG_DONTWAIT, reinterpret_cast<sockaddr *>(&target), sizeof(target)) < 0) {
            if (outOfBuffers())
                return; // again on the next pass
            ++udpErrors;
        }
        reported = current;
        reportedAt = millis();
    };
    const auto drop = [&](uint32_t blocks) {
        streamDropped += blocks;
        dropped += blocks;
    };
    const auto closeMicrophone = [&] {
        microphone.end();
        capturing = false;
        buffers->queue.clear();
        rms = 0;
        peak = 0;
        busyPermille = 0;
    };
    const auto fail = [&](Fault reason) {
        closeMicrophone();
        fault = reason;
        if (millis() - openedAt > STABLE_MS)
            failures = 0;
        ++failures;
        failedAt = millis();
        ESP_LOGW(LOG_TAG, "Microphone stopped (%s), next attempt in %u s", faultKey(reason), gm_voice::retryDelayS(failures));
    };

    while (!stopRequested) {
        if (fault != Fault::None && millis() - failedAt >= gm_voice::retryDelayS(failures) * 1000)
            fault = Fault::None;
        State current =
            gm_voice::pickState(updating, brewing && config.pauseBrew, grinding && config.pauseGrind, fault != Fault::None);

        if (current == State::Streaming && !microphone.isOpen()) {
            const esp_err_t error = memoryLeft(MIN_FREE_START) ? microphone.begin() : ESP_ERR_NO_MEM;
            if (error == ESP_OK) {
                capturing = true;
                do
                    stream = esp_random();
                while (stream == 0);
                ++streams;
                sequence = streamDropped = 0;
                warmup = timeouts = flat = windowBlocks = 0;
                windowPeak = 0;
                busyUs = 0;
                windowFrom = esp_timer_get_time();
                filter.reset();
                openedAt = millis();
            } else {
                openedAt = millis();
                fail(error == ESP_ERR_NO_MEM ? Fault::LowMemory : Fault::Driver);
                current = State::Fault;
            }
        }
        if (current != State::Streaming && microphone.isOpen())
            closeMicrophone();
        state = current;
        if (current != reported || millis() - reportedAt >= REPORT_MS) {
            report(current);
            stackLeft = uxTaskGetStackHighWaterMark(nullptr);
        }
        if (current != State::Streaming) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        if (!microphone.read(buffers->block, gm_voice::BLOCK_SAMPLES)) {
            ++micErrors;
            if (++timeouts >= MAX_TIMEOUTS)
                fail(Fault::NoData);
            continue;
        }
        const int64_t from = esp_timer_get_time();
        timeouts = 0;
        const uint32_t lost = microphone.takeLost();
        const gm_voice::Level level = filter.process(buffers->block, gm_voice::BLOCK_SAMPLES, gm_voice::BASE_GAIN * config.gain);
        flat = level.flat ? flat + 1 : 0;
        if (flat >= FLAT_BLOCKS) {
            fail(Fault::Silent);
            continue;
        }
        if (warmup < WARMUP_BLOCKS) {
            ++warmup;
            continue;
        }
        overflows += lost;
        sequence += lost; // blocks the DMA overwrote leave a gap, as if they were lost on the way
        drop(lost);

        bool full;
        gm_voice::writeAudio(buffers->queue.push(full), config.device, stream, sequence++, buffers->block);
        if (full)
            drop(1);
        if (WiFi.status() != WL_CONNECTED) {
            drop(buffers->queue.clear());
        } else {
            while (const uint8_t *packet = buffers->queue.front()) {
                const int result = sendto(sock, packet, gm_voice::AUDIO_PACKET_BYTES, MSG_DONTWAIT,
                                          reinterpret_cast<sockaddr *>(&target), sizeof(target));
                if (result < 0) {
                    if (outOfBuffers())
                        break; // again with the next block
                    ++udpErrors;
                    drop(1);
                } else {
                    ++sent;
                }
                buffers->queue.pop();
            }
        }

        rms = level.rms;
        windowPeak = std::max(windowPeak, level.peak);
        peak = std::max(peak.load(), level.peak);
        busyUs += esp_timer_get_time() - from;
        if (++windowBlocks >= 50) {
            const int64_t now = esp_timer_get_time();
            busyPermille = static_cast<uint32_t>(busyUs * 1000 / (now - windowFrom));
            peak = windowPeak;
            windowBlocks = 0;
            windowPeak = 0;
            busyUs = 0;
            windowFrom = now;
            if (!memoryLeft(MIN_FREE_RUN))
                fail(Fault::LowMemory);
        }
    }

    closeMicrophone();
    state = State::Off;
    report(State::Off);
    fault = Fault::None;
    close(sock);
    heap_caps_free(memory);
}

const char *VoiceSatellitePlugin::faultKey(Fault fault) {
    switch (fault) {
    case Fault::LowMemory:
        return "memory";
    case Fault::Driver:
        return "driver";
    case Fault::NoData:
        return "no-data";
    case Fault::Silent:
        return "silent";
    case Fault::Socket:
        return "socket";
    default:
        return "";
    }
}

void VoiceSatellitePlugin::writeStatus(JsonObject out) const {
    out["enabled"] = isEnabled();
    out["micOn"] = isMicrophoneOn();
    out["running"] = running.load();
    out["state"] = static_cast<uint8_t>(state.load());
    out["fault"] = faultKey(fault);
    out["capturing"] = capturing.load();
    out["rms"] = rms.load();
    out["peak"] = peak.load();
    out["sent"] = sent.load();
    out["dropped"] = dropped.load();
    out["overflows"] = overflows.load();
    out["micErrors"] = micErrors.load();
    out["udpErrors"] = udpErrors.load();
    out["streams"] = streams.load();
    out["stackLeft"] = stackLeft.load();
    out["cpu"] = busyPermille.load() / 10.0f;
    out["internalFree"] = heap_caps_get_free_size(INTERNAL);
    out["internalMin"] = heap_caps_get_minimum_free_size(INTERNAL);
    out["internalLargest"] = heap_caps_get_largest_free_block(INTERNAL);
    out["psramFree"] = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    out["rssi"] = WiFi.RSSI();
}
#endif // GM_VOICE_SATELLITE
