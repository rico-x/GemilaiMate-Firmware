#ifndef STOCKCHANGEOVER_H
#define STOCKCHANGEOVER_H

#include <cstdint>

// Changeover relays of the NTC tap build (GemilaiMate hardware: docs/gemilai-3007-ntc-tap.md). The coil is driven from
// one controller pin through a MOSFET. De-energised, the relays give the pump, the brew valve and the coffee boiler
// heater (its SSR is bypassed) to the stock board; energised, the controller drives them. A pull-down on the gate drops
// the coil whenever the pin floats: through reset and boot, and while the controller is off.
//
// Manual takeover. The stock firmware cannot report that its pump and valve have stopped, so the relays never take the
// loads on their own: not after power-on, not after a display link loss, not after steam. They take them only when the
// user switches the setting on the display (RelayControl index 4), with the machine stopped. After a cold start a
// setting that is still on does not count: the user confirms by switching it off and on again, and only an off
// actually received since this boot counts as that confirmation.
// One automatic move, back to the stock board: an open steam knob. Steam needs the stock board's pump to feed the
// steam block, which it cannot do while the controller holds the pump. A fresh open reading commits the release, even
// if the knob closes again before it completes: the stock board may already run its steam cycle. The release stops
// the controller's outputs as any move does; taking over again needs the setting switched off and on.
// Taking over also needs a healthy link, the stock fill after power-on over, the panel left alone and the steam knob
// confirmed closed. Every move first blocks the controller's pump, brew valve and heater (the controller forces them
// off and holds new commands back), waits until all three read off for a while, and for a takeover also waits for an
// SW tap check that completed after the outputs went off and stayed off. Then it switches the coil and lets commands
// through only after the contacts have settled. A latched fault keeps the current owner: an engaged changeover holds
// the controller's outputs, all off, in the circuit.
//
// The coil state is a command: nothing reads the contacts back. With JP1 off or a failed relay the stock board keeps
// the loads although the coil is driven.
namespace gm_stockboard {

class StockChangeover {
  public:
    // The display setting as last received, one value so that a reader never pairs an old setting with a new flag.
    enum class Request : uint8_t {
        Unknown = 0, // nothing received since this boot
        Off = 1,
        On = 2,
    };

    struct Inputs {
        Request request = Request::Unknown; // kept across a link loss
        bool linkHealthy = false;         // display connected, no ping timeout and no fault
        bool latchedFault = false;        // thermal runaway or sensor fault: the controller keeps all outputs off
        bool knobClosedConfirmed = false; // steam knob closed, the reading fresh and the last SW tap check passed
        bool knobOpen = false;            // steam knob open, debounced, the reading fresh: hand the loads back
        uint32_t knobConfirmedMs = 0;     // tick of that last passed SW tap check
        bool panelQuiet = false;          // no panel button or knob action for STOCK_QUIET_MS: no stock cycle running
        bool outputsIdle = false;         // controller pump off, brew valve closed and heater off, as read back
    };

    struct Output {
        bool coil = false;         // drive the relay coil
        bool blockOutputs = false; // force the controller's pump, brew valve and heater off and hold their commands
    };

    // Why the relays are not where the setting wants them. Values go to the display (SensorData.stock_changeover).
    enum class Wait : uint8_t {
        None = 0,
        FaultHolds = 1, // a latched fault keeps the current owner until a power cycle
        Confirm = 2,    // after a cold start: switch the setting off and on again
        LinkDown = 3,
        StockFill = 4, // BOOT_HOLD_MS after power-on
        SteamKnob = 5, // open, its reading stale, or the SW tap check failed or is older than its period
        PanelUsed = 6, // within STOCK_QUIET_MS of a panel button or knob action
        Stopping = 7,  // the controller's pump, valve or heater still on
        Settling = 8,  // outputs off for STOP_CONFIRM_MS, MIN_DWELL_MS since the last move
        KnobCheck = 9, // takeover only: an SW tap check that completed after the outputs went off and stayed off
        SteamReturn = 10, // the steam knob gave the loads back to the stock board: switch the setting off and on
    };

    static constexpr uint32_t BOOT_HOLD_MS = 30000;   // the stock board fills the steam block after power-on
    static constexpr uint32_t STOCK_QUIET_MS = 60000; // longer than a stock brew cycle started from the panel
    static constexpr uint32_t STOP_CONFIRM_MS = 500;  // pump, valve and heater read off this long before the coil moves
    static constexpr uint32_t SETTLE_MS = 200;        // G2RL operate 15 ms, release 5 ms, plus bounce
    static constexpr uint32_t MIN_DWELL_MS = 2000;    // between two transitions

    // After a software reset that left the relays engaged, take the loads back at once instead of leaving them to the
    // stock board: the gate pull-down has already dropped them for the length of the boot. Call before the first
    // update(). The relays then stay engaged until the display sends off.
    void restoreEngaged() {
        restored = true;
        engagedState = true;
        confirmed = true;
    }

