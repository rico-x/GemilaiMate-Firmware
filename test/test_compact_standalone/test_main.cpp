#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <unity.h>
#include <vector>

#include "../../lib/NanoPbComm/src/LinkSelector.cpp"
#include "../../lib/NanoPbComm/src/LocalHeartbeat.h"
#include "../../lib/NanoPbComm/src/LocalStatus.h"
#include "../../lib/NanoPbComm/src/LocalTransport.h"
#include <PowerOutputGate.h>
#include <RetainedFault.h>
#include <standalone/DeferredShot.h>
#include <standalone/UpdateTrial.h>

void setUp() {}
void tearDown() {}

static void test_no_delivery_before_both_ends_are_ready() {
    LocalLink bus;
    LinkSelector app, board;
    app.add(LinkType::Local, bus.client());
    board.add(LinkType::Local, bus.server());
    std::vector<int> events;
    const uint8_t cmd[] = {7};
    app.onConnectionChange([&](bool up) {
        events.push_back(up ? 1 : -1);
        if (up)
            TEST_ASSERT_TRUE(app.send(cmd, sizeof(cmd)));
    });
    board.onConnectionChange([&](bool up) { events.push_back(up ? 2 : -2); });
    board.onData([&](const uint8_t *p, size_t n) {
        events.push_back(*p);
        const uint8_t ack = 8;
        TEST_ASSERT_TRUE(board.send(&ack, 1));
    });
    app.onData([&](const uint8_t *p, size_t) { events.push_back(*p); });
    TEST_ASSERT_FALSE(app.send(cmd, sizeof(cmd)));
    bus.start();
    bus.start();
    TEST_ASSERT_EQUAL(2, events.size());
    TEST_ASSERT_TRUE(app.activeType() == LinkType::Local);
    bus.pump();
    const int expected[] = {1, 2, 7, 8};
    TEST_ASSERT_EQUAL(4, events.size());
    TEST_ASSERT_EQUAL_INT_ARRAY(expected, events.data(), 4);
}

static void test_full_queue_preserves_datagrams_and_applies_backpressure() {
    LocalLink bus;
    bus.start();
    std::array<uint8_t, LocalLink::MTU + 1> frame{};
    TEST_ASSERT_FALSE(bus.client().send(nullptr, 1));
    TEST_ASSERT_FALSE(bus.client().send(frame.data(), 0));
    TEST_ASSERT_FALSE(bus.client().send(frame.data(), frame.size()));
    for (size_t i = 0; i < LocalLink::DEPTH; i++) {
        frame.fill(i);
        TEST_ASSERT_TRUE(bus.client().send(frame.data(), LocalLink::MTU));
    }
    TEST_ASSERT_FALSE(bus.client().send(frame.data(), 1));
    int count = 0;
    bus.server().onData([&](const uint8_t *bytes, size_t len) {
        TEST_ASSERT_EQUAL(LocalLink::MTU, len);
        TEST_ASSERT_EACH_EQUAL_UINT8(count, bytes, len);
        ++count;
    });
    bus.pump();
    TEST_ASSERT_EQUAL(LocalLink::DEPTH, count);
    TEST_ASSERT_TRUE(bus.client().send(frame.data(), 1));
}

static void test_timeout_stops_output_and_prevents_replay() {
    LocalLink bus;
    LinkSelector server;
    server.add(LinkType::Local, bus.server());
    PowerOutputGate gate(5000);
    int stops = 0, deliveries = 0;
    bool on = false;
    server.onConnectionChange([&](bool up) {
        if (up)
            gate.linkUp(1, 1);
        else
            ++stops;
    });
    server.onData([&](const uint8_t *, size_t) {
        ++deliveries;
        gate.command(10, 1, [&] { on = true; });
    });
    bus.start();
    const uint8_t cmd = 1;
    TEST_ASSERT_TRUE(bus.client().send(&cmd, 1));
    bus.pump();
    TEST_ASSERT_TRUE(on);
    TEST_ASSERT_TRUE(bus.client().send(&cmd, 1));
    bus.client().drop(99);
    TEST_ASSERT_TRUE(server.isConnected());
    const auto t = gate.timeout(5011, true, [&] { on = false; });
    TEST_ASSERT_TRUE(t.dropLink);
    TEST_ASSERT_TRUE(server.dropActive([&] { return t.connection == 1; }));
    TEST_ASSERT_FALSE(server.isConnected());
    bus.pump();
    bus.start();
    bus.pump();
    TEST_ASSERT_FALSE(gate.command(5020, 1, [&] { on = true; }));
    TEST_ASSERT_FALSE(on);
    TEST_ASSERT_EQUAL(1, deliveries);
    TEST_ASSERT_EQUAL(1, stops);
    TEST_ASSERT_FALSE(bus.client().send(&cmd, 1));
}

