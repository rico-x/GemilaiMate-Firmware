// Unit tests: ButtonHandler combo / long-press / click-on-release semantics (GM-200).
// Host-side, no ESP32/Arduino runtime — pio test -e native -f test_button_handler.

#include <unity.h>

#include <functional>
#include <vector>

#include "display/core/ButtonHandler.cpp"

using Event = ButtonHandler::Event;

struct Rig {
    ButtonHandler handler;
    std::vector<std::pair<uint8_t, Event>> events;
    std::vector<uint32_t> sessions; // link session each event was decided on
    std::function<void()> onEvent;  // runs inside the callback, after the event was decided
    uint32_t link = 0;              // session the next raw edge is received on
    unsigned long now = 1000;

    explicit Rig(const ButtonHandler::Config &cfg) {
        handler.setConfig(cfg);
        handler.setCallback([this](uint8_t index, Event event, uint32_t session) {
            events.emplace_back(index, event);
            sessions.push_back(session);
            if (onEvent)
                onEvent();
        });
    }
    void raw(uint8_t index, bool pressed) { handler.onRawState(index, pressed, now, link); }
    // The link changes: the display learns it from the connection callback or its main loop.
    void setSession(uint32_t session) {
        link = session;
        handler.setSession(session);
    }
    // Advance time in 50 ms ticks like the main loop does.
    void advance(unsigned long ms) {
        const unsigned long until = now + ms;
        while (now < until) {
            now += 50;
            handler.loop(now);
        }
    }
    void expect(std::initializer_list<std::pair<uint8_t, Event>> expected) {
        TEST_ASSERT_EQUAL_MESSAGE(expected.size(), events.size(), "event count");
        size_t i = 0;
        for (const auto &e : expected) {
            TEST_ASSERT_EQUAL_MESSAGE(e.first, events[i].first, "button index");
            TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(e.second), static_cast<int>(events[i].second), "event kind");
            i++;
        }
        events.clear();
        sessions.clear();
    }
};

static ButtonHandler::Config latching(bool combo = false) {
    ButtonHandler::Config cfg;
    cfg.combo = combo;
    return cfg;
}

static ButtonHandler::Config momentary(bool combo = false) {
    ButtonHandler::Config cfg;
    cfg.momentary = true;
    cfg.combo = combo;
    return cfg;
}

void setUp() { /* no shared fixture state */ }
void tearDown() { /* no shared fixture state */ }

// --- latching switches ------------------------------------------------------

void test_latching_passes_edges_through_immediately() {
    Rig rig(latching());
    rig.raw(0, true);
    rig.expect({{0, Event::PRESS}});
    rig.advance(1000);
    rig.raw(0, false);
    rig.expect({{0, Event::RELEASE}});
}

void test_latching_combo_window_defers_press() {
    Rig rig(latching(true));
    rig.raw(0, true);
    rig.expect({});
    rig.advance(ButtonHandler::COMBO_WINDOW_MS);
    rig.expect({{0, Event::PRESS}});
    rig.raw(0, false);
    rig.expect({{0, Event::RELEASE}});
}

void test_latching_both_switches_within_window_is_third_button() {
    Rig rig(latching(true));
    rig.raw(0, true);
    rig.advance(100);
    rig.raw(1, true);
    rig.expect({{2, Event::PRESS}});
    rig.advance(2000);
    rig.expect({});
    rig.raw(1, false);
    rig.expect({{2, Event::RELEASE}});
    rig.raw(0, false); // second release is swallowed
    rig.expect({});
}

void test_second_switch_after_window_is_a_plain_press() {
    Rig rig(latching(true));
    rig.raw(0, true);
    rig.advance(500);
    rig.expect({{0, Event::PRESS}});
    rig.raw(1, true);
    rig.advance(ButtonHandler::COMBO_WINDOW_MS);
    rig.expect({{1, Event::PRESS}});
    rig.raw(0, false);
    rig.raw(1, false);
    rig.expect({{0, Event::RELEASE}, {1, Event::RELEASE}});
}

void test_tap_inside_window_delivers_both_edges() {
    Rig rig(latching(true));
    rig.raw(0, true);
    rig.advance(50);
    rig.raw(0, false);
    rig.expect({{0, Event::PRESS}, {0, Event::RELEASE}});
}

