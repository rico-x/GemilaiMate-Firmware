// LinkSelector hands frames of its links on in order with active-link changes: a BLE frame being delivered while UART
// takes the session over keeps the BLE connection, so the output gate refuses it once that connection has timed out.
// The session above is a stand-in for Endpoint that fixes a frame's connection on arrival, as Endpoint::handleData does.
//
// The ping watchdog drops only the connection that timed out: LinkSelector checks it with link changes held off, and the
// transport (the real UartTransport here) checks its own connection again when it drops.
//
// pio test -e native -f test_link_selector
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// What UartTransport takes from Arduino: a byte stream and the clock.
static unsigned long fakeMillis = 0;
static unsigned long millis() { return fakeMillis; }
class Stream {
  public:
    virtual ~Stream() = default;
    virtual int available() = 0;
    virtual int read() = 0;
    virtual size_t write(const uint8_t *data, size_t length) = 0;
};

#include "../../lib/NanoPbComm/src/LinkConnection.h"
#include "../../lib/NanoPbComm/src/LinkSelector.cpp"
#include "../../lib/NanoPbComm/src/uart/UartTransport.cpp"
#include <PowerOutputGate.h>
#include <unity.h>

void setUp() {}
void tearDown() {}

namespace {
constexpr uint32_t TIMEOUT_MS = 20000;

// A link with its own connection ids and a drop that waits for the link's task, as BLE and UART do.
class FakeLink : public Transport {
  public:
    bool send(const uint8_t *, size_t) override { return true; }
    bool isConnected() const override { return up; }
    size_t maxDatagram() const override { return 244; }
    uint32_t linkId() const override { return id.load(); }
    void drop(uint32_t linkId) override {
        requested = linkId;
        dropPending = true;
    }
    void connect(bool connected) {
        if (connected && !up)
            id++;
        up = connected;
        emitConnection(connected);
    }
    void deliver(uint8_t command) { emitData(&command, 1); }
    // The link's task: a requested drop goes ahead only while that connection is up.
    void runTask() {
        if (dropPending.exchange(false) && up && requested.load() == id.load()) {
            drops++;
            connect(false);
        }
    }
    int drops = 0;

  private:
    std::atomic<bool> up{false};
    std::atomic<uint32_t> id{0};
    std::atomic<uint32_t> requested{0};
    std::atomic<bool> dropPending{false};
};

struct Flag {
    std::atomic<bool> set{false};
    void raise() { set = true; }
    void wait() {
        while (!set.load())
            std::this_thread::yield();
    }
};

// Endpoint stand-in: one connection id per real link change; a frame's id is taken on arrival.
struct Session {
    LinkConnection link;
    std::atomic<uint32_t> current{0};
    std::mutex mutex;
    std::vector<std::pair<uint32_t, uint8_t>> frames; // (connection, command)
    std::function<void()> onArrival;                  // runs once, before the frame's id is taken
    std::vector<std::pair<bool, uint32_t>> queued;    // connection events for the dispatch task: (connected, id)

    explicit Session(LinkSelector &selector) {
        selector.onConnectionChange([this](bool connected) {
            current = link.update(connected); // published at once, as Endpoint::handleConnection does
            std::lock_guard<std::mutex> lock(mutex);
            queued.emplace_back(connected, current.load());
        });
        selector.onData([this](const uint8_t *data, size_t) {
            if (onArrival) {
                auto hook = std::move(onArrival);
                onArrival = nullptr;
                hook();
            }
            const uint32_t connection = current.load();
            std::lock_guard<std::mutex> lock(mutex);
            frames.emplace_back(connection, data[0]);
        });
    }

    // The dispatch task getting to the queued connection events: the controller's onConnectionChange.
    void dispatch(PowerOutputGate &gate, uint32_t now) {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto &[connected, connection] : queued) {
            if (connected)
                gate.linkUp(now, connection);
        }
        queued.clear();
    }
};
} // namespace

