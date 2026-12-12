// Unit tests: register protocol of the Gemilai 3007 stock board (CRM3007L.FW I2C slave).
// Host-side, no ESP32/Arduino runtime -- pio test -e native -f test_stock_board_protocol.

#include <stockboard/SteamFeed.h>
#include <stockboard/StockBoardProtocol.h>
#include <unity.h>

#include <cmath>

using namespace gm_stockboard;

void setUp() {}
void tearDown() {}

static void test_status_decodes_switches_and_temperatures() {
    // S1 and the steam knob, 93.5 C in the boiler, 141.2 C in the thermoblock, counter 0x2A.
    const uint8_t buffer[statusLength] = {switchBit::s1 | switchBit::steamKnob, 0xA7, 0x03, 0x84, 0x05, 0, 0x2A, 0};
    const auto status = decodeStatus(buffer, sizeof(buffer));
    TEST_ASSERT_TRUE(status.has_value());
    TEST_ASSERT_FALSE(status->power);
    TEST_ASSERT_TRUE(status->s1);
    TEST_ASSERT_FALSE(status->s2);
    TEST_ASSERT_TRUE(status->steamKnob);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 93.5f, status->coffeeTemp);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 141.2f, status->steamTemp);
    TEST_ASSERT_EQUAL_UINT8(protocolV1, status->protocol);
    TEST_ASSERT_EQUAL_UINT8(0x2A, status->psmCounter);
}

static void test_status_reports_sensor_faults_as_nan() {
    const uint8_t buffer[statusLength] = {0, 0xFF, 0xFF, 0x10, 0x04, 0, 0, 0};
    const auto status = decodeStatus(buffer, sizeof(buffer));
    TEST_ASSERT_TRUE(status.has_value());
    TEST_ASSERT_FALSE(status->coffeeSensorOk());
    TEST_ASSERT_TRUE(status->steamSensorOk());
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 104.0f, status->steamTemp);
}

static void test_status_rejects_short_reads() {
    const uint8_t buffer[statusLength - 1] = {};
    TEST_ASSERT_FALSE(decodeStatus(buffer, sizeof(buffer)).has_value());
    TEST_ASSERT_FALSE(decodeStatus(nullptr, statusLength).has_value());
}

static void test_fault_flags_count_only_from_v2() {
    // A v1 board never writes 0x07; whatever sits there is not a fault report.
    const uint8_t v1[statusLength] = {0, 0, 0, 0, 0, protocolV1, 0, 0xFF};
    TEST_ASSERT_EQUAL_UINT8(0, decodeStatus(v1, sizeof(v1))->faults);
    const uint8_t v2[statusLength] = {0, 0, 0, 0, 0, protocolV2, 0, faultBit::linkTimeout | faultBit::steamCutoff};
    const auto status = decodeStatus(v2, sizeof(v2));
    TEST_ASSERT_EQUAL_UINT8(protocolV2, status->protocol);
    TEST_ASSERT_EQUAL_UINT8(faultBit::linkTimeout | faultBit::steamCutoff, status->faults);
}

static void test_detection_rejects_idle_lines() {
    const uint8_t zeros[statusLength] = {};
    const uint8_t ones[statusLength] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    TEST_ASSERT_FALSE(plausibleStatus(zeros, sizeof(zeros)));
    TEST_ASSERT_FALSE(plausibleStatus(ones, sizeof(ones)));
}

static void test_detection_accepts_a_live_board() {
    // 23.4 C and 24.1 C at room temperature, steam knob open, v1 firmware.
    const uint8_t cold[statusLength] = {switchBit::steamKnob, 0xEA, 0x00, 0xF1, 0x00, 0, 0x11, 0};
    TEST_ASSERT_TRUE(plausibleStatus(cold, sizeof(cold)));
    // A faulty steam NTC still identifies the board.
    const uint8_t oneSensor[statusLength] = {0, 0xEA, 0x00, 0xFF, 0xFF, protocolV2, 0, faultBit::steamSensor};
    TEST_ASSERT_TRUE(plausibleStatus(oneSensor, sizeof(oneSensor)));
}

static void test_detection_rejects_impossible_switches_and_versions() {
    const uint8_t twoButtons[statusLength] = {switchBit::s1 | switchBit::s2, 0xEA, 0x00, 0xF1, 0x00, 0, 0, 0};
    const uint8_t strayBit[statusLength] = {0x01, 0xEA, 0x00, 0xF1, 0x00, 0, 0, 0};
    const uint8_t unknownVersion[statusLength] = {0, 0xEA, 0x00, 0xF1, 0x00, 7, 0, 0};
    const uint8_t noSensors[statusLength] = {0, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0};
    TEST_ASSERT_FALSE(plausibleStatus(twoButtons, sizeof(twoButtons)));
    TEST_ASSERT_FALSE(plausibleStatus(strayBit, sizeof(strayBit)));
    TEST_ASSERT_FALSE(plausibleStatus(unknownVersion, sizeof(unknownVersion)));
    TEST_ASSERT_FALSE(plausibleStatus(noSensors, sizeof(noSensors)));
}

