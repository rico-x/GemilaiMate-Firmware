#include "StockNtcSensor.h"

using namespace gm_stockboard;

StockNtcSensor::StockNtcSensor(uint8_t sdaPin, uint8_t sclPin, error_callback_t error_callback, NtcDivider divider,
                               NtcTiming timing)
    : wire(sdaPin, sclPin), errorCallback(std::move(error_callback)), divider(divider), timing(timing) {
    wire.setTxBuffer(txBuffer.data(), txBuffer.size());
    wire.setRxBuffer(rxBuffer.data(), rxBuffer.size());
    wire.setTimeout_ms(20);
    wire.setDelay_us(10); // ~40 kHz, margin for the isolator
    wire.enablePullups(true);
    wire.begin();
}

StockNtcSensor::~StockNtcSensor() {
    if (taskHandle != nullptr)
        vTaskDelete(taskHandle);
    wire.end(); // release the pins without pull-ups when no tap was found
}

bool StockNtcSensor::readVolts(uint8_t channel, float &volts, bool fast) {
    const uint16_t config = ads1115::singleShotConfig(channel, fast);
    wire.beginTransmission(ads1115::address);
    wire.write(ads1115::regConfig);
    wire.write(static_cast<uint8_t>(config >> 8));
    wire.write(static_cast<uint8_t>(config & 0xFF));
    if (wire.endTransmission() != 0)
        return false;
    delay(fast ? ads1115::fastConversionMs : ads1115::conversionMs);
    wire.beginTransmission(ads1115::address);
    wire.write(ads1115::regConversion);
    if (wire.endTransmission(false) != 0 || wire.requestFrom(ads1115::address, static_cast<uint8_t>(2)) != 2)
        return false;
    const uint8_t high = static_cast<uint8_t>(wire.read());
    const uint8_t low = static_cast<uint8_t>(wire.read());
    volts = ads1115::countsToVolts(static_cast<int16_t>((high << 8) | low));
    return true;
}

bool StockNtcSensor::probe() {
    float supply = 0.0f;
    if (!readVolts(ads1115::supplyChannel, supply))
        return false;
    if (supply < tapSupplyMin || supply > tapSupplyMax) {
        ESP_LOGW(LOG_TAG, "ADS1115 on the stock tap reads %.2f V on AIN1, expected the stock 5 V", supply);
        return false;
    }
    float node = 0.0f;
    if (readVolts(ads1115::nodeChannel, node)) {
        const auto reading = convertTap(node, supply, divider);
        ESP_LOGI(LOG_TAG, "Stock NTC tap: %.3f V / %.3f V, %.1f C (%s)", node, supply, reading.temperature,
                 tapFaultName(reading.fault));
    }
    float ladder = NAN;
    float knobVolts = NAN;
    readVolts(ads1115::ladderChannel, ladder);
    readVolts(ads1115::knobChannel, knobVolts);
    bool open = false;
    const bool knobKnown = decodeKnob(knobVolts / supply, open);
    if (knobKnown) {
        knob.state = open;
        knobOpen = open;
    }
    ESP_LOGI(LOG_TAG, "Stock panel: buttons %.3f V, steam knob %.3f V (%s)", ladder, knobVolts,
             knobKnown ? (open ? "open" : "closed") : "unknown");
    lastSupply = supply;
    return true;
}

float StockNtcSensor::read() { return isErrorState() ? 0.0f : temperature; }

bool StockNtcSensor::isErrorState() { return fault || !filterInitialized || millis() - lastFreshMs >= staleTimeoutMs; }

void StockNtcSensor::fail(const char *reason) {
    if (fault)
        return;
    fault = true;
    ESP_LOGE(LOG_TAG, "Stock NTC fault: %s (last temperature=%.2f)", reason, temperature);
    if (errorCallback)
        errorCallback();
}

void StockNtcSensor::setup() {
    lastFreshMs = millis();
    lastSampleMs = lastFreshMs;
    staleTimeoutMs = std::max<uint32_t>(1000u, 3u * timing.updateIntervalMs);
    xTaskCreate(monitorTask, "StockNtc::monitor", configMINIMAL_STACK_SIZE * 4, this, 1, &taskHandle);
}

