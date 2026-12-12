// PowerOutputGate and ControllerErrorState: display commands, a thermal fault handler and the ping watchdog run in
// different tasks. Every output write is recorded in order; once a fault or a timeout has stopped an output, it must
// not switch on again, not even for a moment.
#include <cstdint>

// SimpleRelay.cpp needs these from Arduino.h; the relays below write through their output callback instead.
#define OUTPUT 1
static void pinMode(int, int) {}
static void digitalWrite(int, int) {}
#define ESP_LOGV(...) ((void)0)
#include <peripherals/SimpleRelay.cpp>

#include "../../lib/NanoPbComm/src/LinkConnection.h"
#include <ControllerErrorState.h>
#include <PowerOutputGate.h>
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <unity.h>
#include <vector>

void setUp() {}
void tearDown() {}

namespace {
constexpr uint32_t TIMEOUT_MS = 20000;
constexpr uint32_t C = 1; // the connection the display is on

// Writes to the outputs, in the order they happen, from whichever thread.
struct Journal {
    std::mutex mutex;
    std::vector<std::string> events;
    void add(const std::string &event) {
        std::lock_guard<std::mutex> lock(mutex);
        events.push_back(event);
    }
    std::string joined() {
        std::lock_guard<std::mutex> lock(mutex);
        std::string out;
        for (const auto &e : events)
            out += (out.empty() ? "" : " ") + e;
        return out;
    }
};

// Signals that one thread is inside a gated section, so the other can try to run meanwhile.
struct Flag {
    std::atomic<bool> set{false};
    void raise() { set = true; }
    void wait() {
        while (!set.load())
            std::this_thread::yield();
    }
};

void pause() { std::this_thread::sleep_for(std::chrono::milliseconds(30)); }
} // namespace

// Review case 2: a valve command has passed its check when the fault handler runs. The handler must wait for the
// command, then switch the valve off; the valve never goes on after the fault.
static void test_valve_command_and_fault_never_switch_on_after_the_fault() {
    Journal journal;
    SimpleRelay valve([&](bool on) { journal.add(on ? "valve:on" : "valve:off"); });
    valve.setup();
    PowerOutputGate gate(TIMEOUT_MS);
    gate.linkUp(0, C);
    Flag inside;
    std::thread command([&] {
        gate.command(100, C, [&] {
            inside.raise();
            pause(); // the fault handler tries now
            valve.set(true);
        });
    });
    std::thread fault([&] {
        inside.wait();
        gate.fault([&] {
            journal.add("fault");
            valve.set(false);
        });
    });
    command.join();
    fault.join();
    TEST_ASSERT_EQUAL_STRING("valve:off valve:on fault valve:off", journal.joined().c_str());

    // The fault first: the command is refused and the valve stays off.
    Journal later;
    SimpleRelay valve2([&](bool on) { later.add(on ? "valve:on" : "valve:off"); });
    valve2.setup();
    PowerOutputGate gate2(TIMEOUT_MS);
    gate2.linkUp(0, C);
    Flag stopping;
    std::thread fault2([&] {
        gate2.fault([&] {
            stopping.raise();
            pause(); // the command arrives now
            later.add("fault");
            valve2.set(false);
        });
    });
    bool ran = true;
    std::thread command2([&] {
        stopping.wait();
        ran = gate2.command(100, C, [&] { valve2.set(true); });
    });
    fault2.join();
    command2.join();
    TEST_ASSERT_FALSE(ran);
    TEST_ASSERT_EQUAL_STRING("valve:off fault valve:off", later.joined().c_str());
    TEST_ASSERT_FALSE(gate2.command(200, C, [&] { valve2.set(true); })); // and every later one
    TEST_ASSERT_EQUAL_STRING("valve:off fault valve:off", later.joined().c_str());
}

