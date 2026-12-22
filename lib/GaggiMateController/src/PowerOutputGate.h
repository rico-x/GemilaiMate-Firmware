#ifndef POWEROUTPUTGATE_H
#define POWEROUTPUTGATE_H

#include "ControllerErrorState.h"
#include <atomic>
#include <cstdint>
#include <mutex>

// One gate for everything that writes the controller's power outputs from different tasks: display commands (comms
// task), the thermal fault handlers (sensor tasks), the ping watchdog and the changeover relays (loop).
//
// A command refreshes the ping, checks the error state and applies its output writes while holding the gate. A fault
// latches and stops the outputs while holding it; the watchdog re-checks the ping, enters the timeout and stops the
// outputs while holding it. So no command write lands between a fault's or a timeout's decision and its stop: a
// command runs either wholly before (and is stopped) or wholly after (and is refused). An output therefore never
// switches on after the stop, not even for a moment.
//
// Sessions: every message and connection event carries the id of the connection it came in on (Endpoint::connection(),
// which a BLE subscribe on the same connection keeps). The ping time is kept together with the connection it was taken
// on, and a timeout belongs to that connection: the controller ends it and drops its link; the display reconnects. A
// link that came up since and whose window has not started yet (Endpoint already reports its id, its linkUp() is still
// queued) is neither ended nor dropped. Messages and connection events of the ended connection, or of one older than
// the connection whose window runs, neither count as a ping nor clear the timeout; the first message of a later
// connection does. While a firmware update runs the link is kept: then the connection goes on and its next ping clears
// the timeout.
class PowerOutputGate {
  public:
    explicit PowerOutputGate(uint32_t pingTimeoutMs) : timeoutMs(static_cast<int32_t>(pingTimeoutMs)) {}

    const ControllerErrorState &state() const { return error; }

    // Comms task: the link came up, or was reported up again, on `connection`: a full ping window for it, unless it has
    // been ended or is older than the connection whose window runs.
    void linkUp(uint32_t now, uint32_t connection) {
        std::lock_guard<std::recursive_mutex> lock(mutex);
        if (acceptsLocked(connection))
            stampLocked(now, connection);
    }

    // Comms task: a ping, or a control message that is not a power output command, received on `connection`. False
    // for a message of an ended connection or of one older than the connection whose window runs.
    bool ping(uint32_t now, uint32_t connection) {
        std::lock_guard<std::recursive_mutex> lock(mutex);
        return pingLocked(now, connection);
    }

    // Comms task: a power output command received on `connection`. `apply` runs with the gate held, and only if the
    // connection has not been ended and the controller accepts commands (no fault, no timeout). Returns whether it ran.
    template <typename F> bool command(uint32_t now, uint32_t connection, F apply) {
        std::lock_guard<std::recursive_mutex> lock(mutex);
        if (!pingLocked(now, connection) || !error.ok())
            return false;
        apply();
        return true;
    }

    // Whether messages of `connection` are refused: the watchdog drops such a link again while it is still up.
    bool ended(uint32_t connection) {
        std::lock_guard<std::recursive_mutex> lock(mutex);
        return endedLocked(connection);
    }

    // Loop: a cheap check whether the watchdog should run; timeout() decides under the gate. A ping stamped after
    // `now` was read counts as fresh.
    bool pingOverdue(uint32_t now) const { return static_cast<int32_t>(now - lastPingMs.load()) > timeoutMs; }

    struct Timeout {
        bool entered = false;    // the controller went from healthy to TIMEOUT
        bool dropLink = false;   // `connection` was ended now: drop its link
        uint32_t connection = 0; // the connection the ping window belongs to: the one timed out, when overdue
        uint32_t silentMs = 0;   // when overdue: how long ago the last ping was
    };

    // Loop: the ping watchdog. With the gate held: re-checks that no message arrived since pingOverdue(), enters the
    // timeout and stops the outputs (on every overdue pass, as before). The timeout is that of the connection the last
    // ping time belongs to, not of the one current now. `endSession`: its link is going to be dropped, so later messages
    // of that connection and older ones no longer count. A connection is ended once; one that comes up later and stays
    // silent is ended in turn.
    template <typename F> Timeout timeout(uint32_t now, bool endSession, F stop) {
        std::lock_guard<std::recursive_mutex> lock(mutex);
        Timeout result;
        result.connection = pingConnection;
        if (!pingOverdue(now))
            return result;
        result.silentMs = now - lastPingMs.load();
        result.entered = error.enterTimeout();
        if (endSession && !endedLocked(pingConnection)) {
            sessionEnded = true;
            endedConnection = pingConnection;
            result.dropLink = true;
        }
        stop();
        return result;
    }

    // Fault handler: latch, then stop, with the gate held. True and stopped only for the first latch; after it the
    // outputs are off and every command is refused.
    template <typename F> bool fault(F stop) {
        std::lock_guard<std::recursive_mutex> lock(mutex);
        if (!error.latchRunaway())
            return false;
        stop();
        return true;
    }

    // Any other write to the outputs: the changeover's stop and setpoint restore, the steam setpoint, an update start.
    template <typename F> void exclusive(F f) {
        std::lock_guard<std::recursive_mutex> lock(mutex);
        f();
    }

  private:
    // The ended connection or an older one; connection ids only grow (they wrap after 2^31 link changes).
    bool endedLocked(uint32_t connection) const {
        return sessionEnded && static_cast<int32_t>(connection - endedConnection) <= 0;
    }

    // Not ended (its link is being dropped) and not older than the connection whose window runs.
    bool acceptsLocked(uint32_t connection) const {
        return !endedLocked(connection) && static_cast<int32_t>(connection - pingConnection) >= 0;
    }

    // The ping time and its connection change together, under the gate.
    void stampLocked(uint32_t now, uint32_t connection) {
        pingConnection = connection;
        lastPingMs = now;
    }

    bool pingLocked(uint32_t now, uint32_t connection) {
        if (!acceptsLocked(connection))
            return false;
        stampLocked(now, connection);
        error.clearTimeout();
        return true;
    }

    const int32_t timeoutMs;
    std::recursive_mutex mutex; // recursive: a fault handler may run inside a command on the same task
    ControllerErrorState error;
    std::atomic<uint32_t> lastPingMs{0}; // atomic for pingOverdue() outside the gate; written with pingConnection
    uint32_t pingConnection = 0;          // the connection lastPingMs was taken on; only grows
    // Set by the first ended connection, then kept: endedConnection is the newest ended one, and every connection up
    // to it stays refused, also a late message of one after a later connection was accepted.
    bool sessionEnded = false;
    uint32_t endedConnection = 0;
};

#endif // POWEROUTPUTGATE_H