// A controller reset re-reports a switch left on: no new action until it is turned off and on again.
void test_latching_repeated_on_is_ignored() {
    Rig rig(latching());
    rig.raw(0, true);
    rig.expect({{0, Event::PRESS}});
    rig.raw(0, true);
    rig.advance(1000);
    rig.expect({});
    rig.raw(0, false);
    rig.raw(0, true);
    rig.expect({{0, Event::RELEASE}, {0, Event::PRESS}});
}

void test_latching_repeated_on_is_ignored_in_combo_window_and_combo() {
    Rig rig(latching(true));
    rig.raw(0, true);
    rig.raw(0, true); // repeated inside the window
    rig.advance(ButtonHandler::COMBO_WINDOW_MS);
    rig.expect({{0, Event::PRESS}});
    rig.raw(0, true);
    rig.expect({});
    rig.raw(0, false);
    rig.expect({{0, Event::RELEASE}});

    rig.raw(0, true);
    rig.raw(1, true);
    rig.expect({{2, Event::PRESS}});
    rig.raw(0, true);
    rig.raw(1, true);
    rig.advance(1000);
    rig.expect({});
    rig.raw(1, false);
    rig.raw(0, false);
    rig.expect({{2, Event::RELEASE}});
}

// --- momentary buttons ------------------------------------------------------

void test_momentary_without_long_press_clicks_on_press() {
    Rig rig(momentary());
    rig.raw(0, true);
    rig.expect({{0, Event::CLICK}});
    rig.advance(1000);
    rig.raw(0, false);
    rig.expect({{0, Event::CLICK_END}});
}

void test_momentary_with_long_press_clicks_on_release() {
    auto cfg = momentary();
    cfg.longPress[0] = true;
    Rig rig(cfg);
    rig.raw(0, true);
    rig.advance(150);
    rig.expect({});
    rig.raw(0, false);
    rig.expect({{0, Event::CLICK}});
}

void test_momentary_long_press_fires_after_timeout_and_suppresses_click() {
    auto cfg = momentary();
    cfg.longPress[0] = true;
    Rig rig(cfg);
    rig.raw(0, true);
    rig.advance(ButtonHandler::LONG_PRESS_MS);
    rig.expect({{0, Event::LONG_PRESS}});
    rig.advance(2000);
    rig.raw(0, false);
    rig.expect({{0, Event::LONG_PRESS_END}});
}

void test_momentary_long_press_counts_from_physical_press_despite_combo_window() {
    auto cfg = momentary(true);
    cfg.longPress[0] = true;
    Rig rig(cfg);
    rig.raw(0, true);
    rig.advance(ButtonHandler::LONG_PRESS_MS);
    rig.expect({{0, Event::LONG_PRESS}});
}

void test_momentary_click_on_press_blocks_long_press() {
    auto cfg = momentary();
    cfg.longPress[0] = true;
    cfg.clickOnPress[0] = true; // hold-to-flush claims the whole hold
    Rig rig(cfg);
    rig.raw(0, true);
    rig.expect({{0, Event::CLICK}});
    rig.advance(1000);
    rig.expect({});
    rig.raw(0, false);
    rig.expect({{0, Event::CLICK_END}});
}

void test_momentary_combo_clicks_third_button_on_release() {
    Rig rig(momentary(true));
    rig.raw(1, true);
    rig.advance(50);
    rig.raw(0, true);
    rig.expect({{2, Event::CLICK}});
    rig.raw(0, false);
    rig.expect({{2, Event::CLICK_END}});
    rig.raw(1, false);
    rig.expect({});
}

void test_momentary_combo_long_press() {
    auto cfg = momentary(true);
    cfg.longPress[2] = true;
    Rig rig(cfg);
    rig.raw(0, true);
    rig.raw(1, true);
    rig.expect({});
    rig.advance(ButtonHandler::LONG_PRESS_MS);
    rig.expect({{2, Event::LONG_PRESS}});
    rig.raw(1, false);
    rig.expect({{2, Event::LONG_PRESS_END}});
}

