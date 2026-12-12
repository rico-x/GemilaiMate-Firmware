#pragma once

// Register protocol of the Gemilai 3007 stock control board running the CRM3007L.FW I2C slave firmware
// (banoz/CRM3007L.FW, branch i2c-slave). The board keeps its triacs, NTCs and zero-cross detector; the controller
// reads the switches and temperatures and writes valves, pump and heater power. Contract: docs/stock-board.md.
// STL only, so the host tests cover it without the Arduino runtime.

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace gm_stockboard {

inline constexpr uint8_t i2cAddress = 0x10;

// Version 1 (banoz i2c-slave) leaves registers 0x05 and 0x07 at zero; version 2 reports itself in 0x05.
inline constexpr uint8_t protocolV1 = 0;
inline constexpr uint8_t protocolV2 = 2;

// Only a board that drops its outputs on I2C silence may carry the loads: v1 keeps its last command, a heater included,
// when the controller hangs or restarts.
inline constexpr bool supportsLoadControl(uint8_t protocol) { return protocol >= protocolV2; }

namespace reg {
inline constexpr uint8_t switches = 0x00;
inline constexpr uint8_t coffeeTemp = 0x01; // deci-degrees C, little-endian, 0xFFFF on a sensor fault
inline constexpr uint8_t steamTemp = 0x03;
inline constexpr uint8_t version = 0x05;    // v2
inline constexpr uint8_t psmCounter = 0x06; // low byte of the pump cycle counter
inline constexpr uint8_t faults = 0x07;     // v2
inline constexpr uint8_t controls = 0x08;
inline constexpr uint8_t valves = 0x09;
inline constexpr uint8_t pumpPower = 0x0A;
inline constexpr uint8_t coffeePower = 0x0B; // applied only while the coffee setpoint is 0
inline constexpr uint8_t steamPower = 0x0C;  // v2: the v1 firmware computes it but drives no output
inline constexpr uint8_t coffeeSetpoint = 0x0D;
inline constexpr uint8_t pidKp = 0x0E;
inline constexpr uint8_t pidKi = 0x10;
inline constexpr uint8_t pidKd = 0x12;
} // namespace reg

namespace switchBit {
inline constexpr uint8_t power = 1 << 1;
inline constexpr uint8_t s1 = 1 << 2;
inline constexpr uint8_t s2 = 1 << 3;
inline constexpr uint8_t steamKnob = 1 << 4;
} // namespace switchBit

namespace valveBit {
inline constexpr uint8_t k3Coffee = 1 << 0;
inline constexpr uint8_t k2Steam = 1 << 1;
inline constexpr uint8_t k1ThreeWay = 1 << 2;
} // namespace valveBit

namespace faultBit {
inline constexpr uint8_t linkTimeout = 1 << 0;
inline constexpr uint8_t coffeeCutoff = 1 << 1;
inline constexpr uint8_t steamCutoff = 1 << 2;
inline constexpr uint8_t coffeeSensor = 1 << 3;
inline constexpr uint8_t steamSensor = 1 << 4;
} // namespace faultBit

inline constexpr uint8_t controlPsmReset = 1 << 7;

// One read of 0x00..0x07 and one write of 0x08..0x0D per cycle. The write doubles as the keepalive that the v2
// firmware watches; the coffee setpoint is always written as 0, so the board applies the controller's heater power.
inline constexpr size_t statusLength = 8;
inline constexpr size_t commandLength = 6;
inline constexpr uint8_t powerMax = 127;
inline constexpr uint16_t tempError = 0xFFFF;

// PID gains in the board's own scale, for a board-side PID: Kp = raw / 10, Ki = raw / 1000, Kd = raw.
inline constexpr float kpScale = 10.0f;
inline constexpr float kiScale = 1000.0f;
inline constexpr float kdScale = 1.0f;

struct Status {
    bool power = false;
    bool s1 = false;
    bool s2 = false;
    bool steamKnob = false;
    float coffeeTemp = std::numeric_limits<float>::quiet_NaN(); // NaN on a sensor fault
    float steamTemp = std::numeric_limits<float>::quiet_NaN();
    uint8_t protocol = protocolV1;
    uint8_t psmCounter = 0;
    uint8_t faults = 0;

    bool coffeeSensorOk() const { return !std::isnan(coffeeTemp); }
    bool steamSensorOk() const { return !std::isnan(steamTemp); }
};

inline float decodeTemperature(uint8_t low, uint8_t high) {
    const uint16_t raw = static_cast<uint16_t>(low | (high << 8));
    return raw == tempError ? std::numeric_limits<float>::quiet_NaN() : static_cast<float>(raw) / 10.0f;
}

inline std::optional<Status> decodeStatus(const uint8_t *buffer, size_t length) {
    if (buffer == nullptr || length < statusLength)
        return std::nullopt;
    Status status;
    const uint8_t switches = buffer[reg::switches];
    status.power = switches & switchBit::power;
    status.s1 = switches & switchBit::s1;
    status.s2 = switches & switchBit::s2;
    status.steamKnob = switches & switchBit::steamKnob;
    status.coffeeTemp = decodeTemperature(buffer[reg::coffeeTemp], buffer[reg::coffeeTemp + 1]);
    status.steamTemp = decodeTemperature(buffer[reg::steamTemp], buffer[reg::steamTemp + 1]);
    status.protocol = buffer[reg::version];
    status.psmCounter = buffer[reg::psmCounter];
    status.faults = status.protocol >= protocolV2 ? buffer[reg::faults] : 0;
    return status;
}

// Detection check: floating or shorted lines read as all zeros or all ones, which no live board reports. A live board
// sets at most one ladder button, no undefined switch bits, a known version and room-to-steam temperatures.
inline bool plausibleStatus(const uint8_t *buffer, size_t length) {
    const auto status = decodeStatus(buffer, length);
    if (!status)
        return false;
    const uint8_t switches = buffer[reg::switches];
    const uint8_t ladder = switches & (switchBit::power | switchBit::s1 | switchBit::s2);
    if ((switches & ~(ladder | switchBit::steamKnob)) != 0 || (ladder & (ladder - 1)) != 0)
        return false;
    if (status->protocol != protocolV1 && status->protocol != protocolV2)
        return false;
    auto temperatureOk = [](float t) { return std::isnan(t) || (t >= 1.0f && t <= 250.0f); };
    if (!temperatureOk(status->coffeeTemp) || !temperatureOk(status->steamTemp))
        return false;
    return status->coffeeSensorOk() || status->steamSensorOk();
}

// 0..100 % as used by the controller's pump and heaters, to the board's 0..127.
inline uint8_t percentToPower(float percent) {
    if (!(percent > 0.0f))
        return 0;
    if (percent >= 100.0f)
        return powerMax;
    return static_cast<uint8_t>(std::lround(percent * powerMax / 100.0f));
}

// Pump cycles since the previous read; the board exposes only the low byte, so read at least every 2.5 s.
inline uint8_t counterDelta(uint8_t previous, uint8_t current) { return static_cast<uint8_t>(current - previous); }

// Which stock valves open for each controller output. The defaults follow the banoz labels (K1 3WV, K2 steam,
// K3 coffee) and the stock brew path pump -> K3 -> boiler -> K1 -> group; check them on the machine.
struct ValveMap {
    uint8_t brew = valveBit::k1ThreeWay | valveBit::k3Coffee;
    uint8_t steamFeed = valveBit::k2Steam;
};

struct Command {
    bool brewValve = false;
    bool steamFeed = false;
    float pumpPercent = 0.0f;
    float coffeePercent = 0.0f;
    float steamPercent = 0.0f;
    uint8_t leds = 0; // controls register bits 0..3
    bool resetPsmCounter = false;
};

inline uint8_t valvesFor(const Command &command, const ValveMap &map) {
    uint8_t valves = 0;
    if (command.brewValve)
        valves |= map.brew;
    if (command.steamFeed)
        valves |= map.steamFeed;
    return valves;
}

// Register pointer followed by 0x08..0x0D.
inline std::array<uint8_t, 1 + commandLength> encodeCommand(const Command &command, const ValveMap &map = {}) {
    return {reg::controls,
            static_cast<uint8_t>((command.leds & 0x0F) | (command.resetPsmCounter ? controlPsmReset : 0)),
            valvesFor(command, map),
            percentToPower(command.pumpPercent),
            percentToPower(command.coffeePercent),
            percentToPower(command.steamPercent),
            0};
}

// Every output off, coffee PID off: what the controller writes on stop, on errors and before the first command.
inline std::array<uint8_t, 1 + commandLength> encodeSafeState() { return encodeCommand(Command{}); }

inline uint16_t scaleGain(float value, float scale) {
    if (!(value > 0.0f))
        return 0;
    const float raw = std::round(value * scale);
    return raw >= 65535.0f ? 65535 : static_cast<uint16_t>(raw);
}

// Register pointer, Kp, Ki, Kd little-endian, then the setpoint as a separate write (setpointC 0 keeps manual mode).
inline std::array<uint8_t, 7> encodeGains(float kp, float ki, float kd) {
    const uint16_t p = scaleGain(kp, kpScale);
    const uint16_t i = scaleGain(ki, kiScale);
    const uint16_t d = scaleGain(kd, kdScale);
    return {reg::pidKp,
            static_cast<uint8_t>(p & 0xFF),
            static_cast<uint8_t>(p >> 8),
            static_cast<uint8_t>(i & 0xFF),
            static_cast<uint8_t>(i >> 8),
            static_cast<uint8_t>(d & 0xFF),
            static_cast<uint8_t>(d >> 8)};
}

// Link health from the controller's side: the board is lost after a run of failed transfers (200 ms at the 20 ms
// poll) or when no status arrived for longer than the timeout. A v2 board drops its outputs after the same silence.
class LinkMonitor {
  public:
    static constexpr uint32_t timeoutMs = 500;
    static constexpr uint8_t maxFailures = 10;

    void onTransfer(bool ok, uint32_t nowMs) {
        if (ok) {
            failures = 0;
            lastOkMs = nowMs;
            seen = true;
        } else if (failures < 255) {
            failures++;
        }
    }

    bool healthy(uint32_t nowMs) const {
        return seen && failures < maxFailures && static_cast<uint32_t>(nowMs - lastOkMs) <= timeoutMs;
    }

  private:
    uint32_t lastOkMs = 0;
    uint8_t failures = 0;
    bool seen = false;
};

} // namespace gm_stockboard
