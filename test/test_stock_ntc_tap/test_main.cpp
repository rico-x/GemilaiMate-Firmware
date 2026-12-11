// Unit tests: coffee temperature and panel buttons from the Gemilai stock board through an ADS1115 tap.
// Host-side, no ESP32/Arduino runtime -- pio test -e native -f test_stock_ntc_tap.

#include <stockboard/NtcTap.h>
#include <unity.h>

using namespace gm_stockboard;

void setUp() {}
void tearDown() {}

// Node voltage the stock MCU sees as `adc` of 4096 at 5 V.
static float nodeForAdc(int adc, float supply = 5.0f) { return supply * adc / 4096.0f; }

static void test_config_words() {
    TEST_ASSERT_EQUAL_HEX16(0xC183, ads1115::singleShotConfig(0));
    TEST_ASSERT_EQUAL_HEX16(0xD183, ads1115::singleShotConfig(1));
    TEST_ASSERT_EQUAL_HEX16(0xF183, ads1115::singleShotConfig(3));
    TEST_ASSERT_EQUAL_HEX16(0xE1E3, ads1115::singleShotConfig(2, true));
    TEST_ASSERT_EQUAL_HEX16(0xF1E3, ads1115::singleShotConfig(3, true));
}

static void test_counts_to_volts() {
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 5.0f, ads1115::countsToVolts(26667));
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.0f, ads1115::countsToVolts(0));
    TEST_ASSERT_TRUE(ads1115::countsToVolts(-5) < 0.0f);
}

static void test_matches_the_stock_lookup_table() {
    // CRM3007L.FW coffee table: {adc, deci-degrees}.
    const int table[][2] = {{3157, 500}, {2501, 700}, {1939, 860}, {1806, 900}, {1743, 920},
                            {1678, 940}, {1616, 960}, {1497, 1000}, {1225, 1100}};
    const NtcDivider divider;
    for (const auto &row : table) {
        const auto reading = convertTap(nodeForAdc(row[0]), 5.0f, divider);
        TEST_ASSERT_TRUE(reading.fault == TapFault::None);
        TEST_ASSERT_FLOAT_WITHIN(0.15f, row[1] / 10.0f, reading.temperature);
    }
}

static void test_ratio_cancels_the_supply() {
    const NtcDivider divider;
    const float at5 = convertTap(nodeForAdc(1743, 5.0f), 5.0f, divider).temperature;
    const float at47 = convertTap(nodeForAdc(1743, 4.7f), 4.7f, divider).temperature;
    TEST_ASSERT_FLOAT_WITHIN(0.01f, at5, at47);
}

static void test_room_temperature() {
    const NtcDivider divider;
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 25.0f, ntcTemperature(divider.r25Ohms, divider));
    // 10.19 kOhm under a 1 kOhm pull-up: the node sits near the rail but well inside the open-circuit limit.
    const float node = 5.0f * divider.r25Ohms / (divider.r25Ohms + divider.pullupOhms);
    const auto reading = convertTap(node, 5.0f, divider);
    TEST_ASSERT_TRUE(reading.fault == TapFault::None);
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 25.0f, reading.temperature);
}

static void test_faults() {
    const NtcDivider divider;
    TEST_ASSERT_TRUE(convertTap(5.0f, 5.0f, divider).fault == TapFault::Open);
    TEST_ASSERT_TRUE(convertTap(0.001f, 5.0f, divider).fault == TapFault::Short);
    TEST_ASSERT_TRUE(convertTap(-0.01f, 5.0f, divider).fault == TapFault::Short);
    TEST_ASSERT_TRUE(convertTap(2.0f, 3.3f, divider).fault == TapFault::Supply);
    TEST_ASSERT_TRUE(convertTap(2.0f, 6.0f, divider).fault == TapFault::Supply);
    TEST_ASSERT_TRUE(convertTap(2.0f, NAN, divider).fault == TapFault::Supply);
    TEST_ASSERT_TRUE(convertTap(NAN, 5.0f, divider).fault == TapFault::Short);
    TEST_ASSERT_TRUE(std::isnan(convertTap(5.0f, 5.0f, divider).temperature));
}

static bool same(const PanelButtons &a, bool s1, bool s2, bool power) {
    return a.s1 == s1 && a.s2 == s2 && a.power == power;
}

