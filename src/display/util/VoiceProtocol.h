#ifndef VOICEPROTOCOL_H
#define VOICEPROTOCOL_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

// Packets and signal path of the voice satellite, free of hardware for the native tests. docs/voice-satellite-protocol.md
namespace gm_voice {
constexpr size_t BLOCK_SAMPLES = 320; // 20 ms at 16 kHz
constexpr size_t AUDIO_HEADER_BYTES = 16;
constexpr size_t AUDIO_PACKET_BYTES = AUDIO_HEADER_BYTES + BLOCK_SAMPLES * sizeof(int16_t);
constexpr size_t STATE_PACKET_BYTES = 28;
constexpr float BASE_GAIN = 16.0f; // what the setting 1.0 stands for

enum class State : uint8_t { Off = 0, Streaming = 1, PausedBrew = 2, PausedGrind = 3, PausedUpdate = 4, Fault = 5 };

// The machine comes first: its own pauses win over a fault that is only waiting for its next attempt.
constexpr State pickState(bool updating, bool brewPause, bool grindPause, bool fault) {
    return updating     ? State::PausedUpdate
           : brewPause  ? State::PausedBrew
           : grindPause ? State::PausedGrind
           : fault      ? State::Fault
                        : State::Streaming;
}

inline void put32(uint8_t *out, uint32_t value) {
    for (int i = 0; i < 4; ++i)
        out[i] = static_cast<uint8_t>(value >> (8 * i));
}

inline void writeHeader(uint8_t *out, const char (&magic)[5], uint32_t device, uint32_t stream, uint32_t sequence) {
    memcpy(out, magic, 4);
    put32(out + 4, device);
    put32(out + 8, stream);
    put32(out + 12, sequence);
}

inline void writeAudio(uint8_t *packet, uint32_t device, uint32_t stream, uint32_t sequence, const int16_t *samples) {
    writeHeader(packet, "GEA1", device, stream, sequence);
    for (size_t i = 0; i < BLOCK_SAMPLES; ++i) {
        const auto value = static_cast<uint16_t>(samples[i]);
        packet[AUDIO_HEADER_BYTES + 2 * i] = static_cast<uint8_t>(value);
        packet[AUDIO_HEADER_BYTES + 2 * i + 1] = static_cast<uint8_t>(value >> 8);
    }
}

inline void writeState(uint8_t *packet, uint32_t device, uint32_t stream, uint32_t sequence, State state, uint32_t dropped,
                       uint32_t uptimeMs) {
    memset(packet, 0, STATE_PACKET_BYTES);
    writeHeader(packet, "GES1", device, stream, sequence);
    packet[16] = static_cast<uint8_t>(state);
    put32(packet + 20, dropped);
    put32(packet + 24, uptimeMs);
}

struct Level {
    uint16_t peak = 0;
    uint16_t rms = 0;
    bool flat = false; // every raw sample the same: no microphone on the line
};

// Removes the constant offset of the microphone (4 % of full scale) and applies the gain, clamped at full scale.
class InputFilter {
  public:
    void reset() { primed = false; }

    Level process(int16_t *samples, size_t count, float gain) {
        Level level;
        level.flat = true;
        if (!primed) {
            previous = samples[0];
            output = 0;
            primed = true;
        }
        const int16_t first = samples[0];
        float sum = 0;
        for (size_t i = 0; i < count; ++i) {
            level.flat = level.flat && samples[i] == first;
            const float input = samples[i];
            output = input - previous + POLE * output;
            previous = input;
            const float value = std::max(-32768.0f, std::min(32767.0f, output * gain));
            samples[i] = static_cast<int16_t>(lrintf(value));
            level.peak = std::max(level.peak, static_cast<uint16_t>(std::min(32767.0f, fabsf(value))));
            sum += value * value;
        }
        level.rms = static_cast<uint16_t>(sqrtf(sum / count));
        return level;
    }

  private:
    static constexpr float POLE = 0.995f; // 13 Hz at 16 kHz
    float previous = 0;
    float output = 0;
    bool primed = false;
};

// Packets waiting for Wi-Fi. Old speech is worthless: at most 100 ms, the oldest goes first.
class SendQueue {
  public:
    static constexpr size_t CAPACITY = 5;

    // Slot for the next packet. Returns true in dropped when the oldest one had to make room.
    uint8_t *push(bool &dropped) {
        dropped = used == CAPACITY;
        if (dropped)
            pop();
        return slots[(head + used++) % CAPACITY];
    }
    const uint8_t *front() const { return used ? slots[head] : nullptr; }
    void pop() {
        head = (head + 1) % CAPACITY;
        --used;
    }
    size_t clear() {
        const size_t had = used;
        used = 0;
        return had;
    }

  private:
    uint8_t slots[CAPACITY][AUDIO_PACKET_BYTES];
    size_t head = 0;
    size_t used = 0;
};

// Seconds until the next attempt after `failures` in a row: 5, 10, 20, 40, then 60.
constexpr uint32_t retryDelayS(uint32_t failures) { return failures >= 5 ? 60 : failures == 0 ? 0 : 5u << (failures - 1); }
} // namespace gm_voice

#endif // VOICEPROTOCOL_H