// Review case 1: the watchdog has decided on a timeout and is stopping the outputs when a pump command arrives. The
// command must not run after the stop, and it must not refresh the ping of the session that timed out.
static void test_pump_command_during_the_timeout_is_refused() {
    Journal journal;
    float pump = 0.0f;
    PowerOutputGate gate(TIMEOUT_MS);
    gate.linkUp(0, C);
    const uint32_t now = TIMEOUT_MS + 1;
    TEST_ASSERT_TRUE(gate.pingOverdue(now));
    Flag stopping;
    bool entered = false;
    std::thread watchdog([&] {
        entered = gate.timeout(now, true, [&] {
            stopping.raise();
            pause(); // the pump command arrives now
            pump = 0.0f;
            journal.add("pump:0");
        }).entered;
    });
    bool ran = true;
    std::thread command([&] {
        stopping.wait();
        ran = gate.command(now + 1, C, [&] {
            pump = 0.5f;
            journal.add("pump:50");
        });
    });
    watchdog.join();
    command.join();
    TEST_ASSERT_TRUE(entered);
    TEST_ASSERT_FALSE(ran);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, pump);
    TEST_ASSERT_EQUAL_STRING("pump:0", journal.joined().c_str());
    TEST_ASSERT_EQUAL_INT(ControllerErrorState::TIMEOUT, gate.state().get());
    // The session that timed out: neither a ping nor a command counts, the watchdog stays due.
    TEST_ASSERT_FALSE(gate.ping(now + 2, C));
    TEST_ASSERT_FALSE(gate.command(now + 3, C, [&] { pump = 0.5f; }));
    TEST_ASSERT_TRUE(gate.pingOverdue(now + 4));
    const auto again = gate.timeout(now + 4, true, [] {}); // stops again, drops the link only once
    TEST_ASSERT_FALSE(again.entered);
    TEST_ASSERT_FALSE(again.dropLink);
    // A new link (down, then up): its first command clears the timeout and runs.
    gate.linkUp(now + 5000, C + 2);
    TEST_ASSERT_TRUE(gate.command(now + 5001, C + 2, [&] { pump = 0.5f; }));
    TEST_ASSERT_TRUE(gate.state().ok());
    TEST_ASSERT_EQUAL_FLOAT(0.5f, pump);
}

// A command that got the gate first proves the link alive: the watchdog re-checks under the gate and stands down.
static void test_watchdog_stands_down_after_a_command_that_got_in_first() {
    float pump = 0.0f;
    PowerOutputGate gate(TIMEOUT_MS);
    gate.linkUp(0, C);
    const uint32_t now = TIMEOUT_MS + 1;
    TEST_ASSERT_TRUE(gate.pingOverdue(now)); // the loop's check, before the command
    Flag inside;
    std::thread command([&] {
        gate.command(now, C, [&] {
            inside.raise();
            pause();
            pump = 0.5f;
        });
    });
    bool stopped = false;
    bool entered = true;
    std::thread watchdog([&] {
        inside.wait();
        entered = gate.timeout(now, true, [&] { stopped = true; }).entered;
    });
    command.join();
    watchdog.join();
    TEST_ASSERT_FALSE(entered);
    TEST_ASSERT_FALSE(stopped);
    TEST_ASSERT_EQUAL_FLOAT(0.5f, pump);
    TEST_ASSERT_TRUE(gate.state().ok());
}

