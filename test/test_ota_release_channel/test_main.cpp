#include "ReleaseChannel.h"
#include <unity.h>

void setUp() {}
void tearDown() {}

void builds_asset_directory_for_each_channel() {
    const auto display = gm_ota::stableRelease(false, "https://github.com/rico-x/GemilaiMate-Firmware/releases/tag/gemilaimate-v1.10.1");
    const auto controller = gm_ota::stableRelease(true, "https://github.com/jniebuhr/gaggimate/releases/tag/v1.10.2");
    TEST_ASSERT_TRUE(display.has_value());
    TEST_ASSERT_TRUE(controller.has_value());
    TEST_ASSERT_EQUAL_STRING("1.10.1", display->version.c_str());
    TEST_ASSERT_EQUAL_STRING("https://github.com/rico-x/GemilaiMate-Firmware/releases/download/gemilaimate-v1.10.1/",
                             display->directory.c_str());
    TEST_ASSERT_EQUAL_STRING("1.10.2", controller->version.c_str());
    TEST_ASSERT_EQUAL_STRING("https://github.com/jniebuhr/gaggimate/releases/download/v1.10.2/", controller->directory.c_str());
}

void rejects_wrong_repository_or_display_namespace() {
    TEST_ASSERT_FALSE(gm_ota::stableRelease(false, "https://github.com/jniebuhr/gaggimate/releases/tag/v1.10.2"));
    TEST_ASSERT_FALSE(gm_ota::stableRelease(true, "https://github.com/rico-x/GemilaiMate-Firmware/releases/tag/gemilaimate-v1.10.1"));
    TEST_ASSERT_FALSE(gm_ota::stableRelease(false, "https://github.com/rico-x/GemilaiMate-Firmware/releases/tag/v1.10.1"));
    TEST_ASSERT_FALSE(gm_ota::stableRelease(false, "https://github.com/rico-x/GemilaiMate-Firmware/releases/tag/gemilaimate-v1.10.1-rc.1"));
}

void rejects_missing_or_malformed_versions() {
    TEST_ASSERT_FALSE(gm_ota::stableRelease(false, ""));
    for (const char *version : {"", "1.10", "1.10.2.3", "1.010.2", "1.10.2?x", "1.10.2/path", ".."}) {
        const auto url = std::string(gm_ota::controllerReleases) + "tag/v" + version;
        TEST_ASSERT_FALSE(gm_ota::stableRelease(true, url));
    }
}

void limits_controller_to_supported_series() {
    for (const char *version : {"1.10.0", "1.10.2", "v1.10.3", "1.10.0-12-gabc1234"})
        TEST_ASSERT_TRUE_MESSAGE(gm_ota::compatibleController(version), version);
    for (const char *version : {"", "v", "1.11.0", "1.100.0", "2.10.0", "11.10.0", "1.1"})
        TEST_ASSERT_FALSE_MESSAGE(gm_ota::compatibleController(version), version);
}

void nightly_follows_each_repository() {
    TEST_ASSERT_EQUAL_STRING("https://github.com/rico-x/GemilaiMate-Firmware/releases/download/gemilaimate-nightly/",
                             gm_ota::nightlyDirectory(false).c_str());
    TEST_ASSERT_EQUAL_STRING("https://github.com/jniebuhr/gaggimate/releases/download/nightly/",
                             gm_ota::nightlyDirectory(true).c_str());
}

void vanilla_rollback_targets_supported_gaggimate_release() {
    TEST_ASSERT_TRUE(gm_ota::compatibleController(gm_ota::vanillaBaseVersion));
    TEST_ASSERT_EQUAL_STRING("https://github.com/jniebuhr/gaggimate/releases/download/v1.10.0/",
                             gm_ota::releaseDirectory(true, gm_ota::vanillaBaseVersion).c_str());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(builds_asset_directory_for_each_channel);
    RUN_TEST(rejects_wrong_repository_or_display_namespace);
    RUN_TEST(rejects_missing_or_malformed_versions);
    RUN_TEST(limits_controller_to_supported_series);
    RUN_TEST(nightly_follows_each_repository);
    RUN_TEST(vanilla_rollback_targets_supported_gaggimate_release);
    return UNITY_END();
}
