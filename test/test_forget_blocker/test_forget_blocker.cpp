// ForgetBlocker.h: the paired controller is only forgotten while nothing on the machine needs the link.
#include <display/core/ForgetBlocker.h>
#include <unity.h>

void setUp() {}
void tearDown() {}

namespace {
struct State {
    bool updating = false, autotuning = false, process = false, steam = false;
    ForgetBlocker blocker() const { return findForgetBlocker(updating, autotuning, process, steam); }
};
} // namespace

void test_idle_machine_may_forget() { TEST_ASSERT_TRUE(State{}.blocker() == ForgetBlocker::None); }

void test_each_activity_blocks_with_its_own_key() {
    State updating, autotuning, process, steam;
    updating.updating = true;
    autotuning.autotuning = true;
    process.process = true;
    steam.steam = true;
    TEST_ASSERT_EQUAL_STRING("updating", forgetBlockerKey(updating.blocker()));
    TEST_ASSERT_EQUAL_STRING("autotuning", forgetBlockerKey(autotuning.blocker()));
    TEST_ASSERT_EQUAL_STRING("process", forgetBlockerKey(process.blocker()));
    TEST_ASSERT_EQUAL_STRING("steam", forgetBlockerKey(steam.blocker()));
}

// Mode steam with the pump running: the user has to stop it first, then leave the mode.
void test_running_process_is_named_before_the_mode() {
    State s;
    s.process = s.steam = true;
    TEST_ASSERT_TRUE(s.blocker() == ForgetBlocker::Process);
}

void test_update_is_named_before_everything_else() {
    State s;
    s.updating = s.autotuning = s.process = s.steam = true;
    TEST_ASSERT_TRUE(s.blocker() == ForgetBlocker::Updating);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_idle_machine_may_forget);
    RUN_TEST(test_each_activity_blocks_with_its_own_key);
    RUN_TEST(test_running_process_is_named_before_the_mode);
    RUN_TEST(test_update_is_named_before_everything_else);
    return UNITY_END();
}
