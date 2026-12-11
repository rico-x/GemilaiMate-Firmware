#ifndef STOCKNTCSENSOR_H
#define STOCKNTCSENSOR_H

// Coffee boiler temperature from the stock board's NTC (stock firmware untouched): an ADS1115 powered from the stock
// board's 5 V and isolated from the controller (ISO1540 class) sits on the J18 I2C pins. Its spare inputs read the
// panel buttons and the steam knob. See NtcTap.h and docs/stock-ntc-tap.md.

#include "NtcTap.h"
#include <Arduino.h>
#include <SoftWire.h>
#include <array>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <functional>
#include <peripherals/NtcTiming.h>
#include <peripherals/TemperatureSensor.h>

class StockNtcSensor : public TemperatureSensor {
  public:
    using error_callback_t = std::function<void()>;
    // Panel as controller button indices: 0 = S1 (brew), 1 = steam knob, 2 = S2 (recipe). S1 and S2 report their
    // level; the knob reports a 400 ms press on every turn, since the display runs momentary buttons for S1 and S2.
    // Power is only logged.
    using button_callback_t = std::function<void(uint8_t index, bool pressed)>;
    static constexpr uint8_t s1Index = 0;
    static constexpr uint8_t knobIndex = 1;
    static constexpr uint8_t s2Index = 2;

    StockNtcSensor(uint8_t sdaPin, uint8_t sclPin, error_callback_t error_callback,
                   gm_stockboard::NtcDivider divider = {}, NtcTiming timing = {100, 1120.355f});
    ~StockNtcSensor() override;
    StockNtcSensor(const StockNtcSensor &) = delete;
    StockNtcSensor &operator=(const StockNtcSensor &) = delete;

    // Before setup(): true when an ADS1115 answers and reads a plausible 5 V rail on AIN1. Also takes the first
    // steam knob reading, so steamKnob() is valid right after.
    bool probe();
    // Before setup().
    void setButtonCallback(button_callback_t callback) { buttonCallback = std::move(callback); }
    bool steamKnob() const { return knobOpen.load(); }

    float read() override;
    bool isErrorState() override;
    void setup() override;

  private:
    bool readVolts(uint8_t channel, float &volts, bool fast = false);
    void loop();
    void loopTemperature();
    void loopPanel();
    void fail(const char *reason);
    [[noreturn]] static void monitorTask(void *arg);

    SoftWire wire;
    std::array<char, 8> txBuffer{};
    std::array<char, 8> rxBuffer{};
    error_callback_t errorCallback;
    button_callback_t buttonCallback;
    gm_stockboard::NtcDivider divider;
    gm_stockboard::LadderDivider ladderDivider;
    NtcTiming timing;
    NtcFaultWindow faultWindow;
    xTaskHandle taskHandle = nullptr;

    volatile float temperature = 0.0f;
    volatile bool fault = false;
    bool filterInitialized = false;
    volatile uint32_t lastFreshMs = 0;
    uint32_t lastSampleMs = 0;
    uint32_t staleTimeoutMs = 1000;
    uint32_t tick = 0;
    float lastSupply = NAN; // 5 V of the last temperature cycle, the reference for the panel levels

    // Two equal samples 25 ms apart: a press of 50 ms or longer is seen, a transition of the ladder is not.
    static constexpr uint32_t panelIntervalMs = 25;
    static constexpr uint8_t panelDebounceSamples = 2;
    // Button reports coalesce per index in the outbound queue, which sends one frame at a time and waits for its
    // ACK, so the knob's release goes out 400 ms after its press.
    static constexpr uint8_t knobPulseTicks = 16;
    uint8_t knobReleaseIn = 0;
    gm_stockboard::Debounce<gm_stockboard::PanelButtons> panel;
    gm_stockboard::Debounce<bool> knob;
    std::atomic<bool> knobOpen{false};

    const char *LOG_TAG = "StockNtc";
};

#endif // STOCKNTCSENSOR_H
