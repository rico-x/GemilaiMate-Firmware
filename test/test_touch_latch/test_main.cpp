// TouchLatch.h: every contact the touch reader saw reaches LVGL as a press followed by a release, even a tap that
// began and ended between two LVGL polls; I2C errors still cancel the gesture.
#include <display/drivers/common/TouchLatch.h>
#include <display/drivers/common/TouchSample.h>
#include <unity.h>

using gm_display::TouchLatch;
using gm_display::TouchSample;
using gm_display::TouchState;

namespace {

struct Reader {
    TouchState state;
    void down(int16_t x, int16_t y, uint32_t ms = 100) {
        if (!state.down) {
            ++state.contacts;
            state.contactMs = ms;
        }
        state.down = true;
        state.ok = true;
        state.x = x;
        state.y = y;
    }
    void up() {
        state.down = false;
        state.ok = true;
    }
    void fail() { state.ok = false; }
};

struct Poll {
    TouchSample sample;
    int16_t x, y;
    uint32_t contactMs;
};

Poll poll(TouchLatch &latch, const Reader &reader) {
    Poll p{TouchSample::Idle, -1, -1, 0};
    p.sample = latch.take(reader.state, p.x, p.y, p.contactMs);
    return p;
}

void assertSample(TouchSample expected, TouchSample actual) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(expected), static_cast<int>(actual));
}

} // namespace

void test_idle_is_a_confirmed_release() {
    TouchLatch latch;
    Reader reader;
    reader.up();
    assertSample(TouchSample::Released, poll(latch, reader).sample);
    assertSample(TouchSample::Released, poll(latch, reader).sample);
}

void test_tap_between_polls_is_delivered_once() {
    TouchLatch latch;
    Reader reader;
    reader.up();
    poll(latch, reader);
    reader.down(120, 200, 1234);
    reader.up(); // lifted before LVGL looked
    const Poll press = poll(latch, reader);
    assertSample(TouchSample::Pressed, press.sample);
    TEST_ASSERT_EQUAL_INT16(120, press.x);
    TEST_ASSERT_EQUAL_INT16(200, press.y);
    TEST_ASSERT_EQUAL_UINT32(1234, press.contactMs);
    assertSample(TouchSample::Released, poll(latch, reader).sample);
    assertSample(TouchSample::Released, poll(latch, reader).sample);
    TEST_ASSERT_EQUAL_UINT32(1, latch.shortTaps);
    TEST_ASSERT_EQUAL_UINT32(0, latch.missed);
}

void test_hold_and_drag_follow_the_finger() {
    TouchLatch latch;
    Reader reader;
    reader.down(10, 10);
    Poll p = poll(latch, reader);
    assertSample(TouchSample::Pressed, p.sample);
    reader.down(30, 40);
    p = poll(latch, reader);
    assertSample(TouchSample::Pressed, p.sample);
    TEST_ASSERT_EQUAL_INT16(30, p.x);
    TEST_ASSERT_EQUAL_UINT32(0, p.contactMs); // only a new contact carries its start
    reader.up();
    assertSample(TouchSample::Released, poll(latch, reader).sample);
    TEST_ASSERT_EQUAL_UINT32(0, latch.shortTaps);
}

void test_second_tap_during_a_reported_press_releases_first() {
    TouchLatch latch;
    Reader reader;
    reader.down(10, 10);
    assertSample(TouchSample::Pressed, poll(latch, reader).sample);
    reader.up();
    reader.down(50, 60); // lifted and touched again between two polls
    assertSample(TouchSample::Released, poll(latch, reader).sample);
    const Poll second = poll(latch, reader);
    assertSample(TouchSample::Pressed, second.sample);
    TEST_ASSERT_EQUAL_INT16(50, second.x);
    reader.up();
    assertSample(TouchSample::Released, poll(latch, reader).sample);
    TEST_ASSERT_EQUAL_UINT32(0, latch.missed);
}

void test_taps_hidden_behind_another_are_counted_as_missed() {
    TouchLatch latch;
    Reader reader;
    reader.up();
    poll(latch, reader);
    for (int i = 0; i < 3; ++i) { // three taps within one poll gap
        reader.down(10, 10);
        reader.up();
    }
    assertSample(TouchSample::Pressed, poll(latch, reader).sample);
    assertSample(TouchSample::Released, poll(latch, reader).sample);
    TEST_ASSERT_EQUAL_UINT32(1, latch.shortTaps);
    TEST_ASSERT_EQUAL_UINT32(2, latch.missed);
}

void test_failed_read_cancels_until_confirmed_state() {
    TouchLatch latch;
    Reader reader;
    reader.down(10, 10);
    assertSample(TouchSample::Pressed, poll(latch, reader).sample);
    reader.fail();
    assertSample(TouchSample::Cancel, poll(latch, reader).sample);
    assertSample(TouchSample::Cancel, poll(latch, reader).sample);
    reader.down(12, 12); // same contact, the bus answers again
    assertSample(TouchSample::Pressed, poll(latch, reader).sample);
    reader.up();
    assertSample(TouchSample::Released, poll(latch, reader).sample);
}

void test_cancelled_contact_is_not_replayed_after_errors() {
    TouchLatch latch;
    Reader reader;
    reader.up();
    poll(latch, reader);
    reader.down(10, 10);
    reader.up();
    reader.fail(); // the tap happened, then the bus failed before LVGL looked
    assertSample(TouchSample::Cancel, poll(latch, reader).sample);
    reader.up();
    assertSample(TouchSample::Released, poll(latch, reader).sample);
    TEST_ASSERT_EQUAL_UINT32(0, latch.shortTaps);
}

void test_guard_still_requires_release_after_cancel() {
    // The latch feeds TouchGuard as the reader did: a cancel blocks until a confirmed release.
    TouchLatch latch;
    gm_display::TouchGuard guard;
    Reader reader;
    reader.up();
    assertSample(TouchSample::Released, guard.filter(poll(latch, reader).sample, true));
    reader.down(10, 10);
    assertSample(TouchSample::Pressed, guard.filter(poll(latch, reader).sample, true));
    reader.fail();
    assertSample(TouchSample::Cancel, guard.filter(poll(latch, reader).sample, true));
    reader.down(10, 10);
    assertSample(TouchSample::Cancel, guard.filter(poll(latch, reader).sample, true));
    reader.up();
    assertSample(TouchSample::Released, guard.filter(poll(latch, reader).sample, true));
    reader.down(20, 20);
    reader.up();
    assertSample(TouchSample::Pressed, guard.filter(poll(latch, reader).sample, true));
}

void setUp() {}
void tearDown() {}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_idle_is_a_confirmed_release);
    RUN_TEST(test_tap_between_polls_is_delivered_once);
    RUN_TEST(test_hold_and_drag_follow_the_finger);
    RUN_TEST(test_second_tap_during_a_reported_press_releases_first);
    RUN_TEST(test_taps_hidden_behind_another_are_counted_as_missed);
    RUN_TEST(test_failed_read_cancels_until_confirmed_state);
    RUN_TEST(test_cancelled_contact_is_not_replayed_after_errors);
    RUN_TEST(test_guard_still_requires_release_after_cancel);
    return UNITY_END();
}
