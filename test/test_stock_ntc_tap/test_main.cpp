// Unit tests: coffee temperature from the Gemilai stock board's NTC through an ADS1115 tap.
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

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_config_words);
    RUN_TEST(test_counts_to_volts);
    RUN_TEST(test_matches_the_stock_lookup_table);
    RUN_TEST(test_ratio_cancels_the_supply);
    RUN_TEST(test_room_temperature);
    RUN_TEST(test_faults);
    return UNITY_END();
}