static void test_percent_maps_to_board_power() {
    TEST_ASSERT_EQUAL_UINT8(0, percentToPower(0.0f));
    TEST_ASSERT_EQUAL_UINT8(0, percentToPower(-5.0f));
    TEST_ASSERT_EQUAL_UINT8(0, percentToPower(NAN));
    TEST_ASSERT_EQUAL_UINT8(64, percentToPower(50.0f));
    TEST_ASSERT_EQUAL_UINT8(1, percentToPower(0.5f));
    TEST_ASSERT_EQUAL_UINT8(powerMax, percentToPower(100.0f));
    TEST_ASSERT_EQUAL_UINT8(powerMax, percentToPower(250.0f));
}

static void test_counter_delta_wraps() {
    TEST_ASSERT_EQUAL_UINT8(5, counterDelta(10, 15));
    TEST_ASSERT_EQUAL_UINT8(6, counterDelta(250, 0));
    TEST_ASSERT_EQUAL_UINT8(0, counterDelta(7, 7));
}

static void test_command_maps_outputs_to_registers() {
    Command command;
    command.brewValve = true;
    command.pumpPercent = 100.0f;
    command.coffeePercent = 25.0f;
    command.leds = 0x15; // only bits 0..3 belong to the LEDs
    command.resetPsmCounter = true;
    const auto frame = encodeCommand(command);
    TEST_ASSERT_EQUAL_UINT8(reg::controls, frame[0]);
    TEST_ASSERT_EQUAL_UINT8(0x05 | controlPsmReset, frame[1]);
    TEST_ASSERT_EQUAL_UINT8(valveBit::k1ThreeWay | valveBit::k3Coffee, frame[2]);
    TEST_ASSERT_EQUAL_UINT8(powerMax, frame[3]);
    TEST_ASSERT_EQUAL_UINT8(32, frame[4]);
    TEST_ASSERT_EQUAL_UINT8(0, frame[5]);
    TEST_ASSERT_EQUAL_UINT8(0, frame[6]); // coffee setpoint stays 0: the board applies the controller's power
}

static void test_steam_feed_uses_its_own_valve() {
    Command command;
    command.steamFeed = true;
    command.steamPercent = 100.0f;
    const auto frame = encodeCommand(command);
    TEST_ASSERT_EQUAL_UINT8(valveBit::k2Steam, frame[2]);
    TEST_ASSERT_EQUAL_UINT8(powerMax, frame[5]);

    ValveMap swapped;
    swapped.brew = valveBit::k1ThreeWay;
    swapped.steamFeed = valveBit::k2Steam | valveBit::k3Coffee;
    command.brewValve = true;
    TEST_ASSERT_EQUAL_UINT8(valveBit::k1ThreeWay | valveBit::k2Steam | valveBit::k3Coffee,
                            encodeCommand(command, swapped)[2]);
}

static void test_safe_state_turns_everything_off() {
    const auto frame = encodeSafeState();
    TEST_ASSERT_EQUAL_UINT8(reg::controls, frame[0]);
    for (size_t i = 1; i < frame.size(); i++)
        TEST_ASSERT_EQUAL_UINT8(0, frame[i]);
}

static void test_gains_use_board_scale() {
    // The CRM3007L.FW example: [7.7, 0.008, 555] is sent as [77, 8, 555].
    const auto frame = encodeGains(7.7f, 0.008f, 555.0f);
    TEST_ASSERT_EQUAL_UINT8(reg::pidKp, frame[0]);
    TEST_ASSERT_EQUAL_UINT8(77, frame[1]);
    TEST_ASSERT_EQUAL_UINT8(0, frame[2]);
    TEST_ASSERT_EQUAL_UINT8(8, frame[3]);
    TEST_ASSERT_EQUAL_UINT8(0, frame[4]);
    TEST_ASSERT_EQUAL_UINT8(0x2B, frame[5]);
    TEST_ASSERT_EQUAL_UINT8(0x02, frame[6]);

    const auto clamped = encodeGains(-1.0f, 1000.0f, NAN);
    TEST_ASSERT_EQUAL_UINT8(0, clamped[1]);
    TEST_ASSERT_EQUAL_UINT8(0xFF, clamped[3]);
    TEST_ASSERT_EQUAL_UINT8(0xFF, clamped[4]);
    TEST_ASSERT_EQUAL_UINT8(0, clamped[5]);
}