static void test_ladder_levels() {
    const LadderDivider divider;
    PanelButtons buttons;
    TEST_ASSERT_TRUE(decodeLadder(0.0f, divider, buttons) && same(buttons, false, false, false));
    TEST_ASSERT_TRUE(decodeLadder(0.25f, divider, buttons) && same(buttons, false, true, false));          // S2, 30k
    TEST_ASSERT_TRUE(decodeLadder(0.5f, divider, buttons) && same(buttons, true, false, false));           // S1, 10k
    TEST_ASSERT_TRUE(decodeLadder(10.0f / 17.5f, divider, buttons) && same(buttons, true, true, false));   // 7.5k
    TEST_ASSERT_TRUE(decodeLadder(10.0f / 11.0f, divider, buttons) && same(buttons, false, false, true));  // Power, 1k
    TEST_ASSERT_TRUE(decodeLadder(10.0f / 10.909f, divider, buttons) && same(buttons, false, false, true)); // + S1
}

static void test_ladder_drops_levels_in_between() {
    const LadderDivider divider;
    PanelButtons buttons{true, false, false};
    TEST_ASSERT_FALSE(decodeLadder(0.125f, divider, buttons));
    TEST_ASSERT_FALSE(decodeLadder(0.375f, divider, buttons));
    TEST_ASSERT_FALSE(decodeLadder(0.74f, divider, buttons));
    TEST_ASSERT_FALSE(decodeLadder(NAN, divider, buttons));
    TEST_ASSERT_TRUE(same(buttons, true, false, false)); // untouched
}

static void test_ladder_tolerates_resistor_spread() {
    const LadderDivider divider;
    PanelButtons buttons;
    // 5 % resistors at the worst corners.
    TEST_ASSERT_TRUE(decodeLadder(10.5f / (10.5f + 28.5f), divider, buttons) && same(buttons, false, true, false));
    TEST_ASSERT_TRUE(decodeLadder(9.5f / (9.5f + 31.5f), divider, buttons) && same(buttons, false, true, false));
    TEST_ASSERT_TRUE(decodeLadder(10.5f / (10.5f + 9.5f), divider, buttons) && same(buttons, true, false, false));
    TEST_ASSERT_TRUE(decodeLadder(9.5f / (9.5f + 10.5f), divider, buttons) && same(buttons, true, false, false));
    TEST_ASSERT_TRUE(decodeLadder(9.5f / (9.5f + 1.05f), divider, buttons) && same(buttons, false, false, true));
}

static void test_knob() {
    bool open = false;
    TEST_ASSERT_TRUE(decodeKnob(0.02f, open) && open);
    TEST_ASSERT_TRUE(decodeKnob(0.98f, open) && !open);
    TEST_ASSERT_TRUE(decodeKnob(3.3f / 5.0f, open) && !open); // a 3.3 V pull-up still reads closed
    open = true;
    TEST_ASSERT_FALSE(decodeKnob(0.35f, open));
    TEST_ASSERT_FALSE(decodeKnob(NAN, open));
    TEST_ASSERT_TRUE(open); // untouched
}

static void test_debounce() {
    Debounce<bool> knob;
    TEST_ASSERT_FALSE(knob.update(true, 2)); // one sample is not enough
    TEST_ASSERT_FALSE(knob.update(false, 2)); // a glitch resets the count
    TEST_ASSERT_FALSE(knob.update(true, 2));
    TEST_ASSERT_TRUE(knob.update(true, 2));
    TEST_ASSERT_TRUE(knob.state);
    TEST_ASSERT_FALSE(knob.update(true, 2));

    Debounce<PanelButtons> panel;
    const PanelButtons s1{true, false, false};
    const PanelButtons s2{false, true, false};
    TEST_ASSERT_FALSE(panel.update(s1, 2));
    TEST_ASSERT_FALSE(panel.update(s2, 2)); // a different candidate starts over
    TEST_ASSERT_TRUE(panel.update(s2, 2));
    TEST_ASSERT_TRUE(panel.state == s2);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_config_words);
    RUN_TEST(test_counts_to_volts);
    RUN_TEST(test_matches_the_stock_lookup_table);
    RUN_TEST(test_ratio_cancels_the_supply);
    RUN_TEST(test_room_temperature);
    RUN_TEST(test_faults);
    RUN_TEST(test_ladder_levels);
    RUN_TEST(test_ladder_drops_levels_in_between);
    RUN_TEST(test_ladder_tolerates_resistor_spread);
    RUN_TEST(test_knob);
    RUN_TEST(test_debounce);
    return UNITY_END();
}
