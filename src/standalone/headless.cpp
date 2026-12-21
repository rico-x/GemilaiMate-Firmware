#include <NimBLEDevice.h>
#include <display/main.h>

Controller controller;

void runHeadless(void *) {
    // No BLE client for a second ESP32. Scales still need a BLE host.
    NimBLEDevice::init("Compact");
    controller.setup();
    for (;;) {
        controller.loop();
        delay(50);
    }
}
