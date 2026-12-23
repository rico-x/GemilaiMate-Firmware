#pragma once
#include <cstdint>

// First start of an image installed over the network. The bootloader returns to the previous image on the next reset
// unless this one is confirmed: after CONFIRM_MS without a break of the network and the local link (Compact Standalone) or
// of the display link (controller).
class UpdateTrial {
  public:
    static constexpr uint32_t CONFIRM_MS = 30000;

    bool confirmed(uint32_t now, bool healthy) {
        if (!healthy) {
            running = false;
            return false;
        }
        if (!running) {
            running = true;
            since = now;
        }
        return now - since >= CONFIRM_MS;
    }

  private:
    bool running = false;
    uint32_t since = 0;
};
