#pragma once

#include <cstddef>
#include <cstdint>

namespace gm_ota {
// Hands a network stream to ArduinoJson in chunks. Read directly, the parser takes every byte through a TLS call and
// spins while it waits for more: on a slow connection the loop task then keeps core 0 from IDLE0 for longer than the
// 5 s task watchdog allows, and the display restarts in the middle of an update check. This reader gives the core
// away for a tick (pause) before every chunk and while there is no data.
template <typename Source, typename Pause> class ChunkReader {
  public:
    // One pause is one tick (1 ms), so this is how long a silent connection is waited for.
    static constexpr uint32_t MAX_IDLE_PAUSES = 5000;

    ChunkReader(Source &source, Pause pause) : source(source), pause(pause) {}

    int read() { return position < filled || fill() ? buffer[position++] : -1; }

    size_t readBytes(char *out, size_t length) {
        size_t count = 0;
        for (int c; count < length && (c = read()) >= 0; ++count)
            out[count] = static_cast<char>(c);
        return count;
    }

  private:
    bool fill() {
        position = filled = 0;
        for (uint32_t idle = 0; idle < MAX_IDLE_PAUSES; ++idle) {
            pause();
            const int available = source.available();
            if (available > 0) {
                const size_t wanted = static_cast<size_t>(available) < sizeof(buffer) ? available : sizeof(buffer);
                const int received = source.read(buffer, wanted);
                if (received > 0) {
                    filled = static_cast<size_t>(received);
                    return true;
                }
            }
            if (!source.connected())
                return false;
        }
        return false;
    }

    Source &source;
    Pause pause;
    uint8_t buffer[512];
    size_t position = 0;
    size_t filled = 0;
};
} // namespace gm_ota
