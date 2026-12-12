#ifndef CHANGEOVERRECORD_H
#define CHANGEOVERRECORD_H

#include <cstdint>

// Record of the NTC tap changeover relays across a software reset, panic or watchdog reset (not a power cycle): the
// gate pull-down drops the relays during the boot, and the controller takes the loads back at once if it held them, or
// keeps a latched fault. The controller keeps one record in RTC memory and calls these under one lock shared by the
// loop and the fault handler; the logic itself has no hardware in it.
namespace gm_stockboard {

struct ChangeoverRecord {
    static constexpr uint32_t MAGIC = 0x47534330; // "GSC0"
    static constexpr uint32_t ENGAGED = 1u << 0;  // the coil as last driven
    static constexpr uint32_t FAULT = 1u << 1;    // a latched fault, kept until a power cycle

    uint32_t magic;
    uint32_t state;
    uint32_t check;

    bool valid() const { return magic == MAGIC && check == (MAGIC ^ ~state); }
    bool fault() const { return valid() && (state & FAULT) != 0; }
    bool engaged() const { return valid() && (state & ENGAGED) != 0; }

    void write(uint32_t value) {
        if (magic != MAGIC || state != value) {
            magic = MAGIC;
            state = value;
            check = MAGIC ^ ~value;
        }
    }

    // The fault handler, before anything else: the fault is latched together with the coil state last driven.
    void recordFault() { write((engaged() ? ENGAGED : 0u) | FAULT); }

    // The loop, driving the coil: returns the state to drive and records it. A fault recorded by another task since the
    // loop last read its error state wins: the coil stays as it was recorded with the fault, so a move decided before
    // the fault does not complete after it.
    bool applyCoil(bool coil, bool faultSeen) {
        const bool latched = faultSeen || fault();
        if (latched && valid())
            coil = engaged();
        write((coil ? ENGAGED : 0u) | (latched ? FAULT : 0u));
        return coil;
    }
};

} // namespace gm_stockboard

#endif // CHANGEOVERRECORD_H