static void test_link_monitor_needs_fresh_status() {
    LinkMonitor link;
    TEST_ASSERT_FALSE(link.healthy(0)); // nothing heard yet
    link.onTransfer(true, 1000);
    TEST_ASSERT_TRUE(link.healthy(1000 + LinkMonitor::timeoutMs));
    TEST_ASSERT_FALSE(link.healthy(1001 + LinkMonitor::timeoutMs));
}

static void test_link_monitor_trips_on_failed_transfers() {
    LinkMonitor link;
    link.onTransfer(true, 0);
    for (uint8_t i = 1; i < LinkMonitor::maxFailures; i++)
        link.onTransfer(false, i);
    TEST_ASSERT_TRUE(link.healthy(LinkMonitor::maxFailures));
    link.onTransfer(false, LinkMonitor::maxFailures);
    TEST_ASSERT_FALSE(link.healthy(LinkMonitor::maxFailures));
    link.onTransfer(true, 100);
    TEST_ASSERT_TRUE(link.healthy(100));
}

static void test_link_monitor_survives_millis_rollover() {
    LinkMonitor link;
    link.onTransfer(true, 0xFFFFFF00u);
    TEST_ASSERT_TRUE(link.healthy(0x00000010u));
    TEST_ASSERT_FALSE(link.healthy(0xFFFFFF00u + LinkMonitor::timeoutMs + 1));
}

static void test_steam_feed_waits_for_a_hot_block() {
    SteamFeed feed;
    const SteamFeedConfig config;
    TEST_ASSERT_FALSE(feed.update(true, 140.0f, 120.0f, false, config)); // cold block: no feed yet
    TEST_ASSERT_TRUE(feed.update(true, 140.0f, 135.0f, false, config));
    TEST_ASSERT_TRUE(feed.update(true, 140.0f, 126.0f, false, config)); // within the hysteresis band
    TEST_ASSERT_FALSE(feed.update(true, 140.0f, 124.0f, false, config));
    TEST_ASSERT_FALSE(feed.update(true, 140.0f, 130.0f, false, config)); // waits for the start threshold again
    TEST_ASSERT_TRUE(feed.update(true, 140.0f, 136.0f, false, config));
}

static void test_steam_feed_stops_on_knob_brew_and_faults() {
    SteamFeed feed;
    const SteamFeedConfig config;
    TEST_ASSERT_TRUE(feed.update(true, 140.0f, 140.0f, false, config));
    TEST_ASSERT_FALSE(feed.update(false, 140.0f, 140.0f, false, config)); // knob closed
    TEST_ASSERT_TRUE(feed.update(true, 140.0f, 140.0f, false, config));
    TEST_ASSERT_FALSE(feed.update(true, 140.0f, 140.0f, true, config)); // a brew takes the pump
    TEST_ASSERT_TRUE(feed.update(true, 140.0f, 140.0f, false, config));
    TEST_ASSERT_FALSE(feed.update(true, 140.0f, NAN, false, config)); // sensor fault
    TEST_ASSERT_FALSE(feed.update(true, 0.0f, 140.0f, false, config)); // steam heater off
    TEST_ASSERT_FALSE(feed.active());
}

static void test_load_control_needs_v2() {
    TEST_ASSERT_FALSE(supportsLoadControl(protocolV1)); // keeps its last command when I2C stops
    TEST_ASSERT_TRUE(supportsLoadControl(protocolV2));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_steam_feed_waits_for_a_hot_block);
    RUN_TEST(test_steam_feed_stops_on_knob_brew_and_faults);
    RUN_TEST(test_status_decodes_switches_and_temperatures);
    RUN_TEST(test_status_reports_sensor_faults_as_nan);
    RUN_TEST(test_status_rejects_short_reads);
    RUN_TEST(test_fault_flags_count_only_from_v2);
    RUN_TEST(test_detection_rejects_idle_lines);
    RUN_TEST(test_detection_accepts_a_live_board);
    RUN_TEST(test_detection_rejects_impossible_switches_and_versions);
    RUN_TEST(test_percent_maps_to_board_power);
    RUN_TEST(test_counter_delta_wraps);
    RUN_TEST(test_command_maps_outputs_to_registers);
    RUN_TEST(test_steam_feed_uses_its_own_valve);
    RUN_TEST(test_safe_state_turns_everything_off);
    RUN_TEST(test_gains_use_board_scale);
    RUN_TEST(test_link_monitor_needs_fresh_status);
    RUN_TEST(test_link_monitor_trips_on_failed_transfers);
    RUN_TEST(test_link_monitor_survives_millis_rollover);
    RUN_TEST(test_load_control_needs_v2);
    return UNITY_END();
}
