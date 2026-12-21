#include <Arduino.h>
#include <GaggiMateController.h>
#include <version.h>

namespace {
GaggiMateController hardware(BUILD_GIT_VERSION);
}

// The Arduino loop task runs on CPU1 and remains covered by the controller's loop watchdog.
// Never put Wi-Fi provisioning, HTTP requests or filesystem work on that loop.
extern void runHeadless(void *);

void setup() {
    Serial.begin(115200);
    if (ESP.getFlashChipSize() != 16u * 1024 * 1024 || !psramFound()) {
        ESP_LOGE("Compact", "Expected 16 MiB flash and PSRAM, refusing to start");
        abort();
    }
    hardware.setup(); // samples GPIO11 (ADC2) and prepares the output gate before Wi-Fi
    if (xTaskCreatePinnedToCore(runHeadless, "CompactWeb", 12288, nullptr, 1, nullptr, 0) != pdPASS) {
        ESP_LOGE("Compact", "Headless task allocation failed");
        abort();
    }
}

void loop() { hardware.loop(); }