// Review 7, case 2: after the timeout the BLE stack reports the same connection up again (a subscribe) before the
// drop completes. That is no new session: the ping window is not refreshed, and a pump command arriving on that
// connection stays refused. Only a connection after a real down and up runs commands again.
static void test_subscribe_on_the_timed_out_connection_is_no_new_session() {
    LinkConnection link;
    PowerOutputGate gate(TIMEOUT_MS);
    float pump = 0.0f;
    const uint32_t first = link.update(true);           // connect
    TEST_ASSERT_EQUAL_UINT32(first, link.update(true)); // subscribe: the same connection
    gate.linkUp(0, first);
    TEST_ASSERT_TRUE(gate.command(100, first, [&] { pump = 0.0f; }));
    const uint32_t now = TIMEOUT_MS + 101;
    const auto timeout = gate.timeout(now, true, [&] { pump = 0.0f; });
    TEST_ASSERT_TRUE(timeout.entered && timeout.dropLink);
    TEST_ASSERT_EQUAL_UINT32(first, timeout.connection);
    // The subscribe event, then a command on it, before the drop goes through.
    const uint32_t resubscribed = link.update(true);
    TEST_ASSERT_EQUAL_UINT32(first, resubscribed);
    gate.linkUp(now + 1, resubscribed);
    TEST_ASSERT_TRUE(gate.pingOverdue(now + 2)); // the window was not refreshed
    TEST_ASSERT_FALSE(gate.command(now + 2, resubscribed, [&] { pump = 50.0f; }));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, pump);
    TEST_ASSERT_TRUE(gate.ended(resubscribed));                                     // dropped again while it stays up
    TEST_ASSERT_FALSE(gate.timeout(now + 3, true, [] {}).dropLink); // ended once, not re-ended
    // The drop goes through, the display reconnects.
    link.update(false);
    const uint32_t second = link.update(true);
    TEST_ASSERT_NOT_EQUAL(first, second);
    TEST_ASSERT_FALSE(gate.ended(second));
    gate.linkUp(now + 3000, second);
    TEST_ASSERT_FALSE(gate.pingOverdue(now + 3001));
    TEST_ASSERT_TRUE(gate.command(now + 3001, second, [&] { pump = 50.0f; }));
    TEST_ASSERT_TRUE(gate.state().ok());
    TEST_ASSERT_EQUAL_FLOAT(50.0f, pump);
    // A late message of the ended connection, after the new one was accepted: still refused.
    TEST_ASSERT_FALSE(gate.command(now + 3002, first, [&] { pump = 75.0f; }));
    TEST_ASSERT_EQUAL_FLOAT(50.0f, pump);
}

// The connection id changes only on a real change: connect and subscribe share one, down and up give a new one.
static void test_link_connection_changes_only_on_a_real_change() {
    LinkConnection link;
    TEST_ASSERT_EQUAL_UINT32(0, link.current());
    const uint32_t up = link.update(true);
    TEST_ASSERT_EQUAL_UINT32(up, link.update(true));
    TEST_ASSERT_EQUAL_UINT32(up, link.update(true));
    const uint32_t down = link.update(false);
    TEST_ASSERT_NOT_EQUAL(up, down);
    TEST_ASSERT_EQUAL_UINT32(down, link.update(false));
    const uint32_t again = link.update(true);
    TEST_ASSERT_TRUE(again != up && again != down);
    TEST_ASSERT_EQUAL_UINT32(again, link.current());
}

// The link dropped while the watchdog was due: the timeout is that of the connection that was pinged. The display's
// next connection is a later one, so it is not refused.
static void test_timeout_while_the_link_is_down_does_not_refuse_the_next_connection() {
    LinkConnection link;
    PowerOutputGate gate(TIMEOUT_MS);
    const uint32_t up = link.update(true);
    gate.linkUp(0, up);
    link.update(false);
    const auto timeout = gate.timeout(TIMEOUT_MS + 1, true, [] {});
    TEST_ASSERT_TRUE(timeout.dropLink);
    TEST_ASSERT_EQUAL_UINT32(up, timeout.connection);
    const uint32_t next = link.update(true);
    gate.linkUp(TIMEOUT_MS + 2000, next);
    TEST_ASSERT_TRUE(gate.ping(TIMEOUT_MS + 2001, next));
    TEST_ASSERT_TRUE(gate.state().ok());
}

