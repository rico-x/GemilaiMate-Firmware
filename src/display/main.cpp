#include "main.h"

#include <display/util/InternalHeap.h>
#include <esp_heap_caps.h>

#ifndef GAGGIMATE_HEADLESS
#include <lvgl.h>
#endif

Controller controller;

void setup() {
    Serial.begin(115200);
    heap_caps_malloc_extmem_enable(MALLOC_INTERNAL_MAX);
    controller.setup();
}

void loop() {
    controller.loop();
    delay(50);
}
