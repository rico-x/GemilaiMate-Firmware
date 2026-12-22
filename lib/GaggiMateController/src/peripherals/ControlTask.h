#pragma once

#ifdef GM_COMPACT_STANDALONE
#include <esp_log.h>
#endif
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// On Compact the web application and Wi-Fi share CPU0. Keep acquisition and actuation on CPU1.
inline BaseType_t startControlTask(void (*fn)(void *), const char *name, uint32_t stack, void *arg, TaskHandle_t *task) {
#ifdef GM_COMPACT_STANDALONE
    if (xTaskCreatePinnedToCore(fn, name, stack, arg, 3, task, 1) != pdPASS) {
        ESP_LOGE("Compact", "Required task %s unavailable", name);
        abort();
    }
    return pdPASS;
#else
    return xTaskCreate(fn, name, stack, arg, 1, task);
#endif
}