// Review 10: UART took the session over from a BLE link whose ping had run out. Endpoint already reports the UART
// connection, its linkUp() still waits in the dispatch queue when the watchdog runs: the timeout is the BLE
// connection's, UART is not ended, and its first command runs once its window starts.
static void test_link_up_still_queued_does_not_take_the_old_timeout() {
    LinkConnection link;
    PowerOutputGate gate(TIMEOUT_MS);
    float pump = 0.0f;
    const uint32_t ble = link.update(true);
    gate.linkUp(0, ble);
    link.update(false);                      // the takeover: BLE's session ends ...
    const uint32_t uart = link.update(true); // ... and UART's begins; gate.linkUp(uart) is still queued
    const uint32_t now = TIMEOUT_MS + 1;
    const auto timeout = gate.timeout(now, true, [&] { pump = 0.0f; });
    TEST_ASSERT_TRUE(timeout.entered && timeout.dropLink);
    TEST_ASSERT_EQUAL_UINT32(ble, timeout.connection);
    TEST_ASSERT_FALSE(gate.ended(uart));
    gate.linkUp(now + 1, uart); // the queued event
    TEST_ASSERT_FALSE(gate.pingOverdue(now + 2));
    TEST_ASSERT_TRUE(gate.command(now + 2, uart, [&] { pump = 50.0f; }));
    TEST_ASSERT_TRUE(gate.state().ok());
    TEST_ASSERT_EQUAL_FLOAT(50.0f, pump);
}

// The window belongs to the newest connection: a late event of an older one, even one never ended, neither counts as
// a ping nor takes the window back.
static void test_older_connection_does_not_take_the_window_back() {
    PowerOutputGate gate(TIMEOUT_MS);
    gate.linkUp(0, C);
    gate.linkUp(1000, C + 2);
    gate.linkUp(TIMEOUT_MS + 500, C);
    TEST_ASSERT_FALSE(gate.ping(TIMEOUT_MS + 500, C));
    float pump = 0.0f;
    TEST_ASSERT_FALSE(gate.command(TIMEOUT_MS + 500, C, [&] { pump = 50.0f; }));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, pump);
    TEST_ASSERT_TRUE(gate.pingOverdue(TIMEOUT_MS + 1001));
    const auto timeout = gate.timeout(TIMEOUT_MS + 1001, true, [] {});
    TEST_ASSERT_EQUAL_UINT32(C + 2, timeout.connection);
    TEST_ASSERT_FALSE(gate.ended(C + 4));
}

// A timeout during a firmware update keeps the link: the session goes on, and its next ping clears the timeout.
static void test_timeout_without_a_dropped_link_recovers_on_the_next_ping() {
    PowerOutputGate gate(TIMEOUT_MS);
    gate.linkUp(0, C);
    bool stopped = false;
    const auto timeout = gate.timeout(TIMEOUT_MS + 1, false, [&] { stopped = true; });
    TEST_ASSERT_TRUE(timeout.entered);
    TEST_ASSERT_FALSE(timeout.dropLink);
    TEST_ASSERT_FALSE(gate.ended(C));
    TEST_ASSERT_TRUE(stopped);
    TEST_ASSERT_EQUAL_INT(ControllerErrorState::TIMEOUT, gate.state().get());
    TEST_ASSERT_TRUE(gate.ping(TIMEOUT_MS + 2, C));
    TEST_ASSERT_TRUE(gate.state().ok());
}

static void test_ping_window() {
    PowerOutputGate gate(TIMEOUT_MS);
    gate.linkUp(1000, C);
    TEST_ASSERT_FALSE(gate.pingOverdue(1000 + TIMEOUT_MS));
    TEST_ASSERT_TRUE(gate.pingOverdue(1001 + TIMEOUT_MS));
    TEST_ASSERT_FALSE(gate.pingOverdue(900)); // a ping stamped after the loop read the clock
    gate.linkUp(0xFFFFFF00u, C);
    TEST_ASSERT_FALSE(gate.pingOverdue(0x100u)); // across the tick wrap
    TEST_ASSERT_TRUE(gate.pingOverdue(0xFFFFFF00u + TIMEOUT_MS + 1));
    TEST_ASSERT_TRUE(gate.ping(5, C)); // a fresh ping
    TEST_ASSERT_FALSE(gate.pingOverdue(5 + TIMEOUT_MS));
}

