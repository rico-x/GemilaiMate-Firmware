// The safety stop and the outputs' own background tasks and interrupts: a heater, pump, dimmer or stock board that
// decided on a write before the stop must not land it after the stop. The real Heater, DimmedPump with PsmDimmer,
// SimplePump and StockBoard run against fake hardware that records every output write in order; each case puts the stop
// into the window between deciding and writing, and checks the whole sequence.
//
// pio test -e native -f test_output_stop

// Standard headers first: the peripherals' private state is opened up below, after them.
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <numeric>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <SoftWire.h>
#include <unity.h>

// --- Arduino and ESP-IDF surface the peripherals use (the native Arduino.h stub is empty) ------------------------

static std::atomic<uint32_t> fakeMillis{100000};
// Runs once, on the next millis() call: a seam inside a task's step, between its decision and its write.
static std::function<void()> millisHook;
static uint32_t millis() {
    if (millisHook) {
        auto hook = std::move(millisHook);
        millisHook = nullptr;
        hook();
    }
    return fakeMillis.load();
}
static unsigned long micros() { return static_cast<unsigned long>(fakeMillis.load()) * 1000UL; }
static int64_t esp_timer_get_time() { return static_cast<int64_t>(fakeMillis.load()) * 1000; }
static void delay(uint32_t) {}

#define HIGH 1
#define LOW 0
#define OUTPUT 1
#define INPUT_PULLUP 5
#define FALLING 2
#define NOT_AN_INTERRUPT -1
static int digitalPinToInterrupt(int pin) { return pin; }
// The zero-cross interrupt the dimmer attaches; the tests call it from a thread standing in for the other core.
static void (*zeroCrossInterrupt)() = nullptr;
static void attachInterrupt(int, void (*isr)(), int) { zeroCrossInterrupt = isr; }
#define PI 3.14159265358979f
template <typename T, typename L, typename H> static T constrain(T value, L low, H high) {
    return value < low ? static_cast<T>(low) : (value > high ? static_cast<T>(high) : value);
}
static void pinMode(int, int) {}
static std::function<void(int pin, int level)> digitalWriteHook;
static void digitalWrite(int pin, int level) {
    if (digitalWriteHook)
        digitalWriteHook(pin, level);
}

#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
#define ESP_LOGV(...) ((void)0)

// --- The real peripherals --------------------------------------------------------------------------------------

// DimmedPump's pressure sensor: idle, no samples.
#define PRESSURESENSOR_H
#include <peripherals/PressureTiming.h>
class PressureSensor {
  public:
    bool consumeAverage() { return false; }
    float getAveragedPressure() const { return 0.0f; }
    float getSampleTime() const { return 0.01f; }
};
// Heater.h pulls the MAX31855 driver in through this header; the heater only needs TemperatureSensor.
#define MAX31855THERMOCOUPLE_H

#define private public // the tests set a heater's duty cycle and drive the stock board's poll
#include <peripherals/DimmedPump.h>
#include <peripherals/Heater.h>
#include <peripherals/SimplePump.h>
#include <stockboard/StockBoard.h>
#undef private

#include "Autotune/Autotune.cpp"
#include "PressureController/PressureController.cpp"
#include "SimpleKalmanFilter/SimpleKalmanFilter.cpp"
#include "SimplePID/SimplePID.cpp"
#include <peripherals/DimmedPump.cpp>
#include <peripherals/Heater.cpp>
#include <peripherals/HeaterCoordinator.cpp>
#include <peripherals/PsmDimmer.cpp>
#include <peripherals/SimplePump.cpp>
#include <stockboard/StockBoard.cpp>

// The base classes declare these without a body; the firmware never calls them.
float TemperatureSensor::read() { return 0.0f; }
bool TemperatureSensor::isErrorState() { return true; }
void TemperatureSensor::setup() {}
void Pump::setup() {}
void Pump::loop() {}
void Pump::setPower(float) {}
float *Pump::getPumpPowerPtr() { return nullptr; }

// --- Helpers ---------------------------------------------------------------------------------------------------

namespace {
// Output writes and test markers, in the order they happen, from whichever thread.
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
        for (const auto &event : events)
            out += (out.empty() ? "" : " ") + event;
        return out;
    }
};

