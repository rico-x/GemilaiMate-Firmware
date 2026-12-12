#ifndef CONTROLLERERRORSTATE_H
#define CONTROLLERERRORSTATE_H

#include <atomic>

// Error state of the controller, shared by the loop, the comms callbacks and the sensor fault handlers, each in its own
// task. Codes match ERROR_CODE_* in GaggiMateComm.h (checked in GaggiMateController.cpp).
//
// A thermal runaway is latched until a power cycle and outranks everything else: a ping timeout never replaces it and
// the next ping never clears it, in whatever order the tasks run. Every transition is a single atomic step, so no task
// writes a value decided from a state another task has already changed.
class ControllerErrorState {
  public:
    static constexpr int NONE = 0;
    static constexpr int RUNAWAY = 4;
    static constexpr int TIMEOUT = 5;

    int get() const { return runaway.load() ? RUNAWAY : code.load(); }
    bool ok() const { return get() == NONE; }
    // Power output commands are refused from here until a power cycle.
    bool latched() const { return runaway.load(); }

    // The fault handler: latch before stopping the outputs, so that a command checked after this call is refused and a
    // command that passed its check before it is undone by the stop that follows. True only for the first latch.
    bool latchRunaway() {
        const bool was = runaway.exchange(true);
        code.store(RUNAWAY);
        return !was;
    }

    // The ping watchdog: healthy -> timed out, nothing else. True on that transition (drop the link once).
    bool enterTimeout() {
        int expected = NONE;
        return !runaway.load() && code.compare_exchange_strong(expected, TIMEOUT);
    }

    // A ping: timed out -> healthy, nothing else.
    bool clearTimeout() {
        int expected = TIMEOUT;
        return !runaway.load() && code.compare_exchange_strong(expected, NONE);
    }

  private:
    std::atomic<bool> runaway{false};
    std::atomic<int> code{NONE};
};

#endif // CONTROLLERERRORSTATE_H
