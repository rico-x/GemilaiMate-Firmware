#include "SimpleRelay.h"

SimpleRelay::SimpleRelay(int pin, uint8_t onState) : state(false) {
    this->_pin = pin;
    this->_onState = onState;
}

SimpleRelay::SimpleRelay(output_t output) : _pin(-1), _onState(1), state(false), _output(std::move(output)) {}

void SimpleRelay::setup() {
    if (_output) {
        _output(false);
        return;
    }
    pinMode(_pin, OUTPUT);
    digitalWrite(_pin, !_onState);
}

void SimpleRelay::set(bool state) {
    this->state = state;
    if (_output)
        _output(state);
    else
        digitalWrite(_pin, state ? _onState : !_onState);
    ESP_LOGV(LOG_TAG, "Switching to: %u", state);
}