static void test_cross_core_producer() {
    LocalLink bus;
    bus.start();
    constexpr unsigned end = 20000;
    unsigned next = 0;
    bool sequenceOk = true;
    bus.server().onData([&](const uint8_t *bytes, size_t len) {
        unsigned value = 0;
        if (len == sizeof(value))
            memcpy(&value, bytes, len);
        sequenceOk &= len == sizeof(value) && value == next++;
    });
    std::atomic<bool> done{false};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    std::thread writer([&] {
        for (unsigned i = 0; i < end; i++)
            while (!bus.client().send(reinterpret_cast<const uint8_t *>(&i), sizeof(i))) {
                if (std::chrono::steady_clock::now() >= deadline) {
                    done = true;
                    return;
                }
                std::this_thread::yield();
            }
        done = true;
    });
    while (!done)
        bus.pump();
    writer.join();
    bus.pump();
    TEST_ASSERT_TRUE(sequenceOk);
    TEST_ASSERT_EQUAL(end, next);
}

static void test_deferred_history_only_publishes_a_complete_log() {
    DeferredShot shot;
    uint8_t storage[6]{};
    const uint8_t data[] = {1, 2, 3};
    const uint8_t header[] = {4, 5, 6};
    int commits = 0;
    auto save = [&](const uint8_t *p, size_t len) {
        ++commits;
        return len == 6 && memcmp(p, header, 3) == 0 && memcmp(p + 3, data, 3) == 0;
    };
    shot.begin(storage, 6);
    shot.write(data, 3);
    shot.write(data, 3);
    TEST_ASSERT_EQUAL(0, commits);
    TEST_ASSERT_TRUE(shot.finish(header, 3, save));
    TEST_ASSERT_FALSE(shot.finish(header, 3, save));
    shot.begin(storage, 6);
    shot.write(data, 3);
    shot.write(data, 3);
    shot.write(data, 1);
    TEST_ASSERT_FALSE(shot.finish(header, 3, save));
    shot.begin(nullptr, 6);
    shot.write(data, 3);
    TEST_ASSERT_FALSE(shot.finish(header, 3, save));
    TEST_ASSERT_EQUAL(1, commits);
}

static void test_standby_and_active_pings_after_cpu0_pause() {
    // Synthetic 2 ms pump ticks. Leave three seconds of CPU0 work out after the first second.
    for (const uint32_t period : {1000u, 100u}) {
        LocalHeartbeat beat;
        PowerOutputGate gate(5000);
        beat.begin(0);
        gate.linkUp(0, 1);
        for (uint32_t t = 0; t <= 8000; t += 2) {
            if (t % period == 0 && (t <= 1000 || t > 4000))
                beat.progress(t);
            if (beat.takePing(t)) {
                beat.received(t);
                TEST_ASSERT_TRUE(gate.ping(beat.controlTime(), 1));
            }
            TEST_ASSERT_FALSE(gate.pingOverdue(t));
        }
        TEST_ASSERT_EQUAL_UINT32(period == 1000 ? 4000 : 2300, beat.maxGap());
    }
}

static void test_stalled_logic_cannot_be_kept_alive_by_pump_or_commands() {
    LocalHeartbeat beat;
    PowerOutputGate gate(5000);
    beat.begin(0);
    gate.linkUp(0, 1);
    TEST_ASSERT_FALSE(beat.takePing(900));
    beat.progress(1000);
    TEST_ASSERT_TRUE(beat.takePing(1000));
    bool on = false;
    TEST_ASSERT_TRUE(gate.command(beat.controlTime(), 1, [&] { on = true; }));
    for (uint32_t now = 2000; now <= 6000; now += 1000) {
        TEST_ASSERT_FALSE(beat.takePing(now));
        TEST_ASSERT_TRUE(gate.ping(beat.controlTime(), 1)); // late delivery
        TEST_ASSERT_TRUE(gate.command(beat.controlTime(), 1, [] {}));
    }
    TEST_ASSERT_FALSE(gate.pingOverdue(6000));
    TEST_ASSERT_TRUE(gate.timeout(6001, true, [&] { on = false; }).dropLink);
    beat.progress(6100);
    TEST_ASSERT_FALSE(gate.command(beat.controlTime(), 1, [&] { on = true; }));
    TEST_ASSERT_FALSE(on);
}

static void test_heartbeat_freshness_and_millis_wrap() {
    LocalHeartbeat beat;
    beat.begin(UINT32_MAX - 1000);
    beat.progress(UINT32_MAX - 100);
    TEST_ASSERT_TRUE(beat.takePing(UINT32_MAX - 100));
    beat.received(UINT32_MAX - 100);
    beat.progress(899);
    TEST_ASSERT_TRUE(beat.takePing(899));
    beat.received(899);
    TEST_ASSERT_EQUAL_UINT32(1000, beat.maxGap());
    beat.progress(1000);
    TEST_ASSERT_FALSE(beat.takePing(2001)); // stale unused progress
    beat.progress(2010);
    TEST_ASSERT_TRUE(beat.takePing(2010));
    beat.received(2040);
    TEST_ASSERT_EQUAL_UINT32(1141, beat.maxGap());
}

