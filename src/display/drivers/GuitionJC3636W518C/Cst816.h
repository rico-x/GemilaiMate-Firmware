#pragma once
// Minimal CST816 (S/T/D) reader on Arduino Wire. Register map as the factory esp_lcd_touch_cst816s driver:
// 0x01 gesture, 0x02 finger count, 0x03..0x06 X/Y (12 bits), 0xA7 chip ID, 0xA9 firmware version,
// 0xFE auto-sleep disable. Gestures are left to LVGL, which derives them from the point stream like on the
// other panels; the controller's own gesture code is only logged.
//
// The registers are read by a task woken from the touch interrupt, not by the LVGL poll: the controller drops the
// finger count to 0 as soon as the finger lifts, so a quick tap read 50 ms late used to be lost. TouchLatch hands
// every contact the task saw to LVGL. Only that task uses the I2C bus once it runs.

#include <Wire.h>
#include <cstdint>
#include <display/drivers/common/TouchLatch.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace guition {

class Cst816 {
  public:
    struct Pins {
        int8_t sda, scl, rst, irq;
        uint8_t address;
    };

    struct Stats {
        uint32_t reads = 0, i2cErrors = 0, recovered = 0, failedReads = 0;
        uint32_t contacts = 0, polledContacts = 0;
        uint32_t irqLatencyMaxUs = 0, irqLatencyCount = 0;
        uint64_t irqLatencySumUs = 0;
    };

    // Resets the controller, reads its ID and keeps it awake. False if it does not answer.
    bool begin(TwoWire &wire, const Pins &pins);
    // Starts the reader task. Without it read() polls the controller from the LVGL poll, as before.
    bool start(UBaseType_t priority, BaseType_t core);
    // Next sample for LVGL. A failed read cancels the gesture; only a successful read confirms the release.
    // contactMs: when a newly reported contact began (millis); left alone otherwise.
    gm_display::TouchSample read(int16_t &x, int16_t &y, uint32_t &contactMs);

    uint8_t chipId() const { return id; }
    uint8_t firmware() const { return fw; }
    uint32_t interruptCount() const { return irqCount; }
    Stats stats() const;
    const gm_display::TouchLatch &latch() const { return handover; }

  private:
    static void onInterrupt(void *arg);
    static void taskMain(void *arg);
    void poll(bool interrupted);
    bool readRegs(uint8_t reg, uint8_t *out, size_t len);
    bool writeReg(uint8_t reg, uint8_t value);

    TwoWire *bus = nullptr;
    Pins pins{};
    uint8_t id = 0, fw = 0, gesture = 0;
    TaskHandle_t task = nullptr;
    volatile uint32_t irqCount = 0;
    volatile uint32_t lastIrqUs = 0; // low 32 bits of esp_timer: latency and contact start only
    uint32_t lastPollMs = 0;
    uint32_t polledIrqCount = 0; // fallback without the task: interrupts already acted on
    uint32_t i2cErrorCount = 0;  // by whoever reads the bus; copied into counters under the lock

    mutable portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
    gm_display::TouchState state;    // written by the reader under the lock, copied whole by read()
    Stats counters;                  // written by the reader under the lock
    gm_display::TouchLatch handover; // LVGL side only
};

} // namespace guition
