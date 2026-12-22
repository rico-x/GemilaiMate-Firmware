#include "UpdateTrial.h"
#include <NimBLEDevice.h>
#include <WiFi.h>
#include <display/main.h>
#include <display/util/PsramWsBuffer.h>
#include <esp_ota_ops.h>

Controller controller;

// The Arduino core would confirm a new image before setup(). A crash, a watchdog reset or a power cycle before
// confirmUpdate() has done it brings the previous image back (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE in the SDK).
extern "C" bool verifyRollbackLater() { return true; }

static bool updateOnTrial() {
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
}

static void confirmUpdate() {
    static bool onTrial = updateOnTrial();
    static UpdateTrial trial;
    if (!onTrial)
        return;
    const wifi_mode_t mode = WiFi.getMode();
    const bool reachable = WiFi.status() == WL_CONNECTED || mode == WIFI_MODE_AP || mode == WIFI_MODE_APSTA;
    // Not during a process: confirming writes the flash.
    if (!trial.confirmed(millis(), reachable && controller.getClientController()->isConnected() && !controller.isActive()))
        return;
    onTrial = false;
    const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    ESP_LOGI("Compact", "Update confirmed: %s", esp_err_to_name(err));
}

void runHeadless(void *) {
    // No BLE client for a second ESP32. Scales still need a BLE host.
    NimBLEDevice::init("Compact");
    // Only now: what the hardware half and the zero-cross interrupt use was allocated before and stays internal. Task
    // stacks, queues and DMA buffers ask for internal memory themselves.
    heap_caps_malloc_extmem_enable(MALLOC_INTERNAL_MAX);
    if (updateOnTrial())
        ESP_LOGW("Compact", "First start after an update: a reset before it is confirmed restores the previous image");
    controller.setup();
    for (;;) {
        controller.loop();
        confirmUpdate();
        delay(50);
    }
}
