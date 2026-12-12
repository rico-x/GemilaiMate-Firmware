#pragma once

// Coffee boiler and steam block temperatures taken from the Gemilai stock board's own NTCs while the stock firmware
// keeps running: an ADS1115 on the stock side measures both NTC divider nodes and the 5 V that feeds them, so the
// ratios match what the stock MCU's ADC sees. The same ADC reads the panel: the Power/S1/S2 resistor ladder, and the
// steam knob switch, which shares its input with the 5 V. Contract and wiring: docs/stock-ntc-tap.md. STL only, covered
// by the host tests.

#include <atomic>
#include <cmath>
#include <cstdint>

namespace gm_stockboard {

// CRM3007L README: 10 kOhm NTC to GND, 1 kOhm pull-up to 5 V. R25 and Beta are a least-squares fit to the coffee
// lookup table of CRM3007L.FW (sensors.c): 50..110 C within 0.1 C. Check against a reference probe on our board.
struct NtcDivider {
    float pullupOhms = 1000.0f;
    float r25Ohms = 10190.0f;
    float beta = 4262.0f;
};

// The steam block NTC on the same kind of divider, fitted to the steam column of the same table: 50..110 C within
// 0.55 C. Above 110 C, where the block works, the Beta model extrapolates.
inline NtcDivider steamNtcDivider() {
    NtcDivider divider;
    divider.r25Ohms = 10397.0f;
    divider.beta = 4268.0f;
    return divider;
}

namespace ads1115 {
inline constexpr uint8_t address = 0x48; // ADDR to GND
inline constexpr uint8_t regConversion = 0x00;
inline constexpr uint8_t regConfig = 0x01;
inline constexpr uint8_t nodeChannel = 0;       // AIN0: coffee NTC divider node (NTC1)
inline constexpr uint8_t steamChannel = 1;      // AIN1: steam block NTC divider node (NTC2)
inline constexpr uint8_t ladderChannel = 2;     // AIN2: Power/S1/S2 resistor ladder (PCB-C.2)
inline constexpr uint8_t supplyKnobChannel = 3; // AIN3: the 5 V and the steam knob switch (SW), see SupplyKnob
inline constexpr uint32_t conversionMs = 9;     // 128 SPS, temperature
inline constexpr uint32_t fastConversionMs = 2; // 860 SPS, panel levels
inline constexpr float fullScaleVolts = 6.144f;

// Single-shot AINx against GND, +-6.144 V, comparator off; 128 SPS, or 860 SPS when fast.
inline constexpr uint16_t singleShotConfig(uint8_t channel, bool fast = false) {
    return static_cast<uint16_t>((1u << 15) | ((0b100u | (channel & 0b11u)) << 12) | (0b000u << 9) | (1u << 8) |
                                 ((fast ? 0b111u : 0b100u) << 5) | 0b11u);
}

inline float countsToVolts(int16_t counts) { return counts * fullScaleVolts / 32768.0f; }
} // namespace ads1115

enum class TapFault : uint8_t { None, Supply, Open, Short };

struct TapReading {
    float temperature = NAN;
    TapFault fault = TapFault::None;
};

// Same limits as the stock firmware (ADC 10..4085 of 4096) plus a sane 5 V rail.
inline constexpr float tapSupplyMin = 4.5f;
inline constexpr float tapSupplyMax = 5.5f;
inline constexpr float tapRatioMin = 10.0f / 4096.0f;
inline constexpr float tapRatioMax = 4085.0f / 4096.0f;

inline float ntcTemperature(float resistanceOhms, const NtcDivider &divider) {
    constexpr float t25 = 298.15f;
    return 1.0f / (1.0f / t25 + std::log(resistanceOhms / divider.r25Ohms) / divider.beta) - 273.15f;
}

inline TapReading convertTap(float nodeVolts, float supplyVolts, const NtcDivider &divider) {
    TapReading reading;
    if (!(supplyVolts >= tapSupplyMin && supplyVolts <= tapSupplyMax)) {
        reading.fault = TapFault::Supply;
        return reading;
    }
    const float ratio = nodeVolts / supplyVolts;
    if (!(ratio >= tapRatioMin)) {
        reading.fault = TapFault::Short;
        return reading;
    }
    if (ratio > tapRatioMax) {
        reading.fault = TapFault::Open;
        return reading;
    }
    reading.temperature = ntcTemperature(divider.pullupOhms * ratio / (1.0f - ratio), divider);
    return reading;
}

// Panel buttons. CRM3007L README: Power, S1 and S2 each connect PCB-C.1 (5 V) to the analog line through 1, 10 and
// 30 kOhm, with 10 kOhm to GND on the input. Check the values on our board revision.
struct LadderDivider {
    float pulldownOhms = 10000.0f;
    float powerOhms = 1000.0f;
    float s1Ohms = 10000.0f;
    float s2Ohms = 30000.0f;
};

struct PanelButtons {
    bool s1 = false;
    bool s2 = false;
    bool power = false;
    bool operator==(const PanelButtons &other) const {
        return s1 == other.s1 && s2 == other.s2 && power == other.power;
    }
};

// Farther than this from every expected level (a contact in transition, a misread) the sample is dropped.
inline constexpr float ladderTolerance = 0.06f;

inline float ladderRatio(float buttonOhms, const LadderDivider &divider) {
    return divider.pulldownOhms / (divider.pulldownOhms + buttonOhms);
}

// Line voltage as a fraction of the 5 V to the pressed buttons. S1 + S2 together is a level of its own; Power with
// anything else reads as Power alone, as on the stock board.
inline bool decodeLadder(float ratio, const LadderDivider &divider, PanelButtons &buttons) {
    struct Level {
        float ratio;
        PanelButtons buttons;
    };
    const float s1AndS2 = divider.s1Ohms * divider.s2Ohms / (divider.s1Ohms + divider.s2Ohms);
    const Level levels[] = {{0.0f, {false, false, false}},
                            {ladderRatio(divider.s2Ohms, divider), {false, true, false}},
                            {ladderRatio(divider.s1Ohms, divider), {true, false, false}},
                            {ladderRatio(s1AndS2, divider), {true, true, false}},
                            {ladderRatio(divider.powerOhms, divider), {false, false, true}}};
    const Level *best = nullptr;
    for (const auto &level : levels) {
        if (best == nullptr || std::fabs(ratio - level.ratio) < std::fabs(ratio - best->ratio))
            best = &level;
    }
    if (!(std::fabs(ratio - best->ratio) <= ladderTolerance))
        return false;
    buttons = best->buttons;
    return true;
}

// Takes a new state after `needed` equal samples in a row; returns true when the state changed.
template <typename T> struct Debounce {
    T state{};
    T candidate{};
    uint8_t count = 0;

    bool update(const T &sample, uint8_t needed) {
        if (sample == state) {
            count = 0;
            return false;
        }
        if (count == 0 || !(sample == candidate)) {
            candidate = sample;
            count = 0;
        }
        if (++count < needed)
            return false;
        state = sample;
        count = 0;
        return true;
    }
};

// AIN3 sits behind 100 kOhm from the 5 V and 100 kOhm from SW. The steam knob switch is active low (CRM3007L README):
// a closed knob leaves SW pulled up to the same 5 V, no current flows and AIN3 reads the rail; an open knob grounds SW
// and AIN3 reads the rail through the 1:1 divider. Either way the reading gives the 5 V, and its level gives the knob.
inline constexpr float knobSplitVolts = 3.75f; // open is at most 5.5 V * 0.55, closed at least 4.5 V
inline constexpr float supplyKnobMinVolts = 1.5f; // below this SW or the tap wiring is broken
inline constexpr float knobOpenRatioNominal = 0.5f;
inline constexpr float knobOpenRatioMin = 0.45f;
inline constexpr float knobOpenRatioMax = 0.55f;

struct SupplyKnob {
    float openRatio = knobOpenRatioNominal; // refined on every turn of the knob, the 5 V barely moves meanwhile
    Debounce<bool> knob;                    // state: open
    float lastVolts = NAN;                  // last sample of the confirmed knob state
    float supply = NAN;