struct Flag {
    std::atomic<bool> set{false};
    void raise() { set = true; }
    void wait() {
        while (!set.load())
            std::this_thread::yield();
    }
};

void slowWrite() { std::this_thread::sleep_for(std::chrono::milliseconds(40)); }

class WarmSensor : public TemperatureSensor {
  public:
    float read() override { return 80.0f; }
    bool isErrorState() override { return false; }
    void setup() override {}
};
} // namespace

void setUp() {
    millisHook = nullptr;
    digitalWriteHook = nullptr;
    nativeSemaphoreTakeHook = nullptr;
    nativeSoftWireFrames = nullptr;
}
void tearDown() {}

// --- Heater ----------------------------------------------------------------------------------------------------

// The heater task has passed its setpoint check with a full duty cycle when the fault handler stops the heater. Its
// write that follows must be off.
static void test_heater_stop_between_the_task_decision_and_its_write() {
    Journal journal;
    WarmSensor sensor;
    Heater heater(&sensor, 5, [] {}, [](float, float, float, float) {});
    heater.setOutput([&](bool on) { journal.add(on ? "heater:on" : "heater:off"); });
    heater.setSetpoint(93.0f);
    heater.output = TUNER_OUTPUT_SPAN; // the PID asks for full power
    millisHook = [&] {                 // inside the task step, after the setpoint check
        journal.add("stop");
        heater.stop();
    };
    heater.loop();
    TEST_ASSERT_EQUAL_STRING("stop heater:off heater:off", journal.joined().c_str());
}

// The heater task is writing on (a slow output) when the fault handler stops the heater from another task. The stop
// waits for that write and is the last one.
static void test_heater_stop_during_the_task_write_comes_last() {
    Journal journal;
    WarmSensor sensor;
    Heater heater(&sensor, 5, [] {}, [](float, float, float, float) {});
    Flag writing;
    heater.setOutput([&](bool on) {
        if (on) {
            writing.raise();
            slowWrite();
        }
        journal.add(on ? "heater:on" : "heater:off");
    });
    heater.setSetpoint(93.0f);
    heater.output = TUNER_OUTPUT_SPAN;
    std::thread task([&] { heater.loop(); });
    writing.wait();
    journal.add("stop");
    heater.stop();
    task.join();
    TEST_ASSERT_EQUAL_STRING("stop heater:on heater:off", journal.joined().c_str());
    heater.loop(); // and the task's next step stays off
    TEST_ASSERT_EQUAL_STRING("stop heater:on heater:off heater:off", journal.joined().c_str());
}

// --- Pumps -----------------------------------------------------------------------------------------------------

// The pump task is writing 75 % to the modulator when the fault handler sets the pump to 0 from another task. The
// 0 waits for that write and is the last one.
static void test_dimmed_pump_stop_during_the_task_write_comes_last() {
    Journal journal;
    PressureSensor sensor;
    Flag writing;
    std::atomic<bool> slow{false};
    DimmedPump pump(
        [&](int power) {
            if (power > 0 && slow.load()) {
                writing.raise();
                slowWrite();
            }
            journal.add("pump:" + std::to_string(power));
        },
        &sensor, PressureControlRate::Hz50);
    pump.setPower(75.0f);
    slow = true;
    std::thread task([&] { pump.loop(); });
    writing.wait();
    journal.add("stop");
    pump.setPower(0.0f);
    task.join();
    pump.loop(); // the next control step computes from the stopped pump
    TEST_ASSERT_EQUAL_STRING("pump:0 pump:75 stop pump:75 pump:0 pump:0", journal.joined().c_str());
}

// A pressure profile: the control step has computed power from the target when the pump is stopped. Nothing but 0
// follows the stop.
static void test_dimmed_pump_pressure_step_and_stop() {
    Journal journal;
    PressureSensor sensor;
    Flag writing;
    std::atomic<bool> slow{false};
    DimmedPump pump(
        [&](int power) {
            if (power > 0 && slow.load()) {
                writing.raise();
                slowWrite();
            }
            journal.add(power > 0 ? "pump:on" : "pump:0");
        },
        &sensor, PressureControlRate::Hz50);
    pump.setBinaryMode(true); // full power while a target is set
    pump.setPressureTarget(9.0f, 0.0f);
    slow = true;
    std::thread task([&] { pump.loop(); });
    writing.wait();
    journal.add("stop");
    pump.setPower(0.0f);
    task.join();
    pump.loop();
    TEST_ASSERT_EQUAL_STRING("pump:0 stop pump:on pump:0 pump:0", journal.joined().c_str());
}