    // `now` is a millisecond tick that may wrap.
    Output update(uint32_t now, const Inputs &in) {
        if (!started) {
            started = true;
            startMs = now;
            changedMs = now - MIN_DWELL_MS;
            if (restored) {
                bootHold = false;
                changedMs = now; // the outputs stay blocked while the contacts settle
            }
        }
        bootHold = bootHold && now - startMs < BOOT_HOLD_MS;
        const bool on = in.request == Request::On;
        const bool off = in.request == Request::Off;
        if (off) {
            confirmed = true; // an explicit off from the display since this boot
            steamReturned = false;
        }

        Wait reason = Wait::None;
        bool want = engagedState;
        // An open knob releases: the stock board must be able to feed its steam block. A latched fault still holds.
        if (engagedState && !in.latchedFault && in.knobOpen)
            steamPending = true;
        if (in.latchedFault) {
            if (engagedState ? off : on)
                reason = Wait::FaultHolds;
        } else if (engagedState) {
            want = !off && !steamPending; // nothing received yet: relays restored after a reset stay engaged
        } else if (on) {
            if (steamReturned)
                reason = Wait::SteamReturn;
            else if (!confirmed)
                reason = Wait::Confirm;
            else if (!in.linkHealthy)
                reason = Wait::LinkDown;
            else if (bootHold)
                reason = Wait::StockFill;
            else if (!in.knobClosedConfirmed)
                reason = Wait::SteamKnob;
            else if (!in.panelQuiet)
                reason = Wait::PanelUsed;
            else
                want = true;
        }

        Output out;
        if (want == engagedState) {
            idleSinceValid = false;
            lastWait = reason;
            out.coil = engagedState;
            out.blockOutputs = now - changedMs < SETTLE_MS;
            return out;
        }

        // A move is pending: the controller's outputs stop first.
        out.blockOutputs = true;
        if (!in.outputsIdle) {
            idleSinceValid = false;
        } else if (!idleSinceValid) {
            idleSinceValid = true;
            idleSinceMs = now;
        }
        const bool stopped = idleSinceValid && now - idleSinceMs >= STOP_CONFIRM_MS && now - changedMs >= MIN_DWELL_MS;
        // A check from before the outputs went off for good does not count; any output back on restarts the idle time.
        const bool knobChecked = !want || (idleSinceValid && static_cast<int32_t>(in.knobConfirmedMs - idleSinceMs) > 0);
        if (stopped && knobChecked) {
            engagedState = want;
            changedMs = now;
            idleSinceValid = false;
            lastWait = Wait::None;
            if (steamPending && !want && !off) {
                steamReturned = true; // the setting is still on: it must not take the loads back by itself
                confirmed = false;
                lastWait = Wait::SteamReturn;
            }
            steamPending = false;
        } else {
            lastWait = !in.outputsIdle ? Wait::Stopping : !stopped ? Wait::Settling : Wait::KnobCheck;
        }
        out.coil = engagedState;
        return out;
    }

    // The controller could not apply the coil state of the last update(): a fault was latched by another task in the
    // meantime, and the coil stays as it was. Take that state back; the latched fault holds it from the next update().
    void keepCoil(bool coil) {
        engagedState = coil;
        idleSinceValid = false;
        lastWait = Wait::FaultHolds;
    }

    bool engaged() const { return engagedState; }
    Wait wait() const { return lastWait; }

    static const char *waitText(Wait wait) {
        switch (wait) {
        case Wait::None:
            return "none";
        case Wait::FaultHolds:
            return "fault latched, the relays keep their owner";
        case Wait::Confirm:
            return "setting still on from before the power-on: switch it off and on to confirm";
        case Wait::LinkDown:
            return "display link down";
        case Wait::StockFill:
            return "stock fill after power-on";
        case Wait::SteamKnob:
            return "steam knob open or not confirmed";
        case Wait::PanelUsed:
            return "panel used recently, a stock cycle may run";
        case Wait::Stopping:
            return "stopping the controller pump, valve and heater";
        case Wait::Settling:
            return "waiting for the stop to settle";
        case Wait::KnobCheck:
            return "checking the SW tap after the stop";
        case Wait::SteamReturn:
            return "steam knob opened, loads back at the stock board: switch the setting off and on to take over";
        }
        return "unknown";
    }

  private:
    bool started = false;
    bool restored = false;
    bool confirmed = false;
    bool steamPending = false;  // the steam knob opened while engaged: release until the coil is off
    bool steamReturned = false; // released by the steam knob while the setting stayed on
    bool bootHold = true;
    bool engagedState = false;
    bool idleSinceValid = false;
    Wait lastWait = Wait::None;
    uint32_t startMs = 0;
    uint32_t changedMs = 0;
    uint32_t idleSinceMs = 0;
};

} // namespace gm_stockboard

#endif // STOCKCHANGEOVER_H