// Every panelIntervalMs: the panel, and the temperature on every tick that completes its own interval.
void StockNtcSensor::loop() {
    const uint32_t ticksPerTemperature = std::max<uint32_t>(1u, (timing.updateIntervalMs + panelIntervalMs / 2) / panelIntervalMs);
    if (tick++ % ticksPerTemperature == 0)
        loopTemperature();
    loopPanel();
}

void StockNtcSensor::loopTemperature() {
    if (fault)
        return; // latched until restart, like NtcThermistor
    const uint32_t now = millis();
    float node = 0.0f;
    float supply = 0.0f;
    if (!readVolts(ads1115::supplyChannel, supply) || !readVolts(ads1115::nodeChannel, node)) {
        lastSupply = NAN;
        if (now - lastFreshMs >= staleTimeoutMs)
            fail("ADS1115 stopped answering");
        return;
    }
    lastSupply = supply >= tapSupplyMin && supply <= tapSupplyMax ? supply : NAN;
    const uint32_t elapsedMs = now - lastSampleMs;
    lastSampleMs = now;
    const auto reading = convertTap(node, supply, divider);
    const bool invalid = reading.fault != TapFault::None || !std::isfinite(reading.temperature) || reading.temperature <= 0.0f;
    if (invalid)
        ESP_LOGW(LOG_TAG, "Invalid reading: %s, node %.3f V, supply %.3f V", tapFaultName(reading.fault), node, supply);
    if (faultWindow.update(invalid, elapsedMs)) {
        fail(reading.fault != TapFault::None ? tapFaultName(reading.fault) : "invalid readings persisted");
        return;
    }
    if (invalid)
        return;
    const float alpha = timing.alpha(now - lastFreshMs);
    temperature = filterInitialized ? alpha * reading.temperature + (1.0f - alpha) * temperature : reading.temperature;
    filterInitialized = true;
    lastFreshMs = now;
    if (temperature > MAX_SAFE_TEMP)
        fail("maximum safe temperature exceeded");
}

void StockNtcSensor::loopPanel() {
    if (!std::isfinite(lastSupply))
        return; // no trusted 5 V to compare against
    float volts = 0.0f;
    PanelButtons sample;
    if (readVolts(ads1115::ladderChannel, volts, true) && decodeLadder(volts / lastSupply, ladderDivider, sample)) {
        const PanelButtons before = panel.state;
        if (panel.update(sample, panelDebounceSamples)) {
            const PanelButtons &now = panel.state;
            ESP_LOGI(LOG_TAG, "Stock panel: S1 %d, S2 %d, Power %d (%.3f V)", now.s1, now.s2, now.power, volts);
            if (buttonCallback && now.s1 != before.s1)
                buttonCallback(s1Index, now.s1);
            if (buttonCallback && now.s2 != before.s2)
                buttonCallback(s2Index, now.s2);
        }
    }
    if (knobReleaseIn > 0) { // a turn is being reported; the next one waits until its release has gone out
        if (--knobReleaseIn == 0 && buttonCallback)
            buttonCallback(knobIndex, false);
        return;
    }
    bool open = false;
    if (readVolts(ads1115::knobChannel, volts, true) && decodeKnob(volts / lastSupply, open) &&
        knob.update(open, panelDebounceSamples)) {
        knobOpen = open;
        ESP_LOGI(LOG_TAG, "Stock panel: steam knob %s (%.3f V)", open ? "open" : "closed", volts);
        if (buttonCallback) { // one momentary press per turn: opening enters steam mode, closing leaves it
            buttonCallback(knobIndex, true);
            knobReleaseIn = knobPulseTicks;
        }
    }
}

[[noreturn]] void StockNtcSensor::monitorTask(void *arg) {
    auto *sensor = static_cast<StockNtcSensor *>(arg);
    TickType_t lastWake = xTaskGetTickCount();
    while (true) {
        sensor->loop();
        xTaskDelayUntil(&lastWake, pdMS_TO_TICKS(panelIntervalMs));
    }
}
