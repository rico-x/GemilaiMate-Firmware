#include "GitHubReleaseList.h"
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
    for (const char *version : {"", "v", "1.11.0", "1.100.0", "2.10.0", "11.10.0", "1.1"})
        TEST_ASSERT_TRUE_MESSAGE(gm_ota::checkController(version) == gm_ota::ControllerCheck::OutsideSeries, version);
}

void installs_only_controllers_with_a_verified_protocol() {
    for (const char *version : {"1.10.0", "v1.10.0", "1.10.0-11-g459b16fc"})
        TEST_ASSERT_TRUE_MESSAGE(gm_ota::compatibleController(version), version);
    // Same series, but nobody read the protocol of these images: not installable.
    for (const char *version : {"1.10.1", "v1.10.2", "1.10.0-12-gabc1234"}) {
        TEST_ASSERT_TRUE_MESSAGE(gm_ota::checkController(version) == gm_ota::ControllerCheck::UnknownProtocol, version);
        TEST_ASSERT_FALSE_MESSAGE(gm_ota::compatibleController(version), version);
    }
    const gm_ota::VerifiedController list[] = {
        {"1.10.3", 17, "0000000000000000000000000000000000000000000000000000000000000000"},
        {"1.10.4", gm_ota::controllerProtocol, "1111111111111111111111111111111111111111111111111111111111111111"},
    };
    TEST_ASSERT_TRUE(gm_ota::checkController("1.10.3", std::begin(list), std::end(list)) ==
                     gm_ota::ControllerCheck::OtherProtocol);
    TEST_ASSERT_TRUE(gm_ota::checkController("v1.10.4", std::begin(list), std::end(list)) ==
                     gm_ota::ControllerCheck::Compatible);
    TEST_ASSERT_TRUE(gm_ota::checkController("1.10.5", std::begin(list), std::end(list)) ==
                     gm_ota::ControllerCheck::UnknownProtocol);
}

void verified_controllers_pin_an_image() {
    for (const auto &verified : gm_ota::verifiedControllers) {
        TEST_ASSERT_TRUE(gm_ota::inControllerSeries(verified.version));
        TEST_ASSERT_TRUE(gm_ota::isSha256(verified.sha256));
        TEST_ASSERT_EQUAL_UINT32(gm_ota::controllerProtocol, verified.protocol);
    }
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

gm_ota::PublishedRelease published(const char *tag, std::vector<std::string> assets, bool prerelease = false,
                                   bool draft = false) {
    return gm_ota::PublishedRelease{tag, prerelease, draft, std::move(assets)};
}

void vanilla_rollback_picks_newest_release_of_the_series() {
    const std::string display = "display-firmware.bin";
    const std::vector<gm_ota::PublishedRelease> releases = {
        published("v1.11.0", {display}),
        published("nightly", {display}, true),
        published("v1.10.3", {display}, false, true), // draft
        published("v1.10.2-rc.1", {display}),
        published("v1.10.2", {"board-firmware.bin"}),  // no image for this display
        published("v1.10.1", {"board-firmware.bin", display}),
        published("v1.10.0", {display}),
        published("v1.9.0", {display}),
    };
    TEST_ASSERT_EQUAL_STRING("1.10.1", gm_ota::vanillaVersion(releases, display).c_str());
    TEST_ASSERT_EQUAL_STRING("1.10.0", gm_ota::vanillaVersion(releases, "display-headless-8m-firmware.bin").c_str());
    TEST_ASSERT_EQUAL_STRING("1.10.0", gm_ota::vanillaVersion({}, display).c_str());
}

void parses_github_release_list() {
    const std::string body = R"([
      {"url":"x","tag_name":"v1.11.0","draft":false,"prerelease":false,"body":"Notes with \"quotes\" and a long text",
       "author":{"login":"jniebuhr"},"assets":[{"name":"display-firmware.bin","size":1,"digest":"sha256:ab"}]},
      {"tag_name":"nightly","draft":false,"prerelease":true,"assets":[]},
      {"tag_name":"v1.10.1","draft":false,"prerelease":false,
       "assets":[{"name":"board-firmware.bin"},{"name":"display-firmware.bin","uploader":{"login":"x"}}]}
    ])";
    const auto releases = gm_ota::parseReleaseList(body);
    TEST_ASSERT_TRUE(releases.has_value());
    TEST_ASSERT_EQUAL_UINT32(3, releases->size());
    TEST_ASSERT_EQUAL_STRING("v1.11.0", (*releases)[0].tag.c_str());
    TEST_ASSERT_TRUE((*releases)[1].prerelease);
    TEST_ASSERT_EQUAL_UINT32(2, (*releases)[2].assets.size());
    TEST_ASSERT_EQUAL_STRING("display-firmware.bin", (*releases)[2].assets[1].c_str());
    TEST_ASSERT_EQUAL_STRING("1.10.1", gm_ota::vanillaVersion(*releases, "display-firmware.bin").c_str());
    TEST_ASSERT_FALSE(gm_ota::parseReleaseList(std::string(R"({"message":"API rate limit exceeded"})")).has_value());
    TEST_ASSERT_FALSE(gm_ota::parseReleaseList(std::string("[{")).has_value());
}

