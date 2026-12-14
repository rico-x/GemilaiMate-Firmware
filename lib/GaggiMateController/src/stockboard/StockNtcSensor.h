#ifndef STOCKNTCSENSOR_H
#define STOCKNTCSENSOR_H

// Coffee boiler temperature from the stock board's NTC (stock firmware untouched): an ADS1115 powered from the stock
// board's 5 V and isolated from the controller (ISO1540 class) sits on the J18 I2C pins. The same ADC reads the steam
// block NTC for display, the panel buttons and the steam knob. See NtcTap.h and docs/stock-ntc-tap.md.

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

    // Before setup(): true when an ADS1115 answers and AIN3 gives a plausible 5 V rail. Also takes the first steam
    // knob reading, so steamKnob() is valid right after.
    bool probe();
    // Before setup().
    void setButtonCallback(button_callback_t callback) { buttonCallback = std::move(callback); }
    bool steamKnob() const { return knobOpen.load(); }
    // Open knob from a fresh AIN3 sample: the changeover hands the loads back to the stock board for steam.
    bool knobOpenFresh() const;
    // Closed knob that the changeover may rely on: a fresh AIN3 sample reads closed and the last test current, within
    // knobProbeMaxAgeMs, confirmed that SW is really there (a broken tap also reads as closed). A failed, inconclusive
    // or unread test and every knob turn clear the confirmation at once.
    bool knobClosedConfirmed() const;
    // Tick of the last passed SW test; the changeover takes over only after a test that completed after its stop.
    uint32_t knobConfirmedMs() const { return knobConfirmation.lastPassMs(); }
    // No panel button or knob change for `ms`: a stock cycle started from the panel has ended. True when the panel has
    // not been touched since start.
    bool panelQuietFor(uint32_t ms) const;
    // Steam block temperature for display only: the stock board keeps the steam heating, nothing here acts on it.
    float steamTemperature() const { return steamValid() ? steamTemp.load() : 0.0f; }
    bool steamValid() const { return steamInitialized.load() && millis() - steamFreshMs.load() < staleTimeoutMs; }

    float read() override;
    bool isErrorState() override;
    void setup() override;

  private:
    bool readVolts(uint8_t channel, float &volts, bool fast = false);
    bool writeRegister(uint8_t reg, uint16_t value);
    bool readConversion(float &volts);
    void probeKnob(uint32_t now, float unloadedVolts);
    void notePanelActivity(uint32_t now);
    float freshSupply(uint32_t now) const;
    void loop();
    void loopTemperature();
    void loopSteam(uint32_t now, float supply);
    void loopPanel();
    void loopKnobPulse();
    void fail(const char *reason);
    [[noreturn]] static void monitorTask(void *arg);

    SoftWire wire;
    std::array<char, 8> txBuffer{};
    std::array<char, 8> rxBuffer{};
    error_callback_t errorCallback;
    button_callback_t buttonCallback;
    gm_stockboard::NtcDivider divider;
    gm_stockboard::NtcDivider steamDivider = gm_stockboard::steamNtcDivider();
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

    // The 5 V comes from AIN3 on every panel tick; the temperatures use it only while it is this fresh.
    static constexpr uint32_t supplyMaxAgeMs = 250;
    gm_stockboard::SupplyKnob supplyKnob;
    std::atomic<uint32_t> supplyMs{0};

    // Test current through R12 on AIN3 once a second while the knob reads closed.
    static constexpr uint8_t knobProbeTicks = 40;
    static constexpr uint32_t knobProbeMaxAgeMs = 1500;
    uint8_t knobProbeTimer = 0;
    uint8_t openCircuitCount = 0;
    gm_stockboard::KnobConfirmation knobConfirmation{knobProbeMaxAgeMs};

    std::atomic<uint32_t> panelActivityMs{0};
    std::atomic<bool> panelActivitySeen{false};

    std::atomic<float> steamTemp{0.0f};
    std::atomic<bool> steamInitialized{false};
    std::atomic<uint32_t> steamFreshMs{0};
    bool steamFaultLogged = false;

    // Two equal samples 25 ms apart: a press of 50 ms or longer is seen, a transition of the ladder is not.
    static constexpr uint32_t panelIntervalMs = 25;
    static constexpr uint8_t panelDebounceSamples = 2;
    gm_stockboard::Debounce<gm_stockboard::PanelButtons> panel;
    std::atomic<bool> knobOpen{false};
    // Button reports coalesce per index in the outbound queue, which sends one frame at a time and waits for its
    // ACK: the knob's press is held 400 ms, and the next press waits as long after the release.
    static constexpr uint8_t knobPulseTicks = 16;
    uint8_t knobPulseTimer = 0;
    bool knobReleasePending = false;
    bool knobTurnPending = false; // two quick turns cancel out, like two presses of a momentary steam button

    const char *LOG_TAG = "StockNtc";
};

#endif // STOCKNTCSENSOR_H