// Review 8, case 2: the BLE connection has timed out; a BLE frame with a 50 % pump command is being handed on when
// UART comes up and takes the session over. The frame keeps the BLE connection, and the gate refuses it.
static void test_ble_frame_during_a_uart_takeover_keeps_the_ble_connection() {
    LinkSelector selector;
    FakeLink ble, uart;
    selector.add(LinkType::Ble, ble);
    selector.add(LinkType::Uart, uart);
    selector.setPreferred(LinkType::Uart);
    Session session(selector);
    PowerOutputGate gate(TIMEOUT_MS);
    float pump = 0.0f;

    ble.connect(true);
    ble.connect(true); // subscribe
    const uint32_t bleConnection = session.current.load();
    gate.linkUp(0, bleConnection);
    const auto timeout = gate.timeout(TIMEOUT_MS + 1, true, [&] { pump = 0.0f; });
    TEST_ASSERT_TRUE(timeout.dropLink);
    TEST_ASSERT_EQUAL_UINT32(bleConnection, timeout.connection);

    Flag arriving, takenOver;
    session.onArrival = [&] {
        arriving.raise();
        std::this_thread::sleep_for(std::chrono::milliseconds(40)); // UART tries to take over now
    };
    std::thread bleTask([&] { ble.deliver(50); });
    arriving.wait();
    std::thread uartTask([&] {
        uart.connect(true);
        takenOver.raise();
    });
    bleTask.join();
    uartTask.join();
    TEST_ASSERT_EQUAL(LinkType::Uart, selector.activeType());

    TEST_ASSERT_EQUAL_size_t(1, session.frames.size());
    const auto [connection, command] = session.frames[0];
    TEST_ASSERT_EQUAL_UINT32(bleConnection, connection); // not the UART connection
    TEST_ASSERT_NOT_EQUAL(session.current.load(), connection);
    TEST_ASSERT_FALSE(gate.command(TIMEOUT_MS + 2, connection, [&] { pump = command; }));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, pump);

    // UART is a new connection: its first command clears the timeout.
    uart.deliver(30);
    TEST_ASSERT_EQUAL_size_t(2, session.frames.size());
    const auto [uartConnection, uartCommand] = session.frames[1];
    TEST_ASSERT_EQUAL_UINT32(session.current.load(), uartConnection);
    gate.linkUp(TIMEOUT_MS + 3, uartConnection);
    TEST_ASSERT_TRUE(gate.command(TIMEOUT_MS + 4, uartConnection, [&] { pump = uartCommand; }));
    TEST_ASSERT_EQUAL_FLOAT(30.0f, pump);
}

// After the takeover, BLE frames are not handed on at all.
static void test_frames_of_the_replaced_link_are_dropped() {
    LinkSelector selector;
    FakeLink ble, uart;
    selector.add(LinkType::Ble, ble);
    selector.add(LinkType::Uart, uart);
    selector.setPreferred(LinkType::Uart);
    Session session(selector);
    std::vector<LinkType> selected;
    selector.onSelect([&](LinkType active) { selected.push_back(active); });
    ble.connect(true);
    ble.deliver(1);
    uart.connect(true);
    ble.deliver(2);
    uart.deliver(3);
    TEST_ASSERT_EQUAL_size_t(2, session.frames.size());
    TEST_ASSERT_EQUAL_UINT8(1, session.frames[0].second);
    TEST_ASSERT_EQUAL_UINT8(3, session.frames[1].second);
    TEST_ASSERT_TRUE(session.frames[0].first != session.frames[1].first);
    TEST_ASSERT_EQUAL_size_t(2, selected.size());
    TEST_ASSERT_EQUAL(LinkType::Ble, selected[0]);
    TEST_ASSERT_EQUAL(LinkType::Uart, selected[1]);
    ble.connect(false); // the replaced link going away is not a session event
    TEST_ASSERT_EQUAL(LinkType::Uart, selector.activeType());
    uart.connect(false);
    TEST_ASSERT_EQUAL(LinkType::None, selector.activeType());
    TEST_ASSERT_EQUAL(LinkType::None, selected.back());
}