static void test_every_queued_frame_and_drop_wakes_the_pump() {
    LocalLink bus;
    int wakes = 0;
    bus.setWake([](void *arg) { ++*static_cast<int *>(arg); }, &wakes);
    const uint8_t frame[] = {1};
    TEST_ASSERT_FALSE(bus.client().send(frame, 1)); // not started: nothing queued
    TEST_ASSERT_EQUAL(0, wakes);
    bus.start();
    TEST_ASSERT_TRUE(bus.client().send(frame, 1));
    TEST_ASSERT_TRUE(bus.server().send(frame, 1));
    TEST_ASSERT_EQUAL(2, wakes);
    bus.pump();
    bus.server().drop(2); // another session
    TEST_ASSERT_EQUAL(2, wakes);
    bus.server().drop(1);
    bus.server().drop(1);
    TEST_ASSERT_EQUAL(3, wakes);
    bus.pump();
    TEST_ASSERT_FALSE(bus.client().isConnected());
}

static void test_fault_survives_every_reset_but_power_on() {
    RetainedFault memory{0x12345678, 0x9ABCDEF0}; // noise after a power-on
    TEST_ASSERT_FALSE(memory.restore(true));
    TEST_ASSERT_FALSE(memory.restore(false)); // a healthy restart
    memory.latch();
    for (int restart = 0; restart < 3; ++restart)
        TEST_ASSERT_TRUE(memory.restore(false));
    TEST_ASSERT_FALSE(memory.restore(true));
    TEST_ASSERT_FALSE(memory.restore(false));
    // Another firmware's data after a reset is no record.
    RetainedFault foreign{RetainedFault::MAGIC, 0};
    TEST_ASSERT_FALSE(foreign.restore(false));
}

static void test_stop_reason_names_the_first_cause() {
    PowerOutputGate gate(5000);
    gate.linkUp(1000, 1);
    const auto timeout = gate.timeout(6010, true, [] {});
    TEST_ASSERT_TRUE(timeout.dropLink);
    TEST_ASSERT_EQUAL_UINT32(5010, timeout.silentMs);
    LocalStatus stalled;
    TEST_ASSERT_TRUE(stalled.stop() == LocalStatus::Stop::None);
    stalled.outputsTimedOut(timeout.silentMs);
    stalled.outputsTimedOut(9000);
    TEST_ASSERT_TRUE(stalled.stop() == LocalStatus::Stop::Stalled);
    TEST_ASSERT_EQUAL_UINT32(5010, stalled.silentMs());
    LocalStatus rejected;
    rejected.rejectBoard(7, 812);
    rejected.outputsTimedOut(5010); // no link in that state, but it must not hide the reason either
    TEST_ASSERT_TRUE(rejected.boardRejected());
    TEST_ASSERT_EQUAL(7, rejected.boardId());
    TEST_ASSERT_EQUAL_UINT32(812, rejected.boardMillivolts());
}

static void test_update_is_confirmed_after_an_unbroken_healthy_period() {
    UpdateTrial trial;
    const uint32_t start = UINT32_MAX - 10000; // across the millis() wrap
    TEST_ASSERT_FALSE(trial.confirmed(start, false));
    TEST_ASSERT_FALSE(trial.confirmed(start + 1000, true));
    TEST_ASSERT_FALSE(trial.confirmed(start + 30999, true));
    TEST_ASSERT_FALSE(trial.confirmed(start + 31000, false)); // a break starts the period again
    TEST_ASSERT_FALSE(trial.confirmed(start + 32000, true));
    TEST_ASSERT_FALSE(trial.confirmed(start + 61999, true));
    TEST_ASSERT_TRUE(trial.confirmed(start + 62000, true));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_every_queued_frame_and_drop_wakes_the_pump);
    RUN_TEST(test_fault_survives_every_reset_but_power_on);
    RUN_TEST(test_stop_reason_names_the_first_cause);
    RUN_TEST(test_update_is_confirmed_after_an_unbroken_healthy_period);
    RUN_TEST(test_standby_and_active_pings_after_cpu0_pause);
    RUN_TEST(test_stalled_logic_cannot_be_kept_alive_by_pump_or_commands);
    RUN_TEST(test_heartbeat_freshness_and_millis_wrap);
    RUN_TEST(test_no_delivery_before_both_ends_are_ready);
    RUN_TEST(test_full_queue_preserves_datagrams_and_applies_backpressure);
    RUN_TEST(test_timeout_stops_output_and_prevents_replay);
    RUN_TEST(test_cross_core_producer);
    RUN_TEST(test_deferred_history_only_publishes_a_complete_log);
    return UNITY_END();
}