    struct Result {
        bool valid = false;   // `supply` was updated from this sample
        bool changed = false; // the knob state changed
    };

    // A sample of the other knob state is not used for the 5 V until the state is confirmed.
    Result update(float volts, uint8_t debounceSamples) {
        Result result;
        if (!(volts >= supplyKnobMinVolts))
            return result;
        const bool open = volts < knobSplitVolts;
        result.changed = knob.update(open, debounceSamples);
        if (open != knob.state)
            return result;
        if (result.changed && std::isfinite(lastVolts)) {
            const float ratio = open ? volts / lastVolts : lastVolts / volts;
            if (ratio >= knobOpenRatioMin && ratio <= knobOpenRatioMax)
                openRatio = 0.7f * openRatio + 0.3f * ratio;
        }
        lastVolts = volts;
        supply = open ? volts / openRatio : volts;
        result.valid = true;
        return result;
    }
};

// A closed knob and a broken SW tap both leave AIN3 at the rail, so the closed state is checked with a test current:
// R12, 1 MOhm from the ADS1115 ALERT/RDY pin to AIN3, is switched to GND by turning the comparator on with thresholds
// it always exceeds (ALERT asserts low after the first conversion and stays low) and off again (COMP_QUE = 11 puts
// the pin in high impedance). Against 100 kOhm to the 5 V and 100 kOhm plus the stock pull-up (at most 43 kOhm) to
// SW, a closed knob keeps AIN3 at 0.944..0.952 of its unloaded level; with SW cut off it drops to 0.909. A ratio near 1
// means the test current did not flow (or SW is shorted to the 5 V), which proves nothing either.
enum class KnobProbe : uint8_t { Closed, OpenCircuit, Inconclusive };

inline constexpr float knobProbeClosedMin = 0.930f;
inline constexpr float knobProbeClosedMax = 0.965f;
inline constexpr float knobProbeOpenCircuitMax = 0.925f;

inline KnobProbe classifyKnobProbe(float unloadedVolts, float probedVolts) {
    if (!(unloadedVolts >= knobSplitVolts) || !(probedVolts > 0.0f))
        return KnobProbe::Inconclusive;
    const float ratio = probedVolts / unloadedVolts;
    if (ratio >= knobProbeClosedMin && ratio <= knobProbeClosedMax)
        return KnobProbe::Closed;
    if (ratio <= knobProbeOpenCircuitMax)
        return KnobProbe::OpenCircuit;
    return KnobProbe::Inconclusive;
}

// The steam knob as confirmed by the SW tap test. A pass holds for maxAgeMs; a failed, inconclusive or unread test
// and every knob turn clear it at once, so an earlier pass never covers a tap found broken since. Written by the
// sensor task, read by the controller loop.
class KnobConfirmation {
  public:
    explicit KnobConfirmation(uint32_t maxAgeMs) : maxAgeMs(maxAgeMs) {}
    void record(KnobProbe result, uint32_t now) {
        if (result != KnobProbe::Closed) {
            passed = false;
            return;
        }
        passMs = now; // before the flag: a reader that sees the flag also sees this time
        passed = true;
    }
    void clear() { passed = false; }
    bool confirmed(uint32_t now) const { return passed.load() && now - passMs.load() <= maxAgeMs; }
    uint32_t lastPassMs() const { return passMs.load(); }