// A link that is not preferred connecting while another carries the session is rejected, outside the delivery lock:
// the reject callback may hand frames on itself without a deadlock.
static void test_reject_runs_outside_the_delivery_lock() {
    LinkSelector selector;
    FakeLink ble, uart;
    selector.add(LinkType::Ble, ble);
    selector.add(LinkType::Uart, uart);
    selector.setPreferred(LinkType::Uart);
    Session session(selector);
    uart.connect(true);
    bool rejected = false;
    selector.onReject([&](LinkType) {
        rejected = true;
        uart.deliver(7); // would deadlock if the lock were still held
    });
    ble.connect(true);
    TEST_ASSERT_TRUE(rejected);
    TEST_ASSERT_EQUAL_size_t(1, session.frames.size());
}

// Review 9: the ping watchdog of the BLE connection stops the outputs, and UART comes up during the stop and takes the
// session over. The drop for the BLE connection leaves UART up, the first time and on the retries.
static void test_timeout_drop_leaves_a_uart_link_that_came_up_during_the_stop() {
    LinkSelector selector;
    FakeLink ble, uart;
    selector.add(LinkType::Ble, ble);
    selector.add(LinkType::Uart, uart);
    selector.setPreferred(LinkType::Uart);
    Session session(selector);
    PowerOutputGate gate(TIMEOUT_MS);

    ble.connect(true);
    const uint32_t bleConnection = session.current.load();
    gate.linkUp(0, bleConnection);
    const auto timeout = gate.timeout(TIMEOUT_MS + 1, true, [&] { uart.connect(true); });
    TEST_ASSERT_TRUE(timeout.dropLink);
    TEST_ASSERT_EQUAL_UINT32(bleConnection, timeout.connection);
    TEST_ASSERT_EQUAL(LinkType::Uart, selector.activeType());
    const auto timedOut = [&] { return session.current.load() == timeout.connection; };
    TEST_ASSERT_FALSE(selector.dropActive(timedOut));
    TEST_ASSERT_FALSE(selector.dropActive(timedOut)); // a retry
    uart.runTask();
    TEST_ASSERT_TRUE(uart.isConnected());
    TEST_ASSERT_EQUAL(0, uart.drops);
}

// The timed-out connection is still the current one: its link is asked to drop it, every time.
static void test_timeout_drop_asks_the_link_of_the_timed_out_connection() {
    LinkSelector selector;
    FakeLink ble, uart;
    selector.add(LinkType::Ble, ble);
    selector.add(LinkType::Uart, uart);
    selector.setPreferred(LinkType::Uart);
    Session session(selector);
    ble.connect(true);
    const uint32_t connection = session.current.load();
    const auto timedOut = [&] { return session.current.load() == connection; };
    TEST_ASSERT_TRUE(selector.dropActive(timedOut));
    TEST_ASSERT_TRUE(selector.dropActive(timedOut)); // a retry while the link has not gone yet
    ble.runTask();
    TEST_ASSERT_EQUAL(1, ble.drops);
    TEST_ASSERT_EQUAL(LinkType::None, selector.activeType());
    TEST_ASSERT_FALSE(selector.dropActive(timedOut)); // gone: nothing left to drop
}

// The drop was asked for the old BLE connection, and the display reconnected before the BLE task got to it: the new
// connection stays up.
static void test_timeout_drop_leaves_a_reconnected_link() {
    LinkSelector selector;
    FakeLink ble;
    selector.add(LinkType::Ble, ble);
    Session session(selector);
    ble.connect(true);
    const uint32_t connection = session.current.load();
    TEST_ASSERT_TRUE(selector.dropActive([&] { return session.current.load() == connection; }));
    ble.connect(false);
    ble.connect(true);
    ble.runTask();
    TEST_ASSERT_TRUE(ble.isConnected());
    TEST_ASSERT_EQUAL(0, ble.drops);
    TEST_ASSERT_EQUAL(LinkType::Ble, selector.activeType());
}

