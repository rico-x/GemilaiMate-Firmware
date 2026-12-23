// VoiceProtocol.h: packets, input filter and send queue of the voice satellite (docs/voice-satellite-protocol.md).
#include <display/util/VoiceProtocol.h>
#include <unity.h>

using namespace gm_voice;

void setUp() {}
void tearDown() {}

void test_audio_packet_matches_the_documented_bytes() {
    int16_t samples[BLOCK_SAMPLES] = {1, -1, 256};
    samples[BLOCK_SAMPLES - 1] = -32768;
    uint8_t packet[AUDIO_PACKET_BYTES];
    writeAudio(packet, 1, 0x11223344, 5, samples);
    const uint8_t start[] = {0x47, 0x45, 0x41, 0x31, 1, 0, 0, 0, 0x44, 0x33, 0x22, 0x11, 5, 0, 0, 0, 1, 0, 0xFF, 0xFF, 0, 1};
    TEST_ASSERT_EQUAL(656, sizeof(packet));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(start, packet, sizeof(start));
    TEST_ASSERT_EQUAL_HEX8(0x00, packet[654]);
    TEST_ASSERT_EQUAL_HEX8(0x80, packet[655]);
}

void test_state_packet_matches_the_documented_bytes() {
    uint8_t packet[STATE_PACKET_BYTES];
    memset(packet, 0xAA, sizeof(packet));
    writeState(packet, 1, 0x11223344, 6, State::PausedBrew, 0, 60000);
    const uint8_t expected[] = {0x47, 0x45, 0x53, 0x31, 1, 0, 0, 0, 0x44, 0x33, 0x22, 0x11, 6,    0,
                                0,    0,    2,    0,    0, 0, 0, 0, 0,    0,    0x60, 0xEA, 0x00, 0x00};
    TEST_ASSERT_EQUAL(28, sizeof(packet));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, packet, sizeof(expected));
}

void test_the_machine_comes_before_the_microphone() {
    TEST_ASSERT_TRUE(pickState(true, true, true, true) == State::PausedUpdate);
    TEST_ASSERT_TRUE(pickState(false, true, true, true) == State::PausedBrew);
    TEST_ASSERT_TRUE(pickState(false, false, true, true) == State::PausedGrind);
    TEST_ASSERT_TRUE(pickState(false, false, false, true) == State::Fault);
    TEST_ASSERT_TRUE(pickState(false, false, false, false) == State::Streaming);
}

void test_filter_removes_the_offset_and_keeps_the_voice() {
    InputFilter filter;
    Level level;
    int16_t block[BLOCK_SAMPLES];
    for (int n = 0; n < 50; ++n) {
        for (size_t i = 0; i < BLOCK_SAMPLES; ++i) // 1 kHz, amplitude 100, on the offset of the real microphone
            block[i] = static_cast<int16_t>(1409 + lrintf(100 * sinf(6.2831853f * i / 16)));
        level = filter.process(block, BLOCK_SAMPLES, BASE_GAIN);
    }
    float mean = 0;
    for (const int16_t sample : block)
        mean += sample;
    TEST_ASSERT_FLOAT_WITHIN(20, 0, mean / BLOCK_SAMPLES);
    TEST_ASSERT_INT_WITHIN(40, 1600, level.peak);
    TEST_ASSERT_INT_WITHIN(40, 1131, level.rms);
    TEST_ASSERT_FALSE(level.flat);
}

void test_filter_clamps_instead_of_wrapping() {
    InputFilter filter;
    int16_t block[BLOCK_SAMPLES];
    for (size_t i = 0; i < BLOCK_SAMPLES; ++i)
        block[i] = i % 2 ? 20000 : -20000;
    const Level level = filter.process(block, BLOCK_SAMPLES, BASE_GAIN);
    TEST_ASSERT_EQUAL(32767, level.peak);
    for (size_t i = 1; i < BLOCK_SAMPLES; ++i)
        TEST_ASSERT_TRUE(i % 2 ? block[i] == 32767 : block[i] <= 0);
}

void test_constant_input_is_reported_as_flat_silence() {
    InputFilter filter;
    int16_t block[BLOCK_SAMPLES];
    std::fill(block, block + BLOCK_SAMPLES, static_cast<int16_t>(-30933));
    const Level level = filter.process(block, BLOCK_SAMPLES, BASE_GAIN);
    TEST_ASSERT_TRUE(level.flat);
    TEST_ASSERT_EQUAL(0, level.peak);
}

void test_queue_keeps_the_newest_five_in_order() {
    SendQueue queue;
    bool dropped = false;
    TEST_ASSERT_NULL(queue.front());
    for (uint8_t i = 0; i < 7; ++i) {
        queue.push(dropped)[0] = i;
        TEST_ASSERT_EQUAL(i >= 5, dropped);
    }
    for (uint8_t i = 2; i < 7; ++i) {
        TEST_ASSERT_EQUAL(i, queue.front()[0]);
        queue.pop();
    }
    TEST_ASSERT_NULL(queue.front());
    queue.push(dropped);
    queue.push(dropped);
    TEST_ASSERT_EQUAL(2, queue.clear());
    TEST_ASSERT_NULL(queue.front());
}

void test_attempts_get_rarer_but_never_stop() {
    const uint32_t expected[] = {0, 5, 10, 20, 40, 60, 60};
    for (uint32_t i = 0; i < 7; ++i)
        TEST_ASSERT_EQUAL(expected[i], retryDelayS(i));
    TEST_ASSERT_EQUAL(60, retryDelayS(1000000));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_audio_packet_matches_the_documented_bytes);
    RUN_TEST(test_state_packet_matches_the_documented_bytes);
    RUN_TEST(test_the_machine_comes_before_the_microphone);
    RUN_TEST(test_filter_removes_the_offset_and_keeps_the_voice);
    RUN_TEST(test_filter_clamps_instead_of_wrapping);
    RUN_TEST(test_constant_input_is_reported_as_flat_silence);
    RUN_TEST(test_queue_keeps_the_newest_five_in_order);
    RUN_TEST(test_attempts_get_rarer_but_never_stop);
    return UNITY_END();
}
