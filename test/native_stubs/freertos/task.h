// Native-host stand-in, see FreeRTOS.h: no task is started.
#pragma once
#include "FreeRTOS.h"

typedef void *TaskHandle_t;
typedef TaskHandle_t xTaskHandle;

inline BaseType_t xTaskCreate(void (*)(void *), const char *, uint32_t, void *, UBaseType_t, TaskHandle_t *handle) {
    if (handle != nullptr)
        *handle = nullptr;
    return pdTRUE;
}
inline void vTaskDelete(TaskHandle_t) {}
inline void vTaskDelay(TickType_t) {}
inline TickType_t xTaskGetTickCount() { return 0; }
inline BaseType_t xTaskDelayUntil(TickType_t *, TickType_t) { return pdTRUE; }