// The fault outranks the timeout and the next ping.
static void test_fault_while_the_link_drops_stays_latched() {
    PowerOutputGate gate(TIMEOUT_MS);
    gate.linkUp(0, C);
    float pump = 0.0f;
    const auto timeout = gate.timeout(TIMEOUT_MS + 1, true, [&] { pump = 0.0f; });
    TEST_ASSERT_TRUE(timeout.entered && timeout.dropLink);
    TEST_ASSERT_TRUE(gate.fault([&] { pump = 0.0f; })); // while the link is dropped
    TEST_ASSERT_FALSE(gate.fault([] {}));               // stopped once
    gate.linkUp(TIMEOUT_MS + 5000, C + 2);              // the display reconnects
    TEST_ASSERT_TRUE(gate.ping(TIMEOUT_MS + 5001, C + 2));
    TEST_ASSERT_EQUAL_INT(ControllerErrorState::RUNAWAY, gate.state().get());
    TEST_ASSERT_FALSE(gate.command(TIMEOUT_MS + 5002, C + 2, [&] { pump = 0.5f; }));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, pump);
    const auto silent = gate.timeout(2 * TIMEOUT_MS + 6000, true, [] {});
    TEST_ASSERT_FALSE(silent.entered); // no timeout replaces it
    TEST_ASSERT_TRUE(silent.dropLink); // the silent new link is dropped in turn
    TEST_ASSERT_EQUAL_UINT32(C + 2, silent.connection);
    TEST_ASSERT_TRUE(gate.state().latched());
}

static void test_error_state_transitions() {
    ControllerErrorState state;
    TEST_ASSERT_TRUE(state.ok());
    TEST_ASSERT_FALSE(state.clearTimeout());
    TEST_ASSERT_TRUE(state.enterTimeout());
    TEST_ASSERT_FALSE(state.enterTimeout());
    TEST_ASSERT_EQUAL_INT(ControllerErrorState::TIMEOUT, state.get());
    TEST_ASSERT_TRUE(state.clearTimeout());
    TEST_ASSERT_TRUE(state.ok());
    TEST_ASSERT_TRUE(state.latchRunaway());
    TEST_ASSERT_FALSE(state.latchRunaway());
    TEST_ASSERT_FALSE(state.enterTimeout());
    TEST_ASSERT_FALSE(state.clearTimeout());
    TEST_ASSERT_EQUAL_INT(ControllerErrorState::RUNAWAY, state.get());
}

// Two threads for real, without the gate: the latch holds against a watchdog flipping timeouts and pings.
static void test_latch_holds_against_a_racing_watchdog() {
    for (int run = 0; run < 200; run++) {
        ControllerErrorState state;
        std::atomic<bool> go{false};
        bool healthyAfterLatch = false;
        std::thread watchdog([&] {
            while (!go.load()) {
            }
            bool seen = false;
            for (int i = 0; i < 2000; i++) {
                state.enterTimeout();
                state.clearTimeout();
                if (seen && state.ok())
                    healthyAfterLatch = true;
                seen = seen || state.latched();
            }
        });
        std::thread fault([&] {
            while (!go.load()) {
            }
            for (volatile int spin = 0; spin < run * 10; spin++) {
            }
            state.latchRunaway();
        });
        go = true;
        watchdog.join();
        fault.join();
        TEST_ASSERT_FALSE(healthyAfterLatch);
        TEST_ASSERT_EQUAL_INT(ControllerErrorState::RUNAWAY, state.get());
    }
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_valve_command_and_fault_never_switch_on_after_the_fault);
    RUN_TEST(test_pump_command_during_the_timeout_is_refused);
    RUN_TEST(test_watchdog_stands_down_after_a_command_that_got_in_first);
    RUN_TEST(test_subscribe_on_the_timed_out_connection_is_no_new_session);
    RUN_TEST(test_link_connection_changes_only_on_a_real_change);
    RUN_TEST(test_timeout_while_the_link_is_down_does_not_refuse_the_next_connection);
    RUN_TEST(test_timeout_without_a_dropped_link_recovers_on_the_next_ping);
    RUN_TEST(test_link_up_still_queued_does_not_take_the_old_timeout);
    RUN_TEST(test_older_connection_does_not_take_the_window_back);
    RUN_TEST(test_ping_window);
    RUN_TEST(test_fault_while_the_link_drops_stays_latched);
    RUN_TEST(test_error_state_transitions);
    RUN_TEST(test_latch_holds_against_a_racing_watchdog);
    return UNITY_END();
}
