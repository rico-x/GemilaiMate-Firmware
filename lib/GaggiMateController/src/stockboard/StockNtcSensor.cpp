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
    return readConversion(volts);
}

bool StockNtcSensor::writeRegister(uint8_t reg, uint16_t value) {
    wire.beginTransmission(ads1115::address);
    wire.write(reg);
    wire.write(static_cast<uint8_t>(value >> 8));
    wire.write(static_cast<uint8_t>(value & 0xFF));
    return wire.endTransmission() == 0;
}

bool StockNtcSensor::readConversion(float &volts) {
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
    float supplyKnobVolts = NAN;
    if (!readVolts(ads1115::supplyKnobChannel, supplyKnobVolts))
        return false;
    supplyKnob = SupplyKnob{};
    const bool decoded = supplyKnob.update(supplyKnobVolts, 1).valid;
    const float supply = supplyKnob.supply;
    if (!decoded || supply < tapSupplyMin || supply > tapSupplyMax) {
        ESP_LOGW(LOG_TAG, "ADS1115 on the stock tap reads %.2f V on AIN3, expected the stock 5 V or half of it", supplyKnobVolts);
        return false;
    }
    supplyMs = millis();
    knobOpen = supplyKnob.knob.state;
    float node = NAN;
    float steam = NAN;
    float ladder = NAN;
    readVolts(ads1115::nodeChannel, node);
    readVolts(ads1115::steamChannel, steam);
    readVolts(ads1115::ladderChannel, ladder);
    const auto coffee = convertTap(node, supply, divider);
    const auto block = convertTap(steam, supply, steamDivider);
    ESP_LOGI(LOG_TAG, "Stock NTC tap: %.3f V / %.3f V, %.1f C (%s)", node, supply, coffee.temperature,
             tapFaultName(coffee.fault));
    ESP_LOGI(LOG_TAG, "Stock steam block: %.3f V, %.1f C (%s)", steam, block.temperature, tapFaultName(block.fault));
    ESP_LOGI(LOG_TAG, "Stock panel: buttons %.3f V, AIN3 %.3f V, steam knob %s", ladder, supplyKnobVolts,
             supplyKnob.knob.state ? "open" : "closed");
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

float StockNtcSensor::freshSupply(uint32_t now) const {
    return now - supplyMs.load() <= supplyMaxAgeMs ? supplyKnob.supply : NAN;
}

bool StockNtcSensor::knobClosedConfirmed() const {
    const uint32_t now = millis();
    return !knobOpen.load() && now - supplyMs.load() <= supplyMaxAgeMs && knobConfirmation.confirmed(now);
}

bool StockNtcSensor::knobOpenFresh() const {
    return knobOpen.load() && millis() - supplyMs.load() <= supplyMaxAgeMs;
}

bool StockNtcSensor::panelQuietFor(uint32_t ms) const {
    return !panelActivitySeen.load() || millis() - panelActivityMs.load() >= ms;
}

void StockNtcSensor::notePanelActivity(uint32_t now) {
    panelActivityMs = now;
    panelActivitySeen = true;
}

// R12 pulls AIN3 towards GND only while the comparator holds ALERT low. Continuous conversions keep the comparator
// state across samples; the next single-shot config (COMP_QUE = 11) releases ALERT and AIN3 recovers well before the
// next panel tick reads it.
void StockNtcSensor::probeKnob(uint32_t now, float unloadedVolts) {
    float probed = NAN;
    // Thresholds every time: an ADS1115 that lost power is back at the defaults, under which ALERT never asserts.
    bool ok = writeRegister(ads1115::regLoThresh, ads1115::probeLoThresh) &&
              writeRegister(ads1115::regHiThresh, ads1115::probeHiThresh) &&
              writeRegister(ads1115::regConfig, ads1115::knobProbeConfig());
    if (ok) {
        delay(ads1115::probeSettleMs);
        ok = readConversion(probed);
    }
    writeRegister(ads1115::regConfig, ads1115::singleShotConfig(ads1115::supplyKnobChannel, true)); // ALERT off
    const KnobProbe result = ok ? classifyKnobProbe(unloadedVolts, probed) : KnobProbe::Inconclusive;
    knobConfirmation.record(result, now);
    if (!ok) {
        ESP_LOGD(LOG_TAG, "SW tap test not read");
        return;
    }
    switch (result) {
    case KnobProbe::Closed:
        openCircuitCount = 0;
        return;
    case KnobProbe::OpenCircuit:
        if (openCircuitCount < 3 && ++openCircuitCount == 3)
            ESP_LOGE(LOG_TAG, "SW tap open: AIN3 %.3f V drops to %.3f V under the test current, steam knob unknown",
                     unloadedVolts, probed);
        return;
    default:
        ESP_LOGD(LOG_TAG, "SW tap test inconclusive: AIN3 %.3f V, %.3f V under the test current", unloadedVolts, probed);
        return;
    }
}

// Every panelIntervalMs: the panel and the 5 V, and the temperatures on every tick that completes their interval.
void StockNtcSensor::loop() {
    loopPanel();
    const uint32_t ticksPerTemperature = std::max<uint32_t>(1u, (timing.updateIntervalMs + panelIntervalMs / 2) / panelIntervalMs);
    if (tick++ % ticksPerTemperature == 0)
        loopTemperature();
}

void StockNtcSensor::loopTemperature() {
    const uint32_t now = millis();
    const float supply = freshSupply(now); // NaN when stale: convertTap reports a supply fault
    if (!fault) {
        float node = 0.0f;
        if (!readVolts(ads1115::nodeChannel, node)) {
            if (now - lastFreshMs >= staleTimeoutMs)
                fail("ADS1115 stopped answering");
        } else {
            const uint32_t elapsedMs = now - lastSampleMs;
            lastSampleMs = now;
            const auto reading = convertTap(node, supply, divider);
            const bool invalid =
                reading.fault != TapFault::None || !std::isfinite(reading.temperature) || reading.temperature <= 0.0f;
            if (invalid)
                ESP_LOGW(LOG_TAG, "Invalid reading: %s, node %.3f V, supply %.3f V", tapFaultName(reading.fault), node, supply);
            if (overTemperature(reading, MAX_SAFE_TEMP)) {
                temperature = reading.temperature;
                fail("maximum safe temperature exceeded");
            } else if (faultWindow.update(invalid, elapsedMs)) {
                fail(reading.fault != TapFault::None ? tapFaultName(reading.fault) : "invalid readings persisted");
            } else if (!invalid) {
                const float alpha = timing.alpha(now - lastFreshMs);
                temperature =
                    filterInitialized ? alpha * reading.temperature + (1.0f - alpha) * temperature : reading.temperature;
                filterInitialized = true;
                lastFreshMs = now;
            }
        }
    }
    loopSteam(now, supply);
}

// Display only: an invalid steam reading shows as no reading and trips nothing.
void StockNtcSensor::loopSteam(uint32_t now, float supply) {
    float node = 0.0f;
    if (!readVolts(ads1115::steamChannel, node))
        return;
    const auto reading = convertTap(node, supply, steamDivider);
    if (reading.fault != TapFault::None || !std::isfinite(reading.temperature)) {
        if (!steamFaultLogged)
            ESP_LOGW(LOG_TAG, "Steam block reading invalid: %s, node %.3f V, supply %.3f V", tapFaultName(reading.fault),
                     node, supply);
        steamFaultLogged = true;
        return;
    }
    steamFaultLogged = false;
    const float alpha = timing.alpha(now - steamFreshMs.load());
    const float previous = steamTemp.load();
    steamTemp = steamInitialized.load() ? alpha * reading.temperature + (1.0f - alpha) * previous : reading.temperature;
    steamInitialized = true;
    steamFreshMs = now;
}

void StockNtcSensor::loopPanel() {
    const uint32_t now = millis();
    float volts = 0.0f;
    if (readVolts(ads1115::supplyKnobChannel, volts, true)) {
        const auto result = supplyKnob.update(volts, panelDebounceSamples);
        if (result.valid)
            supplyMs = now;
        if (result.changed) {
            notePanelActivity(now);
            knobConfirmation.clear(); // a closed knob is confirmed again by a test after the turn
            knobProbeTimer = 0;
            knobOpen = supplyKnob.knob.state;
            ESP_LOGI(LOG_TAG, "Stock panel: steam knob %s (AIN3 %.3f V, divider %.3f)", knobOpen ? "open" : "closed", volts,
                     supplyKnob.openRatio);
            knobTurnPending = !knobTurnPending;
        }
        if (result.valid && !supplyKnob.knob.state && ++knobProbeTimer >= knobProbeTicks) {
            knobProbeTimer = 0;
            probeKnob(now, volts);
        }
    }
    loopKnobPulse();

    const float supply = freshSupply(now);
    PanelButtons sample;
    if (std::isfinite(supply) && readVolts(ads1115::ladderChannel, volts, true) &&
        decodeLadder(volts / supply, ladderDivider, sample)) {
        const PanelButtons before = panel.state;
        if (panel.update(sample, panelDebounceSamples)) {
            notePanelActivity(now);
            const PanelButtons &state = panel.state;
            ESP_LOGI(LOG_TAG, "Stock panel: S1 %d, S2 %d, Power %d (%.3f V)", state.s1, state.s2, state.power, volts);
            if (buttonCallback && state.s1 != before.s1)
                buttonCallback(s1Index, state.s1);
            if (buttonCallback && state.s2 != before.s2)
                buttonCallback(s2Index, state.s2);
        }
    }
}

// One momentary press per turn of the knob: opening enters steam mode, closing leaves it.
void StockNtcSensor::loopKnobPulse() {
    if (knobPulseTimer > 0 && --knobPulseTimer == 0 && knobReleasePending) {
        if (buttonCallback)
            buttonCallback(knobIndex, false);
        knobReleasePending = false;
        knobPulseTimer = knobPulseTicks; // gap before the next press
    }
    if (knobPulseTimer == 0 && knobTurnPending) {
        knobTurnPending = false;
        if (buttonCallback) {
            buttonCallback(knobIndex, true);
            knobReleasePending = true;
            knobPulseTimer = knobPulseTicks;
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
