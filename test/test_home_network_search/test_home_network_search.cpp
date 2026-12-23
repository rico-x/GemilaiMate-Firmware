// HomeNetworkSearch.h: how often the device looks for the home network from its own access point.
#include <display/core/HomeNetworkSearch.h>
#include <unity.h>

void setUp() {}
void tearDown() {}

namespace {
constexpr unsigned long STEP = 1000;

// Runs until the next attempt and returns how long it took.
unsigned long untilAttempt(HomeNetworkSearch &search, unsigned long &now, bool refused) {
    const unsigned long start = now;
    do {
        now += STEP;
    } while (!search.next(now, false, refused) && now - start < 10 * HomeNetworkSearch::MAX_INTERVAL_MS);
    return now - start;
}
} // namespace

void test_first_attempt_waits_for_the_interval() {
    HomeNetworkSearch search(5000);
    TEST_ASSERT_FALSE(search.next(5000, false, false));
    TEST_ASSERT_FALSE(search.next(5000 + HomeNetworkSearch::INTERVAL_MS - 1, false, false));
    TEST_ASSERT_TRUE(search.next(5000 + HomeNetworkSearch::INTERVAL_MS, false, false));
}

void test_missing_network_is_looked_for_at_a_steady_pace() {
    unsigned long now = 0;
    HomeNetworkSearch search(now);
    for (int i = 0; i < 20; i++)
        TEST_ASSERT_EQUAL_UINT32(HomeNetworkSearch::INTERVAL_MS, untilAttempt(search, now, false));
}

void test_refused_attempts_become_rarer_up_to_the_limit() {
    unsigned long now = 0;
    HomeNetworkSearch search(now);
    // Before the first attempt there is no result to judge, whatever the Wi-Fi status says.
    const unsigned long expected[] = {30000, 30000, 60000, 120000, 240000, 300000, 300000};
    for (const unsigned long interval : expected)
        TEST_ASSERT_EQUAL_UINT32(interval, untilAttempt(search, now, true));
    // The router is gone again: back to the steady pace after the pending wait.
    untilAttempt(search, now, false);
    TEST_ASSERT_EQUAL_UINT32(HomeNetworkSearch::INTERVAL_MS, untilAttempt(search, now, false));
}

void test_busy_turn_is_skipped_for_a_whole_interval() {
    HomeNetworkSearch search(0);
    unsigned long now = HomeNetworkSearch::INTERVAL_MS;
    TEST_ASSERT_FALSE(search.next(now, true, false));
    TEST_ASSERT_FALSE(search.next(now + STEP, false, false)); // the phone has just left
    TEST_ASSERT_TRUE(search.next(now + HomeNetworkSearch::INTERVAL_MS, false, false));
}

void test_clock_rollover() {
    const unsigned long start = static_cast<unsigned long>(-1) - 10000;
    HomeNetworkSearch search(start);
    TEST_ASSERT_FALSE(search.next(start + 20000, false, false));
    TEST_ASSERT_TRUE(search.next(start + HomeNetworkSearch::INTERVAL_MS, false, false));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_first_attempt_waits_for_the_interval);
    RUN_TEST(test_missing_network_is_looked_for_at_a_steady_pace);
    RUN_TEST(test_refused_attempts_become_rarer_up_to_the_limit);
    RUN_TEST(test_busy_turn_is_skipped_for_a_whole_interval);
    RUN_TEST(test_clock_rollover);
    return UNITY_END();
}