// Review 10: UART comes up just before the watchdog runs. Endpoint already reports the UART connection, while the
// controller's linkUp() for it still waits in the dispatch queue: the timeout is the BLE connection's, UART is neither
// ended nor dropped, and it runs the next command once its linkUp() is through.
static void test_uart_up_with_its_link_up_still_queued_is_not_timed_out() {
    LinkSelector selector;
    FakeLink ble, uart;
    selector.add(LinkType::Ble, ble);
    selector.add(LinkType::Uart, uart);
    selector.setPreferred(LinkType::Uart);
    Session session(selector);
    PowerOutputGate gate(TIMEOUT_MS);
    float pump = 0.0f;

    ble.connect(true);
    const uint32_t bleConnection = session.current.load();
    session.dispatch(gate, 0);
    uart.connect(true); // takes the session over; its linkUp() stays queued until after the watchdog
    const uint32_t uartConnection = session.current.load();
    TEST_ASSERT_NOT_EQUAL(bleConnection, uartConnection);

    // handlePingTimeout, with the BLE ping 20 s old
    const auto timeout = gate.timeout(TIMEOUT_MS + 1, true, [&] { pump = 0.0f; });
    TEST_ASSERT_TRUE(timeout.entered && timeout.dropLink);
    TEST_ASSERT_EQUAL_UINT32(bleConnection, timeout.connection);
    TEST_ASSERT_FALSE(gate.ended(uartConnection));
    TEST_ASSERT_FALSE(selector.dropActive([&] { return session.current.load() == timeout.connection; }));
    uart.runTask();
    TEST_ASSERT_TRUE(uart.isConnected());

    session.dispatch(gate, TIMEOUT_MS + 2); // now the UART linkUp()
    TEST_ASSERT_FALSE(gate.pingOverdue(TIMEOUT_MS + 3));
    TEST_ASSERT_TRUE(gate.command(TIMEOUT_MS + 3, uartConnection, [&] { pump = 50.0f; }));
    TEST_ASSERT_TRUE(gate.state().ok());
    TEST_ASSERT_EQUAL_FLOAT(50.0f, pump);
}

// --- The real UartTransport: two ends on an in-memory wire ---------------------------------------------------------

class Wire : public Stream {
  public:
    std::deque<uint8_t> rx;
    Wire *peer = nullptr;
    bool cut = false; // nothing we write arrives
    int available() override { return static_cast<int>(rx.size()); }
    int read() override {
        if (rx.empty())
            return -1;
        const int byte = rx.front();
        rx.pop_front();
        return byte;
    }
    size_t write(const uint8_t *data, size_t length) override {
        if (!cut)
            peer->rx.insert(peer->rx.end(), data, data + length);
        return length;
    }
};

static void runUart(UartTransport &a, UartTransport &b, unsigned long ms) {
    for (unsigned long t = 0; t < ms; t += 10) {
        fakeMillis += 10;
        a.loop();
        b.loop();
    }
}

// A UART drop asked for a connection that has gone down and come up again since leaves the new one up; a drop of the
// current connection mutes the link.
static void test_uart_drops_only_the_connection_it_was_asked_for() {
    Wire wireA, wireB;
    wireA.peer = &wireB;
    wireB.peer = &wireA;
    UartTransport a(wireA), b(wireB);
    a.begin();
    b.begin();
    runUart(a, b, 300);
    TEST_ASSERT_TRUE(a.isConnected());
    const uint32_t first = a.linkId();

    wireB.cut = true; // the peer falls silent long enough for the link to drop, then comes back
    runUart(a, b, 1500);
    TEST_ASSERT_FALSE(a.isConnected());
    wireB.cut = false;
    runUart(a, b, 300);
    TEST_ASSERT_TRUE(a.isConnected());
    TEST_ASSERT_TRUE(a.linkId() != first);

    a.drop(first);
    runUart(a, b, 100);
    TEST_ASSERT_TRUE(a.isConnected());

    a.drop(a.linkId());
    runUart(a, b, 10);
    TEST_ASSERT_FALSE(a.isConnected());
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_ble_frame_during_a_uart_takeover_keeps_the_ble_connection);
    RUN_TEST(test_frames_of_the_replaced_link_are_dropped);
    RUN_TEST(test_reject_runs_outside_the_delivery_lock);
    RUN_TEST(test_timeout_drop_leaves_a_uart_link_that_came_up_during_the_stop);
    RUN_TEST(test_timeout_drop_asks_the_link_of_the_timed_out_connection);
    RUN_TEST(test_timeout_drop_leaves_a_reconnected_link);
    RUN_TEST(test_uart_up_with_its_link_up_still_queued_is_not_timed_out);
    RUN_TEST(test_uart_drops_only_the_connection_it_was_asked_for);
    return UNITY_END();
}