// A held push button is re-reported after a controller reset: no new click until it is released and pressed again.
void test_momentary_repeated_press_is_ignored() {
    auto cfg = momentary();
    cfg.clickOnPress[0] = true; // hold-to-flush
    Rig rig(cfg);
    rig.raw(0, true);
    rig.expect({{0, Event::CLICK}});
    rig.raw(0, true);
    rig.advance(1000);
    rig.expect({});
    rig.raw(0, false);
    rig.raw(0, true);
    rig.expect({{0, Event::CLICK_END}, {0, Event::CLICK}});
}

// --- controller link changes --------------------------------------------------

// A push button pressed before a link change fires neither its long press nor its click on release.
void test_link_change_drops_long_press_and_click_on_release() {
    auto cfg = momentary();
    cfg.longPress[0] = true;
    Rig rig(cfg);
    rig.raw(0, true);
    rig.setSession(1);
    rig.advance(1000);
    rig.raw(0, true); // the controller re-reports the held button
    rig.raw(0, false);
    rig.expect({});

    rig.raw(0, true);
    rig.setSession(2);
    rig.advance(100);
    rig.raw(0, false);
    rig.expect({});

    rig.raw(0, true); // released and pressed again: works as before
    rig.advance(ButtonHandler::LONG_PRESS_MS);
    rig.raw(0, false);
    rig.expect({{0, Event::LONG_PRESS}, {0, Event::LONG_PRESS_END}});
    rig.raw(0, true);
    rig.raw(0, false);
    rig.expect({{0, Event::CLICK}});
}

void test_link_change_drops_held_hold_to_flush() {
    auto cfg = momentary();
    cfg.clickOnPress[0] = true;
    Rig rig(cfg);
    rig.raw(0, true);
    rig.expect({{0, Event::CLICK}});
    rig.setSession(1);
    rig.raw(0, true);
    rig.raw(0, false); // the flush ended with the link, its release belongs to it
    rig.expect({});
    rig.raw(0, true);
    rig.expect({{0, Event::CLICK}});
}

void test_link_change_drops_held_back_combo_press() {
    Rig rig(latching(true));
    rig.raw(0, true);
    rig.setSession(1);
    rig.advance(1000);
    rig.raw(0, true);
    rig.raw(0, false);
    rig.expect({});
    rig.raw(0, true);
    rig.advance(ButtonHandler::COMBO_WINDOW_MS);
    rig.expect({{0, Event::PRESS}});
}

void test_link_change_drops_momentary_combo() {
    auto cfg = momentary(true);
    cfg.longPress[2] = true;
    Rig rig(cfg);
    rig.raw(0, true);
    rig.raw(1, true);
    rig.setSession(1);
    rig.advance(1000);
    rig.raw(1, false);
    rig.raw(0, false);
    rig.expect({});
    rig.raw(1, true);
    rig.raw(0, true);
    rig.advance(ButtonHandler::LONG_PRESS_MS);
    rig.expect({{2, Event::LONG_PRESS}});
}

// Turning a latching switch off still turns its function off after a link change.
void test_link_change_keeps_latching_switch_off() {
    Rig rig(latching());
    rig.raw(0, true);
    rig.expect({{0, Event::PRESS}});
    rig.setSession(1);
    rig.raw(0, true);
    rig.expect({});
    rig.raw(0, false);
    rig.raw(0, true);
    rig.expect({{0, Event::RELEASE}, {0, Event::PRESS}});
}

// The event names the link it was decided on, even when the link changes before the callback acts on it.
void test_event_carries_the_session_it_was_decided_on() {
    auto cfg = momentary();
    cfg.clickOnPress[0] = true;
    Rig rig(cfg);
    rig.setSession(1);
    rig.onEvent = [&] { rig.setSession(2); };
    rig.raw(0, true);
    TEST_ASSERT_EQUAL_UINT32(1, rig.sessions.at(0));
    rig.expect({{0, Event::CLICK}});
    rig.onEvent = nullptr;
    rig.raw(0, false); // pressed on link 1: silent
    rig.raw(0, true);
    TEST_ASSERT_EQUAL_UINT32(2, rig.sessions.at(0));
    rig.expect({{0, Event::CLICK}});
}