// --- Zero-cross dimmer (DimmedPump on its SSR pin) -------------------------------------------------------------

constexpr int SSR_PIN = 9;
constexpr int ZC_PIN = 10;

// One mains zero crossing, past the dimmer's 4 ms bounce filter.
static void zeroCross() {
    fakeMillis += 10;
    zeroCrossInterrupt();
}

// The zero-cross interrupt has decided to fire the SSR and is writing HIGH when the fault handler sets the pump to 0
// on the other core. The stop waits for that write and drives the pin LOW itself, without waiting for a crossing.
static void test_dimmer_interrupt_and_stop_never_leave_the_ssr_on() {
    Journal journal;
    PressureSensor sensor;
    Flag writing;
    std::atomic<bool> slow{false};
    digitalWriteHook = [&](int pin, int level) {
        if (pin != SSR_PIN)
            return;
        if (level == HIGH && slow.load()) {
            writing.raise();
            slowWrite();
        }
        journal.add(level == HIGH ? "ssr:HIGH" : "ssr:LOW");
    };
    DimmedPump pump(SSR_PIN, ZC_PIN, &sensor, PressureControlRate::Hz50);
    TEST_ASSERT_NOT_NULL(zeroCrossInterrupt);
    pump.setPower(100.0f);
    zeroCross();
    slow = true;
    std::thread interrupt(zeroCross);
    writing.wait();
    journal.add("stop");
    pump.setPower(0.0f);
    journal.add("stopped");
    interrupt.join();
    slow = false;
    zeroCross(); // and the next crossing stays off
    TEST_ASSERT_EQUAL_STRING("ssr:LOW ssr:LOW ssr:HIGH stop ssr:HIGH ssr:LOW stopped ssr:LOW", journal.joined().c_str());
}

// Between crossings with the SSR on, a stop drives it off at once.
static void test_dimmer_stop_switches_off_before_the_next_crossing() {
    Journal journal;
    PressureSensor sensor;
    digitalWriteHook = [&](int pin, int level) {
        if (pin == SSR_PIN)
            journal.add(level == HIGH ? "ssr:HIGH" : "ssr:LOW");
    };
    DimmedPump pump(SSR_PIN, ZC_PIN, &sensor, PressureControlRate::Hz50);
    pump.setPower(100.0f);
    zeroCross();
    journal.add("stop");
    pump.setPower(0.0f);
    journal.add("stopped");
    TEST_ASSERT_EQUAL_STRING("ssr:LOW ssr:LOW ssr:HIGH stop ssr:LOW stopped", journal.joined().c_str());
}

// The modulation is the PSM library's: half power fires every second crossing, a quarter every fourth, bounces inside
// 4 ms are ignored, and a divider of 2 acts on every second crossing.
static void test_dimmer_modulation_matches_the_psm_library() {
    std::string pin;
    digitalWriteHook = [&](int p, int level) {
        if (p == SSR_PIN)
            pin += level == HIGH ? '1' : '0';
    };
    PsmDimmer dimmer(ZC_PIN, SSR_PIN, 100, FALLING, 1, 4);
    pin.clear();
    dimmer.set(50);
    for (int i = 0; i < 6; i++)
        zeroCross();
    TEST_ASSERT_EQUAL_STRING("010101", pin.c_str());
    pin.clear();
    dimmer.set(25);
    for (int i = 0; i < 8; i++)
        zeroCross();
    TEST_ASSERT_EQUAL_STRING("00010001", pin.c_str()); // the accumulator runs 25, 50, 75, 100: fire
    pin.clear();
    fakeMillis += 1;
    zeroCrossInterrupt(); // 1 ms after the last crossing: a bounce
    TEST_ASSERT_EQUAL_STRING("", pin.c_str());
    dimmer.set(100);
    dimmer.setDivider(2);
    for (int i = 0; i < 4; i++)
        zeroCross();
    TEST_ASSERT_EQUAL_STRING("11", pin.c_str());
}

