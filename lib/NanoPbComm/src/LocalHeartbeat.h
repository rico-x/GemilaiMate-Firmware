#pragma once

#include <atomic>
#include <cstdint>

// One session per boot. CPU0 publishes a timestamp only after completing a control pass.
// CompactLink consumes each timestamp at most once. Neither retries nor unrelated commands
// are evidence of progress by the process logic.
class LocalHeartbeat {
  public:
    void begin(uint32_t now) {
        completed = now; // initial grace period, not a completed pass
        consumed = now;
        sent = now;
    }

    void progress(uint32_t now) { completed = now; }
    uint32_t controlTime() const { return completed.load(); }

    // Only the CPU1 pump calls this. Keep a little slack for the 1 s standby loop.
    bool takePing(uint32_t now) {
        const uint32_t tick = controlTime();
        if (tick == consumed || now - sent < 900 || now - tick > 1000)
            return false;
        consumed = tick;
        sent = now;
        return true;
    }

    // The controller dispatch task records actual delivery, including queue and scheduling delays.
    void received(uint32_t now) {
        if (havePing) {
            const uint32_t gap = now - lastRx;
            if (gap > longest.load())
                longest = gap;
        }
        lastRx = now;
        havePing = true;
    }
    uint32_t maxGap() const { return longest.load(); }

  private:
    std::atomic<uint32_t> completed{0};
    std::atomic<uint32_t> longest{0};
    uint32_t sent = 0, consumed = 0; // pump only
    uint32_t lastRx = 0;             // receiver only
    bool havePing = false;
};

#ifdef GM_COMPACT_STANDALONE
namespace local_session {
extern LocalHeartbeat heartbeat;
}
#endif
