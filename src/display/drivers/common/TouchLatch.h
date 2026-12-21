#pragma once
// Bridges a touch controller read on its own schedule (interrupt-driven task) and LVGL, which polls the pointer only
// every few tens of milliseconds and not at all while it renders. A tap shorter than that gap used to vanish: the
// controller already reported zero fingers when LVGL looked. Here every contact the reader saw reaches LVGL as at
// least one press followed by a release.

#include "TouchSample.h"
#include <cstdint>

namespace gm_display {

// What the reader saw last. Written by the reader, copied whole by the consumer.
struct TouchState {
    uint32_t contacts = 0;  // contacts started so far
    uint32_t contactMs = 0; // when the latest contact started (millis), 0 if unknown
    int16_t x = 0, y = 0;   // last point of the latest contact, kept after it lifts
    bool down = false;
    bool ok = false; // the last read succeeded; false cancels the gesture as an I2C error always did
};

class TouchLatch {
  public:
    // Next sample for LVGL. contactMs is set only when a new contact is reported.
    TouchSample take(const TouchState &s, int16_t &x, int16_t &y, uint32_t &contactMs) {
        if (!s.ok) {
            // The gesture is cancelled. Whatever the finger does next starts over with a confirmed state.
            reported = false;
            seen = s.contacts;
            return TouchSample::Cancel;
        }
        if (s.contacts != seen) {
            if (reported) {
                // The reported contact ended and another began between two polls: close it first.
                reported = false;
                return TouchSample::Released;
            }
            missed += s.contacts - seen - 1; // began and ended behind another one between two polls
            seen = s.contacts;
            if (!s.down)
                ++shortTaps; // over before LVGL looked: one press at its last point, the release follows
            reported = true;
            x = s.x;
            y = s.y;
            contactMs = s.contactMs;
            return TouchSample::Pressed;
        }
        if (s.down) {
            reported = true;
            x = s.x;
            y = s.y;
            return TouchSample::Pressed;
        }
        reported = false;
        return TouchSample::Released;
    }

    uint32_t shortTaps = 0; // contacts that would have been lost without the latch
    uint32_t missed = 0;    // contacts still lost: more than one tap between two polls

  private:
    uint32_t seen = 0;
    bool reported = false;
};

} // namespace gm_display
