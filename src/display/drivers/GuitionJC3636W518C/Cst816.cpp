#include "Cst816.h"

#include <Arduino.h>
#include <esp_log.h>
#include <esp_timer.h>

namespace guition {

static const char *TAG = "CST816";

constexpr uint8_t REG_GESTURE = 0x01;
constexpr uint8_t REG_CHIP_ID = 0xA7;
constexpr uint8_t REG_DIS_AUTO_SLEEP = 0xFE;
constexpr uint32_t I2C_HZ = 400000;
// Idle reads without an interrupt, so a dead INT line degrades touch instead of killing it.
constexpr uint32_t IDLE_POLL_MS = 200;

void IRAM_ATTR Cst816::onInterrupt(void *arg) {
    auto *self = static_cast<Cst816 *>(arg);
    self->pending = true;
    ++self->irqCount;
    if (!self->down && self->contactStamp == 0)
        self->contactStamp = static_cast<uint32_t>(esp_timer_get_time() / 1000) | 1;
}

bool Cst816::begin(TwoWire &wire, const Pins &p) {
    bus = &wire;
    pins = p;
    if (pins.rst >= 0) { // reset as the factory driver: 10 ms low, then give the firmware 50 ms to start
        pinMode(pins.rst, OUTPUT);
        digitalWrite(pins.rst, LOW);
        delay(10);
        digitalWrite(pins.rst, HIGH);
        delay(50);
    }
    if (!bus->begin(pins.sda, pins.scl, I2C_HZ)) {
        ESP_LOGE(TAG, "I2C init failed on SDA %d / SCL %d", pins.sda, pins.scl);
        return false;
    }
    bus->setTimeOut(20);
    uint8_t info[3] = {}; // 0xA7 chip ID, 0xA8 project ID, 0xA9 firmware version
    if (!readRegs(REG_CHIP_ID, info, sizeof(info))) {
        ESP_LOGE(TAG, "no answer at 0x%02X after reset", pins.address);
        return false;
    }
    id = info[0];
    fw = info[2];
    // Without this the controller sleeps after a few idle seconds and stops answering until touched.
    if (!writeReg(REG_DIS_AUTO_SLEEP, 0x01))
        ESP_LOGW(TAG, "could not disable auto sleep");
    if (pins.irq >= 0) {
        pinMode(pins.irq, INPUT_PULLUP);
        attachInterruptArg(pins.irq, onInterrupt, this, FALLING);
    }
    ESP_LOGI(TAG, "chip ID 0x%02X, firmware 0x%02X", id, fw);
    return true;
}

uint32_t Cst816::takeContactStamp() {
    const uint32_t stamp = contactStamp;
    contactStamp = 0;
    return stamp;
}

gm_display::TouchSample Cst816::read(int16_t &x, int16_t &y) {
    using gm_display::TouchSample;
    // Idle and no interrupt: nothing new, and no I2C traffic. While a finger is down keep reading until it lifts.
    const uint32_t now = millis();
    if (pins.irq >= 0 && !pending && !down && now - lastPollMs < IDLE_POLL_MS)
        return TouchSample::Idle;
    pending = false;
    lastPollMs = now;
    uint8_t r[6] = {}; // 0x01 gesture, 0x02 fingers, 0x03 XH, 0x04 XL, 0x05 YH, 0x06 YL
    if (!readRegs(REG_GESTURE, r, sizeof(r))) {
        // Keep the last confirmed state. A NACK is neither a release nor a new contact.
        contactStamp = 0;
        return TouchSample::Cancel;
    }
    if (r[0] != 0 && r[0] != gesture) {
        gesture = r[0];
        ESP_LOGD(TAG, "gesture 0x%02X", gesture);
    }
    const bool wasDown = down;
    down = (r[1] & 0x0F) != 0;
    if (!down)
        return TouchSample::Released;
    if (!wasDown)
        ++contactCount;
    x = static_cast<int16_t>(((r[2] & 0x0F) << 8) | r[3]);
    y = static_cast<int16_t>(((r[4] & 0x0F) << 8) | r[5]);
    return TouchSample::Pressed;
}

bool Cst816::readRegs(uint8_t reg, uint8_t *out, size_t len) {
    bus->beginTransmission(pins.address);
    bus->write(reg);
    if (bus->endTransmission(false) != 0 || bus->requestFrom(pins.address, static_cast<uint8_t>(len)) != len) {
        ++errors;
        return false;
    }
    for (size_t i = 0; i < len; ++i)
        out[i] = static_cast<uint8_t>(bus->read());
    return true;
}

bool Cst816::writeReg(uint8_t reg, uint8_t value) {
    bus->beginTransmission(pins.address);
    bus->write(reg);
    bus->write(value);
    if (bus->endTransmission() != 0) {
        ++errors;
        return false;
    }
    return true;
}

} // namespace guition
