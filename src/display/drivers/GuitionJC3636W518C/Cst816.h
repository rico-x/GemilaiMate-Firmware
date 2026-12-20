#pragma once
// Minimal CST816 (S/T/D) reader on Arduino Wire. Register map as the factory esp_lcd_touch_cst816s driver:
// 0x01 gesture, 0x02 finger count, 0x03..0x06 X/Y (12 bits), 0xA7 chip ID, 0xA9 firmware version,
// 0xFE auto-sleep disable. Gestures are left to LVGL, which derives them from the point stream like on the
// other panels; the controller's own gesture code is only logged.

#include <Wire.h>
#include <cstdint>
#include <display/drivers/common/TouchSample.h>

namespace guition {

class Cst816 {
  public:
    struct Pins {
        int8_t sda, scl, rst, irq;
        uint8_t address;
    };

    // Resets the controller, reads its ID and keeps it awake. False if it does not answer.
    bool begin(TwoWire &wire, const Pins &pins);
    // A failed poll cancels the gesture. Only a successful poll can confirm release.
    gm_display::TouchSample read(int16_t &x, int16_t &y);
    // Millis of the interrupt that started the current contact (0: none); cleared on read.
    uint32_t takeContactStamp();

    uint8_t chipId() const { return id; }
    uint8_t firmware() const { return fw; }
    uint32_t i2cErrors() const { return errors; }
    uint8_t lastGesture() const { return gesture; }
    uint32_t interruptCount() const { return irqCount; }
    uint32_t contacts() const { return contactCount; }

  private:
    static void onInterrupt(void *arg);
    bool readRegs(uint8_t reg, uint8_t *out, size_t len);
    bool writeReg(uint8_t reg, uint8_t value);

    TwoWire *bus = nullptr;
    Pins pins{};
    uint8_t id = 0, fw = 0, gesture = 0;
    uint32_t errors = 0;
    volatile bool down = false;
    volatile bool pending = false;      // interrupt since the last read
    volatile uint32_t contactStamp = 0; // first interrupt of a contact
    volatile uint32_t irqCount = 0;
    uint32_t contactCount = 0;
    uint32_t lastPollMs = 0;
};

} // namespace guition
