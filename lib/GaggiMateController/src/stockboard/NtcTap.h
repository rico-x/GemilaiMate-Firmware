#pragma once

// Coffee boiler temperature taken from the Gemilai stock board's own NTC while the stock firmware keeps running:
// an ADS1115 on the stock side measures the NTC divider node and the 5 V that feeds it, so the ratio matches what the
// stock MCU's ADC sees. Contract and wiring: docs/stock-ntc-tap.md. STL only, covered by the host tests.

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

namespace ads1115 {
inline constexpr uint8_t address = 0x48; // ADDR to GND
inline constexpr uint8_t regConversion = 0x00;
inline constexpr uint8_t regConfig = 0x01;
inline constexpr uint8_t nodeChannel = 0;   // AIN0: NTC divider node
inline constexpr uint8_t supplyChannel = 1; // AIN1: the 5 V feeding the pull-up
inline constexpr uint32_t conversionMs = 9; // 128 SPS
inline constexpr float fullScaleVolts = 6.144f;

// Single-shot AINx against GND, +-6.144 V, 128 SPS, comparator off.
inline constexpr uint16_t singleShotConfig(uint8_t channel) {
    return static_cast<uint16_t>((1u << 15) | ((0b100u | (channel & 0b11u)) << 12) | (0b000u << 9) | (1u << 8) |
                                 (0b100u << 5) | 0b11u);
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
