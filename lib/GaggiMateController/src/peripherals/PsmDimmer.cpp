#include "PsmDimmer.h"

PsmDimmer *PsmDimmer::instance = nullptr;

PsmDimmer::PsmDimmer(uint8_t sensePin, uint8_t controlPin, unsigned int range, int mode, uint8_t divider,
                     uint8_t minIntervalMs)
    : controlPin(controlPin), range(range), minIntervalMs(minIntervalMs), divider(divider > 0 ? divider : 1) {
    instance = this;
    pinMode(controlPin, OUTPUT);
    digitalWrite(controlPin, LOW);
    pinMode(sensePin, INPUT_PULLUP);
    const int interrupt = digitalPinToInterrupt(sensePin);
    if (interrupt != NOT_AN_INTERRUPT)
        attachInterrupt(interrupt, onInterrupt, mode);
}

void IRAM_ATTR PsmDimmer::onInterrupt() {
    if (instance != nullptr)
        instance->onZeroCross();
}

void IRAM_ATTR PsmDimmer::onZeroCross() {
    const uint32_t now = millis();
    portENTER_CRITICAL_ISR(&mux);
    if (minIntervalMs > 0 && now - lastMs < minIntervalMs) {
        portEXIT_CRITICAL_ISR(&mux); // a bounce on the zero-cross signal
        return;
    }
    lastMs = now;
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
        digitalWrite(controlPin, conduct ? HIGH : LOW); // decided and written with the spinlock held: see set()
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
