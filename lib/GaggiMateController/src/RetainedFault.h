#ifndef RETAINEDFAULT_H
#define RETAINEDFAULT_H

#include <cstdint>

// Thermal fault latch across a reset, kept in RTC memory. On two boards a display restart leaves the controller and its
// latched fault alone. Compact Standalone restarts both halves at once (WebUI, network watchdog, update, panic), so the
// fault has to outlive the reset. Only a power-on clears it: RTC memory then holds noise or a stale record.
struct RetainedFault {
    static constexpr uint32_t MAGIC = 0x474D5446; // "GMTF"

    uint32_t magic;
    uint32_t check;

    bool latched() const { return magic == MAGIC && check == ~MAGIC; }

    void latch() {
        magic = MAGIC;
        check = ~MAGIC;
    }

    void clear() {
        magic = 0;
        check = 0;
    }

    // At boot, before any output is configured. Returns whether the outputs must stay off.
    bool restore(bool powerOn) {
        if (powerOn)
            clear();
        return latched();
    }
};

#endif // RETAINEDFAULT_H
