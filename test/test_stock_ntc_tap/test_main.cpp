// Unit tests: coffee and steam temperatures and the panel from the Gemilai stock board through an ADS1115 tap.
// Host-side, no ESP32/Arduino runtime -- pio test -e native -f test_stock_ntc_tap.

#include <initializer_list>
#include <stockboard/ChangeoverRecord.h>
#include <stockboard/NtcTap.h>
#include <stockboard/StockChangeover.h>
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

static void test_steam_block_table() {
    // CRM3007L.FW steam column: {adc, deci-degrees}.
    const int table[][2] = {{3167, 500}, {2858, 600}, {2518, 700}, {2165, 800}, {1960, 860}, {1892, 880},
                            {1826, 900}, {1761, 920}, {1698, 940}, {1635, 960}, {1511, 1000}, {1227, 1100}};
    const NtcDivider divider = steamNtcDivider();
    for (const auto &row : table) {
        const auto reading = convertTap(nodeForAdc(row[0]), 5.0f, divider);
        TEST_ASSERT_TRUE(reading.fault == TapFault::None);
        TEST_ASSERT_FLOAT_WITHIN(0.55f, row[1] / 10.0f, reading.temperature);
    }
    // Working range of the block, extrapolated: 140 C sits at about 0.16 of the rail.
    const auto hot = convertTap(5.0f * 0.162f, 5.0f, divider);
    TEST_ASSERT_TRUE(hot.fault == TapFault::None);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, 140.0f, hot.temperature);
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

static void test_supply_knob_closed() {
    SupplyKnob sk;
    auto r = sk.update(4.98f, 2);
    TEST_ASSERT_TRUE(r.valid);
    TEST_ASSERT_FALSE(r.changed);
    TEST_ASSERT_FALSE(sk.knob.state);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 4.98f, sk.supply);
}

static void test_supply_knob_turns() {
    SupplyKnob sk;
    sk.update(5.0f, 2);
    auto r = sk.update(2.5f, 2); // first open sample: not confirmed, the 5 V stays
    TEST_ASSERT_FALSE(r.valid);
    TEST_ASSERT_FALSE(r.changed);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 5.0f, sk.supply);
    r = sk.update(2.5f, 2);
    TEST_ASSERT_TRUE(r.valid && r.changed);
    TEST_ASSERT_TRUE(sk.knob.state);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 5.0f, sk.supply);
    sk.update(4.9f, 2);
    r = sk.update(4.9f, 2);
    TEST_ASSERT_TRUE(r.valid && r.changed);
    TEST_ASSERT_FALSE(sk.knob.state);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 4.9f, sk.supply);
}

static void test_supply_knob_learns_the_divider() {
    SupplyKnob sk;
    // 1 % resistors the wrong way round: the open level is 0.51 of the rail.
    for (int turn = 0; turn < 20; turn++) {
        sk.update(5.0f, 1);
        sk.update(2.55f, 1);
    }
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.51f, sk.openRatio);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 5.0f, sk.supply);
    // A ratio no 1:1 divider gives is not learned.
    SupplyKnob odd;
    odd.update(5.0f, 1);
    odd.update(3.5f, 1);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, knobOpenRatioNominal, odd.openRatio);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 7.0f, odd.supply); // out of range, convertTap reports it as a supply fault
}

