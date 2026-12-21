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
// The controller interrupts on every report while a finger is down. These polls only cover a lost or dead INT line:
// idle, to notice a contact at all; down, to notice the release if its interrupt never comes.
constexpr uint32_t IDLE_POLL_MS = 50;
constexpr uint32_t DOWN_POLL_MS = 20;
constexpr uint32_t RETRY_US = 500;
constexpr uint32_t TASK_STACK = 4096;

void IRAM_ATTR Cst816::onInterrupt(void *arg) {
    auto *self = static_cast<Cst816 *>(arg);
    self->irqCount = self->irqCount + 1;
    self->lastIrqUs = static_cast<uint32_t>(esp_timer_get_time());
    if (self->task != nullptr) {
        BaseType_t woken = pdFALSE;
        vTaskNotifyGiveFromISR(self->task, &woken);
        if (woken)
            portYIELD_FROM_ISR();
    }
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

bool Cst816::start(UBaseType_t priority, BaseType_t core) {
    if (task != nullptr)
        return true;
    if (bus == nullptr || xTaskCreatePinnedToCore(taskMain, "CST816", TASK_STACK, this, priority, &task, core) != pdPASS) {
        task = nullptr;
        ESP_LOGE(TAG, "no reader task: touch is read from the LVGL poll and short taps can be lost");
        return false;
    }
    return true;
}

void Cst816::taskMain(void *arg) {
    auto *self = static_cast<Cst816 *>(arg);
    for (;;) {
        const uint32_t waitMs = self->state.down || self->pins.irq < 0 ? DOWN_POLL_MS : IDLE_POLL_MS;
        const bool interrupted = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(waitMs)) > 0;
        self->poll(interrupted);
    }
}

void Cst816::poll(bool interrupted) {
    lastPollMs = millis();
    uint8_t r[6] = {}; // 0x01 gesture, 0x02 fingers, 0x03 XH, 0x04 XL, 0x05 YH, 0x06 YL
    bool ok = readRegs(REG_GESTURE, r, sizeof(r));
    const bool retried = !ok;
    if (retried) { // a lone NACK: one more try before the gesture is cancelled
        delayMicroseconds(RETRY_US);
        ok = readRegs(REG_GESTURE, r, sizeof(r));
    }
    const uint32_t irqUs = lastIrqUs;
    const uint32_t latencyUs = interrupted ? static_cast<uint32_t>(esp_timer_get_time()) - irqUs : 0;
    const bool down = ok && (r[1] & 0x0F) != 0;

    portENTER_CRITICAL(&lock);
    counters.i2cErrors = i2cErrorCount;
    if (!ok) {
        ++counters.failedReads;
        state.ok = false; // keep the contact as it was: a NACK is neither a release nor a new contact
    } else {
        ++counters.reads;
        if (retried)
            ++counters.recovered;
        if (interrupted) {
            ++counters.irqLatencyCount;
            counters.irqLatencySumUs += latencyUs;
            if (latencyUs > counters.irqLatencyMaxUs)
                counters.irqLatencyMaxUs = latencyUs;
        }
        if (down) {
            if (!state.down) {
                ++state.contacts;
                ++counters.contacts;
                if (!interrupted)
                    ++counters.polledContacts;
                state.contactMs = (lastPollMs - latencyUs / 1000) | 1; // millis of the interrupt, or of this poll
            }
            state.x = static_cast<int16_t>(((r[2] & 0x0F) << 8) | r[3]);
            state.y = static_cast<int16_t>(((r[4] & 0x0F) << 8) | r[5]);
        }
        state.down = down;
        state.ok = true;
    }
    portEXIT_CRITICAL(&lock);

    if (ok && r[0] != 0 && r[0] != gesture) {
        gesture = r[0];
        ESP_LOGD(TAG, "gesture 0x%02X", gesture);
    }
}

gm_display::TouchSample Cst816::read(int16_t &x, int16_t &y, uint32_t &contactMs) {
    if (task == nullptr && bus != nullptr) {
        // No reader task: read here on an interrupt, while a finger is down or after an error, else every IDLE_POLL_MS.
        const uint32_t irqs = irqCount;
        if (irqs != polledIrqCount || state.down || !state.ok || pins.irq < 0 || millis() - lastPollMs >= IDLE_POLL_MS) {
            const bool interrupted = irqs != polledIrqCount;
            polledIrqCount = irqs;
            poll(interrupted);
        }
    }
    portENTER_CRITICAL(&lock);
    const gm_display::TouchState snapshot = state;
    portEXIT_CRITICAL(&lock);
    return handover.take(snapshot, x, y, contactMs);
}

Cst816::Stats Cst816::stats() const {
    portENTER_CRITICAL(&lock);
    const Stats copy = counters;
    portEXIT_CRITICAL(&lock);
    return copy;
}

bool Cst816::readRegs(uint8_t reg, uint8_t *out, size_t len) {
    bus->beginTransmission(pins.address);
    bus->write(reg);
    if (bus->endTransmission(false) != 0 || bus->requestFrom(pins.address, static_cast<uint8_t>(len)) != len) {
        ++i2cErrorCount;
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
        ++i2cErrorCount;
        return false;
    }
    return true;
}

} // namespace guition