static void test_simple_pump_stop_during_the_task_write_comes_last() {
    Journal journal;
    Flag writing;
    std::atomic<bool> slow{false};
    digitalWriteHook = [&](int pin, int level) {
        if (pin != 7)
            return;
        if (level == HIGH && slow.load()) {
            writing.raise();
            slowWrite();
        }
        journal.add(level == HIGH ? "pump:on" : "pump:off");
    };
    SimplePump pump(7, HIGH);
    pump.setPower(100.0f);
    slow = true;
    std::thread task([&] { pump.loop(); });
    writing.wait();
    journal.add("stop");
    pump.setPower(0.0f);
    task.join();
    slow = false;
    pump.loop();
    TEST_ASSERT_EQUAL_STRING("pump:on stop pump:on pump:off pump:off", journal.joined().c_str());
}

// --- Stock board -----------------------------------------------------------------------------------------------

static std::string frameName(const std::vector<uint8_t> &frame) {
    using namespace gm_stockboard;
    if (frame.size() == 2 && frame[1] == reg::switches)
        return ""; // the status read
    const auto safe = encodeSafeState();
    if (frame.size() == safe.size() + 1 && std::equal(safe.begin(), safe.end(), frame.begin() + 1))
        return "board:safe";
    return frame.size() > 5 && frame[5] != 0 ? "board:coffee-on" : "board:coffee-off";
}

// The poll task is about to take the bus to send a command with the coffee heater on when the fault handler stops
// the board. The command that follows the safe state must be built from the stopped outputs.
static void test_stock_board_stop_before_the_poll_takes_the_bus() {
    Journal journal;
    nativeSoftWireFrames = [&](const std::vector<uint8_t> &frame) {
        const auto name = frameName(frame);
        if (!name.empty())
            journal.add(name);
    };
    StockBoard board(1, 2);
    board.setHeater(StockBoard::Channel::Coffee, true);
    nativeSemaphoreTakeHook = [&] { // the poll's take: the stop runs first
        journal.add("stop");
        board.stop();
    };
    board.poll();
    TEST_ASSERT_EQUAL_STRING("stop board:safe board:coffee-off", journal.joined().c_str());
}

// The poll task is sending a command with the coffee heater on when the board is stopped from another task: the safe
// state goes out after it, and the next poll stays off.
static void test_stock_board_stop_during_the_poll_comes_last() {
    Journal journal;
    Flag sending;
    std::atomic<bool> slow{true};
    nativeSoftWireFrames = [&](const std::vector<uint8_t> &frame) {
        const auto name = frameName(frame);
        if (name == "board:coffee-on" && slow.load()) {
            sending.raise();
            slowWrite();
        }
        if (!name.empty())
            journal.add(name);
    };
    StockBoard board(1, 2);
    board.setHeater(StockBoard::Channel::Coffee, true);
    std::thread poll([&] { board.poll(); });
    sending.wait();
    journal.add("stop");
    board.stop();
    poll.join();
    board.poll();
    TEST_ASSERT_EQUAL_STRING("stop board:coffee-on board:safe board:coffee-off", journal.joined().c_str());
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_heater_stop_between_the_task_decision_and_its_write);
    RUN_TEST(test_heater_stop_during_the_task_write_comes_last);
    RUN_TEST(test_dimmed_pump_stop_during_the_task_write_comes_last);
    RUN_TEST(test_dimmed_pump_pressure_step_and_stop);
    RUN_TEST(test_dimmer_interrupt_and_stop_never_leave_the_ssr_on);
    RUN_TEST(test_dimmer_stop_switches_off_before_the_next_crossing);
    RUN_TEST(test_dimmer_modulation_matches_the_psm_library);
    RUN_TEST(test_simple_pump_stop_during_the_task_write_comes_last);
    RUN_TEST(test_stock_board_stop_before_the_poll_takes_the_bus);
    RUN_TEST(test_stock_board_stop_during_the_poll_comes_last);
    return UNITY_END();
}