static void test_supply_knob_broken_wiring() {
    SupplyKnob sk;
    sk.update(5.0f, 1);
    TEST_ASSERT_FALSE(sk.update(0.2f, 1).valid);
    TEST_ASSERT_FALSE(sk.update(NAN, 1).valid);
    TEST_ASSERT_FALSE(sk.knob.state);
    TEST_ASSERT_TRUE(convertTap(2.0f, 2.5f / knobOpenRatioNominal * 1.4f, NtcDivider{}).fault == TapFault::Supply);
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

// ---- SW tap check: a test current through R12 tells a closed knob from a cut SW tap
// AIN3 under the test current: 100 kOhm to the 5 V, 100 kOhm plus the stock pull-up to SW, R12 to GND.
static float probedAin3(float supply, float pullupOhms, bool tapConnected, float raOhms = 100e3f, float rswOhms = 100e3f,
                        float r12Ohms = 1e6f) {
    const float ga = 1.0f / raOhms;
    const float gs = tapConnected ? 1.0f / (rswOhms + pullupOhms) : 0.0f;
    const float g12 = 1.0f / r12Ohms;
    return supply * (ga + gs) / (ga + gs + g12);
}

static void test_knob_probe_tells_a_cut_tap_from_a_closed_knob() {
    for (float supply : {4.5f, 5.0f, 5.5f}) {
        for (float pullup : {0.0f, 4.7e3f, 10e3f, 43e3f}) {
            for (float tol : {0.99f, 1.01f}) {
                TEST_ASSERT_TRUE(classifyKnobProbe(supply, probedAin3(supply, pullup, true, 100e3f * tol, 100e3f / tol)) ==
                                 KnobProbe::Closed);
                TEST_ASSERT_TRUE(classifyKnobProbe(supply, probedAin3(supply, pullup, false, 100e3f * tol, 100e3f,
                                                                      1e6f / tol)) == KnobProbe::OpenCircuit);
            }
        }
        // The test current did not flow, or SW is shorted to the 5 V: no proof either way.
        TEST_ASSERT_TRUE(classifyKnobProbe(supply, supply) == KnobProbe::Inconclusive);
        TEST_ASSERT_TRUE(classifyKnobProbe(supply, probedAin3(supply, 0.0f, true, 100e3f, 1.0f)) == KnobProbe::Inconclusive);
    }
    // An open knob or a dead reading is never confirmed closed.
    TEST_ASSERT_TRUE(classifyKnobProbe(2.5f, 2.4f) == KnobProbe::Inconclusive);
    TEST_ASSERT_TRUE(classifyKnobProbe(5.0f, 0.0f) == KnobProbe::Inconclusive);
    TEST_ASSERT_TRUE(classifyKnobProbe(NAN, 4.7f) == KnobProbe::Inconclusive);
}

static void test_knob_probe_config_word() {
    // AIN3, +-6.144 V, continuous, 860 SPS, comparator traditional, active low, not latching, assert after one.
    TEST_ASSERT_EQUAL_HEX16(0xF0E0, ads1115::knobProbeConfig());
    // Outside a test every conversion turns the comparator off (COMP_QUE = 11): ALERT is released.
    TEST_ASSERT_EQUAL_HEX16(0x3, ads1115::singleShotConfig(ads1115::supplyKnobChannel, true) & 0x3);
    TEST_ASSERT_TRUE(static_cast<int16_t>(ads1115::probeHiThresh) > static_cast<int16_t>(ads1115::probeLoThresh));
    TEST_ASSERT_TRUE((ads1115::probeLoThresh & 0x8000) != 0); // conversion-ready mode stays off
}

static void test_over_temperature_acts_on_each_sample() {
    TapReading hot;
    hot.temperature = 190.0f;
    TEST_ASSERT_TRUE(overTemperature(hot, 170.0f)); // one sample is enough, no smoothing delay
    TapReading normal;
    normal.temperature = 169.9f;
    TEST_ASSERT_FALSE(overTemperature(normal, 170.0f));
    TapReading broken;
    broken.fault = TapFault::Short;
    TEST_ASSERT_FALSE(overTemperature(broken, 170.0f)); // faults go through the fault window instead
}

// ---- knob confirmation: a failed SW tap test clears an earlier pass at once
static void test_knob_confirmation_clears_at_once() {
    KnobConfirmation knob(1500);
    TEST_ASSERT_FALSE(knob.confirmed(0));
    knob.record(KnobProbe::Closed, 1000);
    TEST_ASSERT_TRUE(knob.confirmed(1100));
    knob.record(KnobProbe::OpenCircuit, 1500); // the pass at 1000 would still be young
    TEST_ASSERT_FALSE(knob.confirmed(1500));
    knob.record(KnobProbe::Closed, 2500);
    TEST_ASSERT_TRUE(knob.confirmed(4000));
    TEST_ASSERT_FALSE(knob.confirmed(4001)); // older than one period plus margin
    knob.record(KnobProbe::Closed, 4500);
    knob.record(KnobProbe::Inconclusive, 5500); // also an unread test
    TEST_ASSERT_FALSE(knob.confirmed(5500));
    knob.record(KnobProbe::Closed, 6500);
    knob.clear(); // a knob turn
    TEST_ASSERT_FALSE(knob.confirmed(6600));
    TEST_ASSERT_EQUAL_UINT32(6500, knob.lastPassMs());
}

// ---- changeover relays: moved only by the user's setting, with the controller's outputs stopped first
using Wait = StockChangeover::Wait;
using Request = StockChangeover::Request;

// Everything a takeover needs at `now`, an SW tap test passed at that very tick included.
static StockChangeover::Inputs ready(uint32_t now) {
    StockChangeover::Inputs in;
    in.request = Request::On;
    in.linkHealthy = true;
    in.knobClosedConfirmed = true;
    in.knobConfirmedMs = now;
    in.panelQuiet = true;
    in.outputsIdle = true;
    return in;
}

static StockChangeover::Inputs off(uint32_t now) {
    auto in = ready(now);
    in.request = Request::Off;
    return in;
}

// Cold start at `start` with the setting off, as a fresh display sends it; then on at once.
static void boot(StockChangeover &relay, uint32_t start) { relay.update(start, off(start)); }

// Engaged at `start` + boot hold + stop confirmation, outputs released after the settle time.
static uint32_t engage(StockChangeover &relay, uint32_t start) {
    boot(relay, start);
    const uint32_t t = start + StockChangeover::BOOT_HOLD_MS;
    relay.update(t, ready(t));
    const uint32_t done = t + StockChangeover::STOP_CONFIRM_MS;
    const auto out = relay.update(done, ready(done));
    TEST_ASSERT_TRUE(out.coil);
    TEST_ASSERT_TRUE(out.blockOutputs);
    const uint32_t settled = done + StockChangeover::SETTLE_MS;
    TEST_ASSERT_FALSE(relay.update(settled, ready(settled)).blockOutputs);
    TEST_ASSERT_EQUAL(Wait::None, relay.wait());
    return done;
}

static void test_changeover_stays_stock_without_the_setting() {
    StockChangeover relay;
    boot(relay, 0);
    const uint32_t t = StockChangeover::BOOT_HOLD_MS + 60000;
    const auto out = relay.update(t, off(t));
    TEST_ASSERT_FALSE(out.coil);
    TEST_ASSERT_FALSE(out.blockOutputs);
    TEST_ASSERT_EQUAL(Wait::None, relay.wait());
}

static void test_changeover_needs_confirmation_after_a_cold_start() {
    // The display still holds "on" from before the power-on and sends it straight away.
    StockChangeover relay;
    for (uint32_t t = 0; t <= StockChangeover::BOOT_HOLD_MS + 120000; t += 1000) {
        const auto out = relay.update(t, ready(t));
        TEST_ASSERT_FALSE(out.coil);
        TEST_ASSERT_FALSE(out.blockOutputs);
        TEST_ASSERT_EQUAL(Wait::Confirm, relay.wait());
    }
    // The controller's own default before the display speaks is no confirmation either.
    StockChangeover quiet;
    auto unsent = off(0);
    unsent.request = Request::Unknown;
    quiet.update(0, unsent);
    const uint32_t t = StockChangeover::BOOT_HOLD_MS + 1000;
    TEST_ASSERT_FALSE(quiet.update(t, ready(t)).blockOutputs);
    TEST_ASSERT_EQUAL(Wait::Confirm, quiet.wait());
    // Off, then on: the user's confirmation.
    const uint32_t u = StockChangeover::BOOT_HOLD_MS + 130000;
    relay.update(u, off(u));
    relay.update(u + 1000, ready(u + 1000));
    TEST_ASSERT_TRUE(relay.update(u + 1000 + StockChangeover::STOP_CONFIRM_MS, ready(u + 1000 + StockChangeover::STOP_CONFIRM_MS)).coil);
}

static void test_changeover_waits_for_the_stock_fill() {
    StockChangeover relay;
    boot(relay, 1000);
    const uint32_t t = 1000 + StockChangeover::BOOT_HOLD_MS;
    auto out = relay.update(t - 1, ready(t - 1));
    TEST_ASSERT_FALSE(out.coil);
    TEST_ASSERT_FALSE(out.blockOutputs); // nothing pending, the controller's outputs are free
    TEST_ASSERT_EQUAL(Wait::StockFill, relay.wait());
    out = relay.update(t, ready(t));
    TEST_ASSERT_FALSE(out.coil);
    TEST_ASSERT_TRUE(out.blockOutputs); // the move starts with the stop
    TEST_ASSERT_EQUAL(Wait::Settling, relay.wait());
    out = relay.update(t + StockChangeover::STOP_CONFIRM_MS, ready(t + StockChangeover::STOP_CONFIRM_MS));
    TEST_ASSERT_TRUE(out.coil);
}

static void test_changeover_takeover_needs_link_knob_and_quiet_panel() {
    const uint32_t t = StockChangeover::BOOT_HOLD_MS + 1000;
    const Wait expected[3] = {Wait::LinkDown, Wait::SteamKnob, Wait::PanelUsed};
    for (int i = 0; i < 3; i++) {
        StockChangeover relay;
        boot(relay, 0);
        for (uint32_t dt = 0; dt <= 5000; dt += 250) {
            auto in = ready(t + dt);
            in.linkHealthy = i != 0;
            in.knobClosedConfirmed = i != 1; // open, stale, or the last SW tap test failed
            in.panelQuiet = i != 2;          // a stock cycle started from the panel may still run
            const auto out = relay.update(t + dt, in);
            TEST_ASSERT_FALSE(out.coil);
            TEST_ASSERT_FALSE(out.blockOutputs);
            TEST_ASSERT_EQUAL(expected[i], relay.wait());
        }
    }
}

static void test_changeover_takeover_needs_a_knob_check_after_the_stop() {
    StockChangeover relay;
    boot(relay, 0);
    const uint32_t t = StockChangeover::BOOT_HOLD_MS;
    auto in = ready(t);
    in.knobConfirmedMs = t - 400; // passed before the stop began, still within its period
    relay.update(t, in);
    in.knobConfirmedMs = t; // the same tick as the stop: not after it
    const auto out = relay.update(t + StockChangeover::STOP_CONFIRM_MS, in);
    TEST_ASSERT_FALSE(out.coil);
    TEST_ASSERT_TRUE(out.blockOutputs);
    TEST_ASSERT_EQUAL(Wait::KnobCheck, relay.wait());
    in.knobConfirmedMs = t + 600; // the next test, after the stop
    TEST_ASSERT_TRUE(relay.update(t + 600, in).coil);
}

// The scenario of the review: a pass, then the tap found cut; the relays must not engage on the old pass.
static void test_changeover_ignores_a_pass_before_a_cut_tap() {
    KnobConfirmation knob(1500);
    StockChangeover relay;
    boot(relay, 0);
    const uint32_t t = StockChangeover::BOOT_HOLD_MS;
    knob.record(KnobProbe::Closed, t - 200);
    knob.record(KnobProbe::OpenCircuit, t + 800);
    for (uint32_t now = t; now <= t + 5000; now += 25) {
        auto in = ready(now);
        in.knobClosedConfirmed = knob.confirmed(now);
        in.knobConfirmedMs = knob.lastPassMs();
        const bool coil = relay.update(now, in).coil;
        TEST_ASSERT_FALSE(coil);
    }
}

// The review case: an SW check that passed after the move began but 200 ms before the outputs read off.
static void test_changeover_knob_check_counts_from_the_idle_start() {
    StockChangeover relay;
    boot(relay, 0);
    const uint32_t t = StockChangeover::BOOT_HOLD_MS;
    auto busy = ready(t);
    busy.outputsIdle = false; // the heater still on
    relay.update(t, busy);
    busy = ready(t + 800);
    busy.outputsIdle = false;
    busy.knobConfirmedMs = t + 800; // after the move began, while the heater was still on
    relay.update(t + 800, busy);
    auto in = ready(t + 1000);
    in.knobConfirmedMs = t + 800; // the outputs read off from here on
    relay.update(t + 1000, in);
    in.knobConfirmedMs = t + 1000; // same tick as the idle start: not after it
    for (uint32_t now = t + 1000; now <= t + 1000 + 3 * StockChangeover::STOP_CONFIRM_MS; now += 50) {
        TEST_ASSERT_FALSE(relay.update(now, in).coil);
        if (now - (t + 1000) >= StockChangeover::STOP_CONFIRM_MS)
            TEST_ASSERT_EQUAL(Wait::KnobCheck, relay.wait());
    }
    // A pass after the idle start, then an output back on: the idle time and the check start over.
    in.knobConfirmedMs = t + 2700;
    busy = ready(t + 2750);
    busy.outputsIdle = false;
    relay.update(t + 2750, busy);
    in = ready(t + 2800);
    in.knobConfirmedMs = t + 2700; // before the new idle start
    relay.update(t + 2800, in);
    TEST_ASSERT_FALSE(relay.update(t + 2800 + StockChangeover::STOP_CONFIRM_MS, in).coil);
    TEST_ASSERT_EQUAL(Wait::KnobCheck, relay.wait());
    in.knobConfirmedMs = t + 3500;
    TEST_ASSERT_TRUE(relay.update(t + 3500, in).coil);
}

static void test_changeover_stops_the_controller_outputs_first() {
    StockChangeover relay;
    boot(relay, 0);
    const uint32_t t = StockChangeover::BOOT_HOLD_MS;
    auto busy = ready(t);
    busy.outputsIdle = false; // the heater or the steam assist still on
    auto out = relay.update(t, busy);
    TEST_ASSERT_TRUE(out.blockOutputs);
    TEST_ASSERT_FALSE(out.coil);
    TEST_ASSERT_EQUAL(Wait::Stopping, relay.wait());
    relay.update(t + 100, ready(t + 100)); // stopped: the timer starts
    TEST_ASSERT_FALSE(relay.update(t + 99 + StockChangeover::STOP_CONFIRM_MS, ready(t + 99 + StockChangeover::STOP_CONFIRM_MS)).coil);
    busy = ready(t + 99 + StockChangeover::STOP_CONFIRM_MS);
    busy.outputsIdle = false;
    relay.update(t + 99 + StockChangeover::STOP_CONFIRM_MS, busy); // a glitch restarts it
    TEST_ASSERT_FALSE(relay.update(t + 699 + StockChangeover::STOP_CONFIRM_MS, ready(t + 699 + StockChangeover::STOP_CONFIRM_MS)).coil);
    const uint32_t done = t + 700 + 2 * StockChangeover::STOP_CONFIRM_MS;
    TEST_ASSERT_TRUE(relay.update(done, ready(done)).coil);
}

static void test_changeover_holds_on_link_loss_and_an_unconfirmed_knob() {
    StockChangeover relay;
    const uint32_t t = engage(relay, 0);
    for (uint32_t dt = 1000; dt <= 120000; dt += 1000) {
        auto in = ready(t + dt);
        in.linkHealthy = false;
        in.knobClosedConfirmed = false; // a stale reading or a failed SW check, not an open knob
        in.panelQuiet = false;
        in.outputsIdle = false;
        const auto out = relay.update(t + dt, in);
        TEST_ASSERT_TRUE(out.coil);
        TEST_ASSERT_FALSE(out.blockOutputs); // the controller keeps its outputs
        TEST_ASSERT_EQUAL(Wait::None, relay.wait());
    }
}

// Steam needs the stock board's pump: an open knob hands the loads back, and the setting has to be switched off and on
// before the controller takes them again.
static void test_changeover_releases_on_the_steam_knob() {
    StockChangeover relay;
    const uint32_t t = engage(relay, 0) + 10000;
    auto in = ready(t);
    in.knobOpen = true;
    in.knobClosedConfirmed = false;
    in.outputsIdle = false; // a shot still running
    auto out = relay.update(t, in);
    TEST_ASSERT_TRUE(out.coil);
    TEST_ASSERT_TRUE(out.blockOutputs);
    TEST_ASSERT_EQUAL(Wait::Stopping, relay.wait());
    in = ready(t + 50); // the knob closed again at once: the release still goes on
    in.knobClosedConfirmed = false;
    relay.update(t + 50, in);
    const uint32_t done = t + 50 + StockChangeover::STOP_CONFIRM_MS;
    out = relay.update(done, ready(done));
    TEST_ASSERT_FALSE(out.coil);
    TEST_ASSERT_TRUE(out.blockOutputs); // contacts settling
    TEST_ASSERT_EQUAL(Wait::SteamReturn, relay.wait());
    TEST_ASSERT_FALSE(relay.update(done + StockChangeover::SETTLE_MS, ready(done + StockChangeover::SETTLE_MS)).blockOutputs);
    for (uint32_t dt = 1000; dt <= 120000; dt += 1000) { // the setting still on takes nothing back
        out = relay.update(done + dt, ready(done + dt));
        TEST_ASSERT_FALSE(out.coil);
        TEST_ASSERT_FALSE(out.blockOutputs);
        TEST_ASSERT_EQUAL(Wait::SteamReturn, relay.wait());
    }
    const uint32_t v = done + 121000;
    relay.update(v, off(v));
    TEST_ASSERT_EQUAL(Wait::None, relay.wait());
    relay.update(v + 1000, ready(v + 1000)); // on again: an ordinary takeover
    const uint32_t back = v + 1000 + StockChangeover::STOP_CONFIRM_MS;
    TEST_ASSERT_TRUE(relay.update(back, ready(back)).coil);
}

static void test_changeover_steam_release_with_the_setting_off_or_a_fault() {
    StockChangeover relay;
    uint32_t t = engage(relay, 0) + 5000;
    auto in = off(t); // switched off while steaming: nothing to confirm afterwards
    in.knobOpen = true;
    relay.update(t, in);
    TEST_ASSERT_FALSE(relay.update(t + StockChangeover::STOP_CONFIRM_MS, in).coil);
    TEST_ASSERT_EQUAL(Wait::None, relay.wait());

    StockChangeover faulted;
    t = engage(faulted, 0) + 5000;
    in = ready(t);
    in.knobOpen = true;
    in.latchedFault = true; // the fault keeps the owner, its outputs all off
    for (uint32_t dt = 0; dt <= 10000; dt += 500) {
        const auto out = faulted.update(t + dt, in);
        TEST_ASSERT_TRUE(out.coil);
        TEST_ASSERT_FALSE(out.blockOutputs);
    }
}

static void test_changeover_releases_on_the_setting() {
    StockChangeover relay;
    const uint32_t t = engage(relay, 0) + 10000;
    auto in = off(t);
    in.linkHealthy = false; // the setting decides, not the link
    in.outputsIdle = false;
    auto out = relay.update(t, in);
    TEST_ASSERT_TRUE(out.coil);
    TEST_ASSERT_TRUE(out.blockOutputs);
    in.outputsIdle = true;
    relay.update(t + 50, in);
    out = relay.update(t + 50 + StockChangeover::STOP_CONFIRM_MS, in); // no knob test needed to give back
    TEST_ASSERT_FALSE(out.coil);
    TEST_ASSERT_TRUE(out.blockOutputs); // contacts settling
    out = relay.update(t + 50 + StockChangeover::STOP_CONFIRM_MS + StockChangeover::SETTLE_MS, in);
    TEST_ASSERT_FALSE(out.blockOutputs);
}

static void test_changeover_keeps_moves_apart() {
    StockChangeover relay;
    const uint32_t t = engage(relay, 0);
    relay.update(t + 300, off(t + 300));
    TEST_ASSERT_TRUE(relay.update(t + StockChangeover::MIN_DWELL_MS - 1, off(t)).coil);
    TEST_ASSERT_FALSE(relay.update(t + StockChangeover::MIN_DWELL_MS, off(t)).coil);
}

static void test_changeover_keeps_the_owner_on_a_fault() {
    StockChangeover engaged;
    const uint32_t t = engage(engaged, 0);
    auto fault = off(t + 5000);
    fault.latchedFault = true;
    auto out = engaged.update(t + 5000, fault);
    TEST_ASSERT_TRUE(out.coil); // the controller's outputs, all off, stay in the circuit
    TEST_ASSERT_FALSE(out.blockOutputs);
    TEST_ASSERT_EQUAL(Wait::FaultHolds, engaged.wait()); // shown: the setting says off, the relays do not follow

    StockChangeover stock;
    boot(stock, 0);
    const uint32_t s = StockChangeover::BOOT_HOLD_MS;
    TEST_ASSERT_TRUE(stock.update(s, ready(s)).blockOutputs); // takeover pending
    fault = ready(s + 100);
    fault.latchedFault = true;
    out = stock.update(s + 100, fault);
    TEST_ASSERT_FALSE(out.coil); // cancelled: the stock board keeps the machine
    TEST_ASSERT_FALSE(out.blockOutputs);
    TEST_ASSERT_FALSE(stock.update(s + 10000, fault).coil);
}

static void test_changeover_restores_after_a_reset() {
    StockChangeover relay;
    relay.restoreEngaged();
    StockChangeover::Inputs booting; // no link, no knob reading, nothing received yet
    auto out = relay.update(500, booting);
    TEST_ASSERT_TRUE(out.coil);
    TEST_ASSERT_TRUE(out.blockOutputs);
    out = relay.update(500 + StockChangeover::SETTLE_MS, booting);
    TEST_ASSERT_TRUE(out.coil);
    TEST_ASSERT_FALSE(out.blockOutputs);
    TEST_ASSERT_TRUE(relay.update(60000, booting).coil); // engaged until the display sends off
    booting.request = Request::On;
    TEST_ASSERT_TRUE(relay.update(61000, booting).coil);
    booting.request = Request::Off;
    booting.outputsIdle = true;
    relay.update(62000, booting);
    TEST_ASSERT_FALSE(relay.update(62000 + StockChangeover::STOP_CONFIRM_MS, booting).coil);
}

// The race of two tasks: the loop reads the old setting, then the first packet (on) lands before the received flag is
// read. With one value per read, only an off actually received confirms.
static void test_changeover_confirmation_needs_a_received_off() {
    StockChangeover relay;
    auto in = ready(0);
    in.request = Request::Unknown; // nothing yet
    relay.update(0, in);
    for (uint32_t t = 1000; t <= StockChangeover::BOOT_HOLD_MS + 60000; t += 1000) {
        TEST_ASSERT_FALSE(relay.update(t, ready(t)).blockOutputs); // the first packet says on
        TEST_ASSERT_EQUAL(Wait::Confirm, relay.wait());
    }
}

// The review case: the loop has read "no fault" and decided to release; the fault handler records a fault before the
// loop drives the coil. The coil must stay engaged and the record must keep the old owner with the fault.
static void test_changeover_fault_between_decision_and_coil_keeps_the_owner() {
    ChangeoverRecord record{};
    StockChangeover relay;
    uint32_t t = engage(relay, 0);
    record.write(ChangeoverRecord::ENGAGED);
    t += 5000;
    relay.update(t, off(t)); // release requested, outputs idle
    const uint32_t done = t + StockChangeover::STOP_CONFIRM_MS;
    const auto out = relay.update(done, off(done)); // read before the fault: no fault
    TEST_ASSERT_FALSE(out.coil);                     // the state machine has decided to release
    record.recordFault();                            // the fault handler, in another task
    const bool coil = record.applyCoil(out.coil, false);
    TEST_ASSERT_TRUE(coil);
    relay.keepCoil(coil);
    TEST_ASSERT_EQUAL_UINT32(ChangeoverRecord::ENGAGED | ChangeoverRecord::FAULT, record.state);
    auto fault = off(done + 100);
    fault.latchedFault = true;
    TEST_ASSERT_TRUE(relay.update(done + 100, fault).coil);
    TEST_ASSERT_EQUAL(Wait::FaultHolds, relay.wait());
    TEST_ASSERT_TRUE(record.applyCoil(true, true));

    // The other way: a takeover decided before the fault stays with the stock board.
    ChangeoverRecord stockRecord{};
    StockChangeover stock;
    boot(stock, 0);
    stockRecord.write(0);
    const uint32_t s = StockChangeover::BOOT_HOLD_MS;
    stock.update(s, ready(s));
    const auto take = stock.update(s + StockChangeover::STOP_CONFIRM_MS, ready(s + StockChangeover::STOP_CONFIRM_MS));
    TEST_ASSERT_TRUE(take.coil);
    stockRecord.recordFault();
    TEST_ASSERT_FALSE(stockRecord.applyCoil(take.coil, false));
    stock.keepCoil(false);
    TEST_ASSERT_FALSE(stock.engaged());
    TEST_ASSERT_EQUAL_UINT32(ChangeoverRecord::FAULT, stockRecord.state);
}

static void test_changeover_record() {
    ChangeoverRecord record{0x1234u, 0x5u, 0x0u}; // RTC noise after a power cycle
    TEST_ASSERT_FALSE(record.valid());
    TEST_ASSERT_FALSE(record.fault());
    TEST_ASSERT_TRUE(record.applyCoil(true, false)); // no fault: the loop's state is driven and recorded
    TEST_ASSERT_TRUE(record.valid());
    TEST_ASSERT_EQUAL_UINT32(ChangeoverRecord::ENGAGED, record.state);
    TEST_ASSERT_FALSE(record.applyCoil(false, false));
    TEST_ASSERT_EQUAL_UINT32(0u, record.state);
    record.recordFault();
    TEST_ASSERT_TRUE(record.fault());
    TEST_ASSERT_FALSE(record.engaged());
    TEST_ASSERT_FALSE(record.applyCoil(true, false)); // latched: the coil no longer moves
    TEST_ASSERT_TRUE(record.fault());
    record.check ^= 1u; // a torn write reads as no record
    TEST_ASSERT_FALSE(record.valid());
}

static void test_changeover_survives_tick_wrap() {
    StockChangeover relay;
    const uint32_t start = 0xFFFFFFFFu - 10000u;
    engage(relay, start);
    TEST_ASSERT_TRUE(relay.engaged());
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_config_words);
    RUN_TEST(test_counts_to_volts);
    RUN_TEST(test_matches_the_stock_lookup_table);
    RUN_TEST(test_steam_block_table);
    RUN_TEST(test_ratio_cancels_the_supply);
    RUN_TEST(test_room_temperature);
    RUN_TEST(test_faults);
    RUN_TEST(test_ladder_levels);
    RUN_TEST(test_ladder_drops_levels_in_between);
    RUN_TEST(test_ladder_tolerates_resistor_spread);
    RUN_TEST(test_supply_knob_closed);
    RUN_TEST(test_supply_knob_turns);
    RUN_TEST(test_supply_knob_learns_the_divider);
    RUN_TEST(test_supply_knob_broken_wiring);
    RUN_TEST(test_debounce);
    RUN_TEST(test_knob_probe_tells_a_cut_tap_from_a_closed_knob);
    RUN_TEST(test_knob_probe_config_word);
    RUN_TEST(test_over_temperature_acts_on_each_sample);
    RUN_TEST(test_knob_confirmation_clears_at_once);
    RUN_TEST(test_changeover_stays_stock_without_the_setting);
    RUN_TEST(test_changeover_needs_confirmation_after_a_cold_start);
    RUN_TEST(test_changeover_waits_for_the_stock_fill);
    RUN_TEST(test_changeover_takeover_needs_link_knob_and_quiet_panel);
    RUN_TEST(test_changeover_takeover_needs_a_knob_check_after_the_stop);
    RUN_TEST(test_changeover_knob_check_counts_from_the_idle_start);
    RUN_TEST(test_changeover_confirmation_needs_a_received_off);
    RUN_TEST(test_changeover_ignores_a_pass_before_a_cut_tap);
    RUN_TEST(test_changeover_stops_the_controller_outputs_first);
    RUN_TEST(test_changeover_holds_on_link_loss_and_an_unconfirmed_knob);
    RUN_TEST(test_changeover_releases_on_the_steam_knob);
    RUN_TEST(test_changeover_steam_release_with_the_setting_off_or_a_fault);
    RUN_TEST(test_changeover_releases_on_the_setting);
    RUN_TEST(test_changeover_keeps_moves_apart);
    RUN_TEST(test_changeover_keeps_the_owner_on_a_fault);
    RUN_TEST(test_changeover_restores_after_a_reset);
    RUN_TEST(test_changeover_fault_between_decision_and_coil_keeps_the_owner);
    RUN_TEST(test_changeover_record);
    RUN_TEST(test_changeover_survives_tick_wrap);
    return UNITY_END();
}
