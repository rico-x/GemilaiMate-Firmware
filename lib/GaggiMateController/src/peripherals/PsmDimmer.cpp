#include "PsmDimmer.h"
#ifdef GM_COMPACT_STANDALONE
#include <driver/gpio.h>
#include <esp_timer.h>
#include <hal/gpio_ll.h>
#include <soc/gpio_struct.h>
#include <soc/soc_memory_types.h>
#endif

PsmDimmer *PsmDimmer::instance = nullptr;

PsmDimmer::PsmDimmer(uint8_t sensePin, uint8_t controlPin, unsigned int range, int mode, uint8_t divider,
                     uint8_t minIntervalMs)
    : controlPin(controlPin), range(range), minIntervalMs(minIntervalMs), divider(divider > 0 ? divider : 1) {
    instance = this;
    pinMode(controlPin, OUTPUT);
    digitalWrite(controlPin, LOW);
    pinMode(sensePin, INPUT_PULLUP);
#ifndef GM_COMPACT_STANDALONE
    const int interrupt = digitalPinToInterrupt(sensePin);
    if (interrupt != NOT_AN_INTERRUPT)
        attachInterrupt(interrupt, onInterrupt, mode);
#else
    // Arduino's GPIO trampoline, millis() and digitalWrite() live in flash on this SDK.
    // Install our own IRAM service before any other GPIO interrupt can claim it.
    if (!esp_ptr_internal(this) || mode != FALLING)
        abort();
    const auto pin = static_cast<gpio_num_t>(sensePin);
    ESP_ERROR_CHECK(gpio_install_isr_service(ESP_INTR_FLAG_IRAM));
    ESP_ERROR_CHECK(gpio_set_intr_type(pin, GPIO_INTR_NEGEDGE));
    ESP_ERROR_CHECK(gpio_isr_handler_add(pin, onCompactInterrupt, this));
#endif
}
#ifdef GM_COMPACT_STANDALONE

void IRAM_ATTR PsmDimmer::onCompactInterrupt(void *arg) { static_cast<PsmDimmer *>(arg)->onZeroCross(); }
#endif

void IRAM_ATTR PsmDimmer::onInterrupt() {
    if (instance != nullptr)
        instance->onZeroCross();
}

void IRAM_ATTR PsmDimmer::onZeroCross() {
#ifdef GM_COMPACT_STANDALONE
    // Unsigned microsecond delta, including timer rollover. No flash-resident division helpers.
    const uint32_t now = static_cast<uint32_t>(esp_timer_get_time());
    const uint32_t debounce = static_cast<uint32_t>(minIntervalMs) * 1000;
    portENTER_CRITICAL_ISR(&mux);
    if (now - lastEdgeUs < debounce) {
        portEXIT_CRITICAL_ISR(&mux);
        return;
    }
    lastEdgeUs = now;
#else
    const uint32_t now = millis();
    portENTER_CRITICAL_ISR(&mux);
    if (minIntervalMs > 0 && now - lastMs < minIntervalMs) {
        portEXIT_CRITICAL_ISR(&mux); // a bounce on the zero-cross signal
        return;
    }
    lastMs = now;
#endif
    crossings++;
    if (dividerCounter >= divider - 1) {
        dividerCounter -= divider - 1;
        accumulator += value;
        bool conduct = false;
        if (accumulator >= range) {
            accumulator -= range;
            conduct = true;
        }
        if (accumulator > range) {
            accumulator = 0;
            conduct = true;
        }
#ifndef GM_COMPACT_STANDALONE
        digitalWrite(controlPin, conduct ? HIGH : LOW); // decided and written with the spinlock held: see set()
#else
        gpio_ll_set_level(&GPIO, static_cast<gpio_num_t>(controlPin), conduct);
#endif
    } else {
        dividerCounter++;
    }
    portEXIT_CRITICAL_ISR(&mux);
}

void PsmDimmer::set(unsigned int power) {
    if (power > range)
        power = range;
    portENTER_CRITICAL(&mux);
    value = power;
    if (power == 0)
        digitalWrite(controlPin, LOW); // off now, not at the next crossing; no interrupt writes between
    portEXIT_CRITICAL(&mux);
}

unsigned int PsmDimmer::cps() {
    portENTER_CRITICAL(&mux);
    crossings = 0;
    portEXIT_CRITICAL(&mux);
    delay(1000);
    portENTER_CRITICAL(&mux);
    const unsigned int counted = crossings;
    portEXIT_CRITICAL(&mux);
    return counted;
}

void PsmDimmer::setDivider(uint8_t n) {
    portENTER_CRITICAL(&mux);
    divider = n > 0 ? n : 1;
    portEXIT_CRITICAL(&mux);
}
