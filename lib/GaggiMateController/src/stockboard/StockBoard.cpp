#include "StockBoard.h"

#include <algorithm>
#include <cmath>

using namespace gm_stockboard;

namespace {
constexpr uint8_t ledStatus = 1 << 0;
constexpr uint8_t ledPower = 1 << 1;
constexpr uint8_t ledS1 = 1 << 2;
constexpr uint8_t ledS2 = 1 << 3;
} // namespace

StockBoard::StockBoard(uint8_t sdaPin, uint8_t sclPin) : wire(sdaPin, sclPin), busMutex(xSemaphoreCreateMutex()) {
    temp[0] = NAN;
    temp[1] = NAN;
    wire.setTxBuffer(txBuffer.data(), txBuffer.size());
    wire.setRxBuffer(rxBuffer.data(), rxBuffer.size());
    wire.setTimeout_ms(20); // the 8051 slave stretches the clock while its ISR runs
    wire.setDelay_us(10);   // ~40 kHz, margin for the isolator
    wire.enablePullups(true);
    wire.begin();
}

StockBoard::~StockBoard() {
    if (taskHandle != nullptr)
        vTaskDelete(taskHandle);
    wire.end(); // release the pins without pull-ups when no board was found
    vSemaphoreDelete(busMutex);
}