// GaggiMate Max reports its water button as input 2, the index of the virtual brew + steam button: a link change
// must keep the held input, not reset it like the combo.
void test_third_input_held_through_link_change() {
    Rig rig(momentary(true));
    rig.raw(2, true);
    rig.expect({{2, Event::CLICK}});
    rig.setSession(1);
    rig.raw(2, true);
    rig.advance(1000);
    rig.raw(2, false);
    rig.expect({});
    rig.raw(2, true);
    rig.expect({{2, Event::CLICK}});

    Rig latched(latching(true));
    latched.raw(2, true);
    latched.expect({{2, Event::PRESS}});
    latched.setSession(1);
    latched.raw(2, true);
    latched.expect({});
    latched.raw(2, false);
    latched.expect({{2, Event::RELEASE}});
}

// The third input and the virtual brew + steam button share an index, not a state.
void test_third_input_and_combo_keep_separate_state() {
    Rig rig(momentary(true));
    rig.raw(2, true);
    rig.expect({{2, Event::CLICK}});
    rig.raw(0, true);
    rig.raw(1, true);
    rig.expect({{2, Event::CLICK}});
    rig.raw(2, false);
    rig.expect({{2, Event::CLICK_END}});
    rig.raw(2, true); // the combo is still held, the input is free again
    rig.expect({{2, Event::CLICK}});
    rig.raw(0, false);
    rig.raw(1, false);
    rig.raw(2, false);
    rig.expect({{2, Event::CLICK_END}, {2, Event::CLICK_END}});
}

// A report received on a link that has gone since is no edge on this one; one received on a newer link than the
// handler knows of first ends the presses of the old link.
void test_edge_carries_the_link_it_was_received_on() {
    auto cfg = momentary();
    cfg.clickOnPress[0] = true;
    Rig rig(cfg);
    rig.setSession(2);
    rig.handler.onRawState(0, true, rig.now, 1);
    rig.advance(1000);
    rig.expect({});

    rig.raw(0, true);
    rig.expect({{0, Event::CLICK}});
    rig.handler.onRawState(0, false, rig.now, 3); // received on link 3 before the display saw the change
    rig.expect({});
    rig.link = 3;
    rig.raw(0, true);
    TEST_ASSERT_EQUAL_UINT32(3, rig.sessions.at(0));
    rig.expect({{0, Event::CLICK}});
}

void test_release_without_press_is_ignored() {
    Rig rig(momentary());
    rig.raw(1, false);
    rig.expect({});
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_latching_passes_edges_through_immediately);
    RUN_TEST(test_latching_combo_window_defers_press);
    RUN_TEST(test_latching_both_switches_within_window_is_third_button);
    RUN_TEST(test_second_switch_after_window_is_a_plain_press);
    RUN_TEST(test_tap_inside_window_delivers_both_edges);
    RUN_TEST(test_latching_repeated_on_is_ignored);
    RUN_TEST(test_latching_repeated_on_is_ignored_in_combo_window_and_combo);
    RUN_TEST(test_momentary_without_long_press_clicks_on_press);
    RUN_TEST(test_momentary_with_long_press_clicks_on_release);
    RUN_TEST(test_momentary_long_press_fires_after_timeout_and_suppresses_click);
    RUN_TEST(test_momentary_long_press_counts_from_physical_press_despite_combo_window);
    RUN_TEST(test_momentary_click_on_press_blocks_long_press);
    RUN_TEST(test_momentary_combo_clicks_third_button_on_release);
    RUN_TEST(test_momentary_combo_long_press);
    RUN_TEST(test_momentary_repeated_press_is_ignored);
    RUN_TEST(test_link_change_drops_long_press_and_click_on_release);
    RUN_TEST(test_link_change_drops_held_hold_to_flush);
    RUN_TEST(test_link_change_drops_held_back_combo_press);
    RUN_TEST(test_link_change_drops_momentary_combo);
    RUN_TEST(test_link_change_keeps_latching_switch_off);
    RUN_TEST(test_event_carries_the_session_it_was_decided_on);
    RUN_TEST(test_third_input_held_through_link_change);
    RUN_TEST(test_third_input_and_combo_keep_separate_state);
    RUN_TEST(test_edge_carries_the_link_it_was_received_on);
    RUN_TEST(test_release_without_press_is_ignored);
    return UNITY_END();
}
