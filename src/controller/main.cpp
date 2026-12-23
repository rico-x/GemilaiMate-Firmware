#include "main.h"
#include "ControllerConfig.h"
#include "GaggiMateController.h"
#include <esp_ota_ops.h>
#include <standalone/UpdateTrial.h>

GaggiMateController controller(BUILD_GIT_VERSION);

// The Arduino core would confirm a new image before setup(). The controller sits inside the machine, away from USB, so
// an image that crashes, hangs or never talks to a display must not stay: a reset or a power cycle before
// confirmUpdate() brings the previous one back (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE in the SDK). An image written
// over USB is not on trial.
extern "C" bool verifyRollbackLater() { return true; }

static bool updateOnTrial() {
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
}

static void confirmUpdate() {
    static bool onTrial = updateOnTrial();
    static UpdateTrial trial;
    // Not while the pump runs or the valve is open: confirming writes the flash.
    if (!onTrial || !trial.confirmed(millis(), controller.idleWithDisplay()))
        return;
    onTrial = false;
    const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    ESP_LOGI("Controller", "Update confirmed: %s", esp_err_to_name(err));
}

void setup() {
    Serial.begin(115200);
    if (updateOnTrial())
        ESP_LOGW("Controller", "First start after an update: a reset before it is confirmed restores the previous image");
    controller.setup();
}

void loop() {
    controller.loop();
    confirmUpdate();
}
