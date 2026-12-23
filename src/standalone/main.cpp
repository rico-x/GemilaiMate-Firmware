#include <Arduino.h>
#include <GaggiMateController.h>
#include <esp_freertos_hooks.h>
#include <version.h>

namespace {
GaggiMateController hardware(BUILD_GIT_VERSION);
bool hardwareReady = false;

// The task watchdog gives the idle task of CPU0 5 s. An update check next to a few downloads keeps that core busy for
// longer, and the reset would stop the controller in the middle of a shot. So this loop watches it instead, with the limit
// an update uses. The outputs do not wait for it: without a working logic task they go off after the ping timeout, and the
// web server's task and this loop stay on the 5 s watchdog.
constexpr uint32_t WEB_CORE_STALL_MS = 60000;
volatile uint32_t webCoreIdleAt = 0;

bool webCoreIdle() {
    webCoreIdleAt = millis();
    return true;
}

void watchWebCore() {
    webCoreIdleAt = millis();
    if (esp_register_freertos_idle_hook_for_cpu(webCoreIdle, 0) == ESP_OK)
        disableCore0WDT();
}

void checkWebCore() {
    const uint32_t last = webCoreIdleAt; // read first: the hook may run between the two
    if (millis() - last < WEB_CORE_STALL_MS)
        return;
    ESP_LOGE("Compact", "CPU0 has been busy for %u s without a break, restarting",
             static_cast<unsigned>(WEB_CORE_STALL_MS / 1000));
    abort();
}
} // namespace

// The Arduino loop task runs on CPU1 and remains covered by the controller's loop watchdog.
// Never put Wi-Fi provisioning, HTTP requests or filesystem work on that loop.
extern void runHeadless(void *);

void setup() {
    Serial.begin(115200);
    if (ESP.getFlashChipSize() < 8u * 1024 * 1024 || !psramFound()) {
        ESP_LOGE("Compact", "Expected at least 8 MiB flash and PSRAM, refusing to start");
        abort();
    }
    // Samples GPIO11 (ADC2) and prepares the output gate before Wi-Fi. An unknown board leaves every output pin alone;
    // the WebUI still starts and shows the divider voltage.
    hardwareReady = hardware.setup();
    watchWebCore();
    if (xTaskCreatePinnedToCore(runHeadless, "CompactWeb", 12288, nullptr, 1, nullptr, 0) != pdPASS) {
        ESP_LOGE("Compact", "Headless task allocation failed");
        abort();
    }
}

void loop() {
    checkWebCore();
    if (hardwareReady)
        hardware.loop();
    else
        delay(1000);
}