  private:
    const uint32_t maxAgeMs;
    std::atomic<bool> passed{false};
    std::atomic<uint32_t> passMs{0};
};

namespace ads1115 {
inline constexpr uint8_t regLoThresh = 0x02;
inline constexpr uint8_t regHiThresh = 0x03;
inline constexpr uint16_t probeLoThresh = 0x8000; // no reading falls below: ALERT never deasserts by itself
inline constexpr uint16_t probeHiThresh = 0x8001; // every reading exceeds it; Lo MSB = 1 keeps conversion-ready off
inline constexpr uint32_t probeSettleMs = 8;      // several 860 SPS conversions after ALERT pulled AIN3 down

// Continuous AIN3 at 860 SPS, traditional comparator, active low, not latching, assert after one conversion.
inline constexpr uint16_t knobProbeConfig() {
    return static_cast<uint16_t>((1u << 15) | ((0b100u | supplyKnobChannel) << 12) | (0b000u << 9) | (0u << 8) |
                                 (0b111u << 5) | 0b00u);
}
} // namespace ads1115

// The emergency limit acts on every valid sample; the smoothed value is only for the PID and the display.
inline bool overTemperature(const TapReading &reading, float limitCelsius) {
    return reading.fault == TapFault::None && std::isfinite(reading.temperature) && reading.temperature > limitCelsius;
}

inline const char *tapFaultName(TapFault fault) {
    switch (fault) {
    case TapFault::Supply:
        return "5 V out of range";
    case TapFault::Open:
        return "NTC open";
    case TapFault::Short:
        return "NTC shorted";
    default:
        return "none";
    }
}

} // namespace gm_stockboard