constexpr char SHA_A[] = "a3c1f0d2e4b5968778695a4b3c2d1e0f0123456789abcdef0123456789abcdef";
constexpr char SHA_B[] = "0f1e2d3c4b5a69788796a5b4c3d2e1f0fedcba9876543210fedcba9876543210";

void reads_display_manifest() {
    const std::string manifest = std::string("version v1.10.0-9-ge0dddc63\r\n") +
                                 "file gemilaimate-display-firmware.bin 3982800 " + SHA_A + "\n" +
                                 "file gemilaimate-headless-firmware.bin 3082592 " + SHA_B + "\n";
    const auto display = gm_ota::manifestEntry(manifest, "gemilaimate-display-firmware.bin");
    TEST_ASSERT_TRUE(display.has_value());
    TEST_ASSERT_EQUAL_STRING("1.10.0-9-ge0dddc63", display->version.c_str());
    TEST_ASSERT_EQUAL_UINT32(3982800, display->size);
    TEST_ASSERT_EQUAL_STRING(SHA_A, display->sha256.c_str());
    TEST_ASSERT_EQUAL_STRING(SHA_B,
                             gm_ota::manifestEntry(manifest, "gemilaimate-headless-firmware.bin")->sha256.c_str());
    TEST_ASSERT_FALSE(gm_ota::manifestEntry(manifest, "gemilaimate-headless-8m-firmware.bin").has_value());
}

void rejects_malformed_manifests() {
    const std::string file = std::string("file a.bin 10 ") + SHA_A + "\n";
    for (const std::string &manifest : std::vector<std::string>{
             file,                                                                // no version
             "version v1.0.0\n",                                                  // no file
             "version 1.0.0\n" + file,                                            // version without v
             "version v1.0.0\nversion v1.0.1\n" + file,                           // two versions
             "version v1.0.0\n" + file + file,                                    // two entries for the asset
             "version v1.0.0\nfile a.bin 10 " + std::string(SHA_A).substr(1) + "\n", // short hash
             "version v1.0.0\nfile a.bin ten " + std::string(SHA_A) + "\n",          // bad size
             "version v1.0.0\n" + file + "signature xyz\n",                       // unknown line
             "version v1.0.0/../x\n" + file,                                     // unsafe version
         })
        TEST_ASSERT_FALSE_MESSAGE(gm_ota::manifestEntry(manifest, "a.bin").has_value(), manifest.c_str());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(builds_asset_directory_for_each_channel);
    RUN_TEST(rejects_wrong_repository_or_display_namespace);
    RUN_TEST(rejects_missing_or_malformed_versions);
    RUN_TEST(limits_controller_to_supported_series);
    RUN_TEST(installs_only_controllers_with_a_verified_protocol);
    RUN_TEST(verified_controllers_pin_an_image);
    RUN_TEST(nightly_follows_each_repository);
    RUN_TEST(vanilla_rollback_targets_supported_gaggimate_release);
    RUN_TEST(vanilla_rollback_picks_newest_release_of_the_series);
    RUN_TEST(parses_github_release_list);
    RUN_TEST(reads_display_manifest);
    RUN_TEST(rejects_malformed_manifests);
    return UNITY_END();
}