bool StockBoard::probe() {
    Status status;
    uint8_t raw[statusLength]{};
    // Read first so nothing is written to a device that is not the stock board; once it is, clear whatever a previous
    // controller session left latched on a v1 board.
    if (xSemaphoreTake(busMutex, pdMS_TO_TICKS(100)) != pdTRUE)
        return false;
    wire.beginTransmission(i2cAddress);
    wire.write(reg::switches);
    bool ok = wire.endTransmission(false) == 0 && wire.requestFrom(i2cAddress, static_cast<uint8_t>(statusLength)) == statusLength;
    for (size_t i = 0; ok && i < statusLength; i++)
        raw[i] = static_cast<uint8_t>(wire.read());
    xSemaphoreGive(busMutex);
    if (!ok || !plausibleStatus(raw, sizeof(raw)))
        return false;
    status = *decodeStatus(raw, sizeof(raw));
    if (xSemaphoreTake(busMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        const auto frame = encodeSafeState();
        wire.beginTransmission(i2cAddress);
        wire.write(frame.data(), frame.size());
        wire.endTransmission();
        xSemaphoreGive(busMutex);
    }
    knob = status.steamKnob;
    version = status.protocol;
    ESP_LOGI(LOG_TAG, "Stock board v%u: coffee %.1f C, steam %.1f C, knob %d", status.protocol, status.coffeeTemp,
             status.steamTemp, status.steamKnob);
    return true;
}

void StockBoard::start(button_callback_t buttons, fault_callback_t fault) {
    buttonCallback = std::move(buttons);
    faultCallback = std::move(fault);
    xTaskCreate(loopTask, "StockBoard::loop", configMINIMAL_STACK_SIZE * 4, this, 2, &taskHandle);
}

void StockBoard::setHeater(Channel channel, bool on) { heater[static_cast<uint8_t>(channel)] = on; }

void StockBoard::setPump(int percent) { pump = percent < 0 ? 0 : (percent > 100 ? 100 : percent); }

void StockBoard::setBrewValve(bool open) { brewValve = open; }

void StockBoard::setHotWater(bool open) { hotWater = open; }

void StockBoard::setSteamTarget(float setpoint) { steamTarget = setpoint > 0.0f ? setpoint : 0.0f; }

void StockBoard::stop() {
    // The poll task builds and sends its command with the bus held, so clearing the outputs with the bus held too
    // leaves no command built from the old ones to follow the safe state.
    const bool locked = xSemaphoreTake(busMutex, pdMS_TO_TICKS(stopBusWaitMs)) == pdTRUE;
    heater[0] = false;
    heater[1] = false;
    pump = 0;
    brewValve = false;
    hotWater = false;
    steamTarget = 0.0f;
    feeding = false;
    if (!locked) {
        ESP_LOGE(LOG_TAG, "Bus held for over %lu ms; the next poll writes the stopped outputs",
                 static_cast<unsigned long>(stopBusWaitMs));
        return;
    }
    // Push the safe state now instead of on the next poll.
    const auto frame = encodeSafeState();
    wire.beginTransmission(i2cAddress);
    wire.write(frame.data(), frame.size());
    wire.endTransmission();
    xSemaphoreGive(busMutex);
}

float StockBoard::temperature(Channel channel) const {
    return healthy() ? temp[static_cast<uint8_t>(channel)].load() : NAN;
}

bool StockBoard::healthy() const { return linkHealthy.load(); }

Command StockBoard::buildCommand() {
    Command command;
    if (faulted.load()) { // latched until restart, like the controller's runaway shutdown
        feeding = false;
        command.leds = ledStatus;
        return command;
    }
    const bool brew = brewValve.load();
    const int pumpRequest = pump.load();
    const float target = steamTarget.load();
    // The pump is shared: a brew, flush or hot-water draw owns it and the thermoblock feed waits.
    const bool brewBusy = brew || pumpRequest > 0;
    const bool water = hotWater.load();
    const bool feed = steamFeed.update(knob.load(), target, temp[1].load(), brewBusy || water || !healthy(), feedConfig);
    feeding = feed;
    command.brewValve = brew;
    command.steamFeed = feed || water;
    if (pumpRequest > 0)
        command.pumpPercent = static_cast<float>(pumpRequest);
    else if (water)
        command.pumpPercent = hotWaterPumpPercent;
    else if (feed)
        command.pumpPercent = feedConfig.pumpPercent;
    command.coffeePercent = heater[0].load() ? 100.0f : 0.0f;
    command.steamPercent = heater[1].load() ? 100.0f : 0.0f;
    command.leds = (healthy() && !faulted.load() ? ledPower : ledStatus) | (brew ? ledS1 : 0) | (target > 0.0f ? ledS2 : 0);
    return command;
}

bool StockBoard::transfer(Status &status) {
    uint8_t buffer[statusLength]{};
    if (xSemaphoreTake(busMutex, pdMS_TO_TICKS(pollIntervalMs)) != pdTRUE)
        return false;
    const auto frame = encodeCommand(buildCommand(), valveMap); // with the bus held: see stop()
    wire.beginTransmission(i2cAddress);
    wire.write(frame.data(), frame.size());
    bool ok = wire.endTransmission() == 0;
    if (ok) {
        wire.beginTransmission(i2cAddress);
        wire.write(reg::switches);
        ok = wire.endTransmission(false) == 0 &&
             wire.requestFrom(i2cAddress, static_cast<uint8_t>(statusLength)) == statusLength;
        for (size_t i = 0; ok && i < statusLength; i++)
            buffer[i] = static_cast<uint8_t>(wire.read());
    }
    xSemaphoreGive(busMutex);
    if (!ok)
        return false;
    const auto decoded = decodeStatus(buffer, sizeof(buffer));
    if (!decoded)
        return false;
    status = *decoded;
    return true;
}

void StockBoard::publish(const Status &status) {
    temp[0] = status.coffeeTemp;
    temp[1] = status.steamTemp;
    knob = status.steamKnob;
    version = status.protocol;

    const bool pressed[3] = {status.s1, status.s2, status.power};
    for (uint8_t i = 0; i < 3; i++) {
        if (pressed[i] == buttonState[i])
            continue;
        buttonState[i] = pressed[i];
        if (buttonCallback)
            buttonCallback(i, pressed[i]);
    }

    if (!status.coffeeSensorOk())
        raise("coffee NTC fault");
    else if (!status.steamSensorOk())
        raise("steam NTC fault");
    else if (status.coffeeTemp > maxTemperature[0])
        raise("coffee over-temperature");
    else if (status.steamTemp > maxTemperature[1])
        raise("steam over-temperature");
    else if (status.faults & ~faultBit::linkTimeout)
        raise("board fault");
}

void StockBoard::raise(const char *reason) {
    if (faulted.exchange(true))
        return;
    ESP_LOGE(LOG_TAG, "Fault: %s", reason);
    heater[0] = false;
    heater[1] = false;
    pump = 0;
    steamTarget = 0.0f;
    if (faultCallback)
        faultCallback(reason);
}

void StockBoard::poll() {
    const uint32_t now = millis();
    Status status;
    const bool ok = transfer(status);
    link.onTransfer(ok, now);
    linkHealthy = link.healthy(now);
    if (ok)
        publish(status);
    if (linkHealthy) {
        wasHealthy = true;
    } else if (wasHealthy) {
        // v2 firmware drops its outputs after the same silence; v1 keeps the last command until power-off.
        raise("I2C link lost");
    }
}

void StockBoard::loopTask(void *arg) {
    auto *board = static_cast<StockBoard *>(arg);
    TickType_t lastWake = xTaskGetTickCount();
    while (true) {
        board->poll();
        xTaskDelayUntil(&lastWake, pdMS_TO_TICKS(pollIntervalMs));
    }
}
