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

int main() {
    UNITY_BEGIN();
    RUN_TEST(builds_asset_directory_for_each_channel);
    RUN_TEST(rejects_wrong_repository_or_display_namespace);
    RUN_TEST(rejects_missing_or_malformed_versions);
    return UNITY_END();
}
