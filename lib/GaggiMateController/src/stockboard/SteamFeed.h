#pragma once

// Water feed of the Gemilai 3007 steam thermoblock. The thermoblock makes steam only while the pump pushes water
// through the steam valve (K2), so the controller feeds it while the steam knob is open and the block is hot enough.
// Brewing owns the shared pump: no feed while the brew valve is open or the pump runs for a brew.
// STL only, covered by the host tests.

#include <cmath>

namespace gm_stockboard {

struct SteamFeedConfig {
    float pumpPercent = 30.0f; // to be set on the bench: too much water gives wet steam
    float startBelow = 5.0f;   // start feeding once the block is within this of its setpoint (degrees C)
    float stopBelow = 15.0f;   // stop when it falls this far below, and wait for it to recover
};

class SteamFeed {
  public:
    bool update(bool knobOpen, float setpoint, float temperature, bool brewBusy, const SteamFeedConfig &config) {
        const bool allowed = knobOpen && setpoint > 0.0f && !brewBusy && !std::isnan(temperature);
        if (!allowed) {
            feeding = false;
        } else if (!feeding && temperature >= setpoint - config.startBelow) {
            feeding = true;
        } else if (feeding && temperature < setpoint - config.stopBelow) {
            feeding = false;
        }
        return feeding;
    }

    bool active() const { return feeding; }

  private:
    bool feeding = false;
};

} // namespace gm_stockboard
