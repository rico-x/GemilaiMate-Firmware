#pragma once

#include <atomic>
#include <cstdint>

// What the hardware half of Compact Standalone tells the WebUI past the local link: that link is down in both cases.
class LocalStatus {
  public:
    enum class Stop : uint8_t { None, Board, Stalled };

    // Setup task, before the headless half starts: no known divider ID, so no output was configured.
    void rejectBoard(int id, uint32_t millivolts) {
        board = id;
        dividerMv = millivolts;
        reason = Stop::Board;
    }

    // Hardware loop: the ping watchdog switched the outputs off. The first one ends the only session of this boot.
    void outputsTimedOut(uint32_t silentMs) {
        if (reason.load() != Stop::None)
            return;
        silent = silentMs;
        reason = Stop::Stalled;
    }

    Stop stop() const { return reason.load(); }
    bool boardRejected() const { return stop() == Stop::Board; }
    int boardId() const { return board.load(); }
    uint32_t boardMillivolts() const { return dividerMv.load(); }
    uint32_t silentMs() const { return silent.load(); }

  private:
    std::atomic<int> board{0};
    std::atomic<uint32_t> dividerMv{0};
    std::atomic<uint32_t> silent{0};
    std::atomic<Stop> reason{Stop::None}; // written last: the values above are complete once it is set
};

#ifdef GM_COMPACT_STANDALONE
namespace local_session {
extern LocalStatus status;
}
#endif
