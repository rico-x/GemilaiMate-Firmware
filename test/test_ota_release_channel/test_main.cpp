#include "ChunkReader.h"
#include "DisplayImageTarget.h"
#include "GitHubReleaseList.h"
#include "ReleaseChannel.h"
#include <algorithm>
#include <cstring>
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

void minimum_pump_power_needs_gm307_controller() {
    for (const char *version : {"1.10.0-11-g459b16fc", "v1.10.0-12-gabc1234", "1.10.0-12-gabc1234-dirty", "1.10.1", "v1.11.0", "2.0.0"})
        TEST_ASSERT_TRUE_MESSAGE(gm_ota::controllerHasMinPumpPower(version), version);
    for (const char *version : {"1.10.0", "v1.10.0", "1.10.0-10-gf61198fa", "1.9.9", "1.9.9-40-g0123abc", "sim-3.0", "", "v",
                                "1.10.0-x-g459b16fc", "1.10.0-11", "1.10.0-11-459b16fc", "1.10"})
        TEST_ASSERT_FALSE_MESSAGE(gm_ota::controllerHasMinPumpPower(version), version);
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

// A connection that delivers its body in bursts, with nothing to read for a while before each of them.
struct BurstSource {
    std::string body;
    size_t burst;
    uint32_t silence;       // reads of available() without data before each burst
    bool staysOpen = false; // a stalled connection: no more data, but no end either
    size_t sent = 0, ready = 0;
    uint32_t waited = 0;

    int available() {
        if (ready == 0 && sent < body.size() && ++waited > silence) {
            ready = std::min(burst, body.size() - sent);
            waited = 0;
        }
        return static_cast<int>(ready);
    }
    int read(uint8_t *out, size_t length) {
        const size_t count = std::min(length, ready);
        memcpy(out, body.data() + sent, count);
        sent += count;
        ready -= count;
        return static_cast<int>(count);
    }
    bool connected() const { return staysOpen || sent < body.size(); }
};

void reads_release_list_in_chunks_with_pauses() {
    const std::string notes(20000, 'x');
    const std::string body = R"([{"tag_name":"v1.10.1","draft":false,"prerelease":false,"body":")" + notes +
                             R"(","assets":[{"name":"display-firmware.bin"}]}])";
    uint32_t pauses = 0;
    BurstSource source{body, 1300, 3};
    gm_ota::ChunkReader reader(source, [&pauses] { ++pauses; });
    const auto releases = gm_ota::parseReleaseList(reader);
    TEST_ASSERT_TRUE(releases.has_value());
    TEST_ASSERT_EQUAL_UINT32(1, releases->size());
    TEST_ASSERT_EQUAL_STRING("display-firmware.bin", (*releases)[0].assets[0].c_str());
    TEST_ASSERT_GREATER_THAN_UINT32(body.size() / 512, pauses); // the core is given away at least once per chunk
}

void release_list_that_stops_halfway_is_not_used() {
    const std::string half = R"([{"tag_name":"v1.10.1","draft":false,)";
    uint32_t pauses = 0;
    const auto pause = [&pauses] { ++pauses; };
    BurstSource closed{half, 10, 0};
    gm_ota::ChunkReader fromClosed(closed, pause);
    TEST_ASSERT_FALSE(gm_ota::parseReleaseList(fromClosed).has_value());

    pauses = 0;
    BurstSource stalled{half, 10, 0, true};
    gm_ota::ChunkReader fromStalled(stalled, pause);
    TEST_ASSERT_FALSE(gm_ota::parseReleaseList(fromStalled).has_value());
    TEST_ASSERT_LESS_THAN_UINT32(2 * decltype(fromStalled)::MAX_IDLE_PAUSES, pauses); // gives up, never waits forever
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

void offers_display_only_with_a_checked_manifest() {
    const std::string asset = "gemilaimate-display-firmware.bin";
    const std::string manifest = "version v1.10.1\nfile " + asset + " 3982800 " + SHA_A + "\n";
    // manifest.txt not loaded: neither a stable nor a nightly build is offered.
    TEST_ASSERT_FALSE(gm_ota::displayOffer("", asset, false, "1.10.1").has_value());
    TEST_ASSERT_FALSE(gm_ota::displayOffer("", asset, true, "").has_value());
    const auto stable = gm_ota::displayOffer(manifest, asset, false, "1.10.1");
    TEST_ASSERT_TRUE(stable.has_value());
    TEST_ASSERT_EQUAL_STRING(SHA_A, stable->sha256.c_str());
    TEST_ASSERT_FALSE(gm_ota::displayOffer(manifest, asset, false, "1.10.2").has_value()); // another release's manifest
    TEST_ASSERT_FALSE(gm_ota::displayOffer(manifest, "gemilaimate-headless-firmware.bin", false, "1.10.1").has_value());
    TEST_ASSERT_EQUAL_STRING("1.10.1", gm_ota::displayOffer(manifest, asset, true, "")->version.c_str());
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

// The GemilaiMate controller build has its own manifest: a protocol line in manifest.txt would take the updates away from
// displays up to v1.10.3, which refuse unknown lines.
void own_controller_needs_a_manifest_with_a_protocol() {
    const std::string file = std::string("file gemilaimate-controller-firmware.bin 759712 ") + SHA_A + "\n";
    const auto stable = gm_ota::ownControllerOffer("version v1.10.4\nprotocol 16\n" + file, false, "1.10.4");
    TEST_ASSERT_TRUE(stable.has_value());
    TEST_ASSERT_EQUAL_STRING("1.10.4", stable->version.c_str());
    TEST_ASSERT_EQUAL_STRING(SHA_A, stable->sha256.c_str());
    TEST_ASSERT_EQUAL_UINT32(16, *stable->protocol);
    const auto nightly = gm_ota::ownControllerOffer("version v1.10.3-30-gaaaaaaaa\nprotocol 17\n" + file, true, "");
    TEST_ASSERT_TRUE(nightly.has_value()); // read, but the display does not install another protocol
    TEST_ASSERT_NOT_EQUAL(gm_ota::controllerProtocol, *nightly->protocol);

    TEST_ASSERT_FALSE(gm_ota::ownControllerOffer("", false, "1.10.3").has_value()); // a release without a controller
    TEST_ASSERT_FALSE(gm_ota::ownControllerOffer("version v1.10.4\n" + file, false, "1.10.4").has_value());
    TEST_ASSERT_FALSE(gm_ota::ownControllerOffer("version v1.10.4\nprotocol 16\n" + file, false, "1.10.5").has_value());
    for (const char *protocol : {"protocol", "protocol ", "protocol x", "protocol 16 17", "protocol 99999", "protocol 16\nprotocol 16"})
        TEST_ASSERT_FALSE_MESSAGE(
            gm_ota::ownControllerOffer(std::string("version v1.10.4\n") + protocol + "\n" + file, false, "1.10.4").has_value(),
            protocol);
    TEST_ASSERT_FALSE(gm_ota::manifestEntry("version v1.10.4\n" + file, "gemilaimate-controller-firmware.bin")->protocol.has_value());
}

void controller_goes_back_to_the_newest_listed_release() {
    using gm_ota::VerifiedController;
    const VerifiedController list[] = {
        {"1.10.0", 16, SHA_A}, {"1.10.10", 16, SHA_B}, {"1.10.2", 16, SHA_A}, {"1.10.11-3-gaaaaaaaa", 16, SHA_A}, {"1.11.0", 17, SHA_A}};
    const auto *best = gm_ota::officialControllerRelease(std::begin(list), std::end(list));
    TEST_ASSERT_NOT_NULL(best); // no nightly (its image is gone after the next build) and no other protocol
    TEST_ASSERT_TRUE(best->version == "1.10.10");
    TEST_ASSERT_NULL(gm_ota::officialControllerRelease(std::begin(list) + 3, std::end(list)));
    // The list this display ships with always leaves a way back.
    const auto *shipped = gm_ota::officialControllerRelease();
    TEST_ASSERT_NOT_NULL(shipped);
    TEST_ASSERT_TRUE(gm_ota::compatibleController(shipped->version));
    TEST_ASSERT_TRUE(gm_ota::isSha256(shipped->sha256));
}

void installs_only_the_offer_chosen() {
    const char *a = "1111111111111111111111111111111111111111111111111111111111111111";
    const char *b = "2222222222222222222222222222222222222222222222222222222222222222";
    TEST_ASSERT_TRUE(gm_ota::sameOffer("v1.10.0-9-gaaaaaaaa", a, "v1.10.0-9-gaaaaaaaa", a));
    // B replaced A between the offer shown and the install: refused, whether the version or only the image changed.
    TEST_ASSERT_FALSE(gm_ota::sameOffer("v1.10.0-10-gbbbbbbbb", b, "v1.10.0-9-gaaaaaaaa", a));
    TEST_ASSERT_FALSE(gm_ota::sameOffer("v1.10.0-9-gaaaaaaaa", b, "v1.10.0-9-gaaaaaaaa", a));
    TEST_ASSERT_FALSE(gm_ota::sameOffer("v1.10.0-9-gaaaaaaaa", a, "v1.10.0-9-gaaaaaaaa", ""));
    TEST_ASSERT_FALSE(gm_ota::sameOffer("", "", "", ""));
    TEST_ASSERT_FALSE(gm_ota::sameOffer("1.10.1", "", "1.10.1", "")); // no hash, no install
}

void follows_github_next_page_links() {
    TEST_ASSERT_EQUAL_STRING(
        "https://api.github.com/repositories/876327247/releases?per_page=30&page=2",
        gm_ota::nextPageUrl(R"(<https://api.github.com/repositories/876327247/releases?per_page=30&page=2>; rel="next", )"
                            R"(<https://api.github.com/repositories/876327247/releases?per_page=30&page=3>; rel="last")")
            .c_str());
    TEST_ASSERT_EQUAL_STRING(
        "https://api.github.com/repositories/1/releases?page=3",
        gm_ota::nextPageUrl(R"(<https://api.github.com/repositories/1/releases?page=1>; rel="prev", )"
                            R"(<https://api.github.com/repositories/1/releases?page=3>; rel="next")")
            .c_str());
    TEST_ASSERT_EQUAL_STRING("", gm_ota::nextPageUrl(R"(<https://api.github.com/repositories/1/releases?page=1>; rel="first", )"
                                                     R"(<https://api.github.com/repositories/1/releases?page=2>; rel="prev")")
                                     .c_str());
    TEST_ASSERT_EQUAL_STRING("", gm_ota::nextPageUrl("").c_str());
    TEST_ASSERT_EQUAL_STRING("", gm_ota::nextPageUrl(R"(<https://example.com/releases?page=2>; rel="next")").c_str());
}

void vanilla_rollback_reads_every_page() {
    const std::string display = "display-firmware.bin";
    const std::string first = "https://api.github.com/repos/jniebuhr/gaggimate/releases?per_page=30";
    const std::string second = "https://api.github.com/repositories/876327247/releases?per_page=30&page=2";
    // Newer, unsuitable releases fill the first page; the one that fits is on the second.
    std::vector<std::string> requested;
    const auto pages = [&](const std::string &url) -> std::optional<gm_ota::ReleasePage> {
        requested.push_back(url);
        if (url == first)
            return gm_ota::ReleasePage{{published("v1.12.0", {display}), published("nightly", {display}, true),
                                        published("v1.11.0", {display}), published("v1.10.2", {"board-firmware.bin"})},
                                       second};
        if (url == second)
            return gm_ota::ReleasePage{{published("v1.10.1", {display}), published("v1.10.0", {display})}, ""};
        return std::nullopt;
    };
    const auto releases = gm_ota::collectReleases(pages, first, 5);
    TEST_ASSERT_TRUE(releases.has_value());
    TEST_ASSERT_EQUAL(2, requested.size());
    TEST_ASSERT_EQUAL_STRING("1.10.1", gm_ota::vanillaVersion(*releases, display).c_str());

    // An unreadable page fails the list, so the caller keeps the target it had (or the base release).
    const auto failing = [&](const std::string &url) -> std::optional<gm_ota::ReleasePage> {
        if (url == first)
            return gm_ota::ReleasePage{{published("v1.11.0", {display})}, second};
        return std::nullopt;
    };
    TEST_ASSERT_FALSE(gm_ota::collectReleases(failing, first, 5).has_value());

    // A page that keeps pointing on stops at the cap.
    size_t calls = 0;
    const auto endless = [&](const std::string &) -> std::optional<gm_ota::ReleasePage> {
        ++calls;
        return gm_ota::ReleasePage{{}, second};
    };
    TEST_ASSERT_TRUE(gm_ota::collectReleases(endless, first, 5).has_value());
    TEST_ASSERT_EQUAL(5, calls);
}

// Image target descriptor (DisplayImageTarget.h): marked boards and the others never take each other's images.
void display_image_target_blocks_cross_installs() {
    uint8_t unmarked[gm_ota::IMAGE_TARGET_SIZE] = {}; // LilyGo/AMOLED/Waveshare, headless, official GaggiMate
    uint8_t guition[gm_ota::IMAGE_TARGET_SIZE] = {};
    std::memcpy(guition, gm_ota::GUITION_JC3636W518C_TARGET, sizeof(gm_ota::GUITION_JC3636W518C_TARGET));
    uint8_t compact[gm_ota::IMAGE_TARGET_SIZE] = {};
    std::memcpy(compact, gm_ota::COMPACT_STANDALONE_TARGET, sizeof(gm_ota::COMPACT_STANDALONE_TARGET));
    const char *const devices[] = {nullptr, gm_ota::GUITION_JC3636W518C_TARGET, gm_ota::COMPACT_STANDALONE_TARGET};
    const uint8_t *const images[] = {unmarked, guition, compact};
    for (size_t device = 0; device < 3; ++device)
        for (size_t image = 0; image < 3; ++image)
            TEST_ASSERT_EQUAL(device == image, gm_ota::imageFitsDevice(images[image], gm_ota::IMAGE_TARGET_SIZE, devices[device]));
    TEST_ASSERT_NULL(gm_ota::DEVICE_TARGET); // this build is unmarked
    // Whatever an unmarked image has at that offset (its own rodata) is no marker of a marked board.
    uint8_t other[gm_ota::IMAGE_TARGET_SIZE];
    std::memset(other, 0xA5, sizeof(other));
    TEST_ASSERT_TRUE(gm_ota::imageFitsDevice(other, sizeof(other), nullptr));
    TEST_ASSERT_FALSE(gm_ota::imageFitsDevice(other, sizeof(other), gm_ota::GUITION_JC3636W518C_TARGET));
    guition[sizeof(gm_ota::GUITION_JC3636W518C_TARGET) - 2] = '2'; // another descriptor version: refused by every board
    for (const char *device : devices)
        TEST_ASSERT_FALSE(gm_ota::imageFitsDevice(guition, sizeof(guition), device));
    compact[sizeof(gm_ota::COMPACT_STANDALONE_TARGET) - 1] = 'x'; // a longer name that starts with ours
    TEST_ASSERT_FALSE(gm_ota::imageFitsDevice(compact, sizeof(compact), gm_ota::COMPACT_STANDALONE_TARGET));
    TEST_ASSERT_FALSE(gm_ota::imageFitsDevice(guition, 4, gm_ota::GUITION_JC3636W518C_TARGET)); // short read
}

// Each board finds only its own asset in a manifest that lists all of them.
void display_manifest_offers_each_board_its_asset() {
    const std::string manifest = std::string("version v1.11.0\n") + "file gemilaimate-display-firmware.bin 3982800 " + SHA_A +
                                 "\n" + "file gemilaimate-guition-jc3636w518c-firmware.bin 3891200 " + SHA_B + "\n";
    const auto guition = gm_ota::manifestEntry(manifest, "gemilaimate-guition-jc3636w518c-firmware.bin");
    TEST_ASSERT_TRUE(guition.has_value());
    TEST_ASSERT_EQUAL_STRING(SHA_B, guition->sha256.c_str());
    TEST_ASSERT_EQUAL(3891200, guition->size);
    const auto lilygo = gm_ota::manifestEntry(manifest, "gemilaimate-display-firmware.bin");
    TEST_ASSERT_TRUE(lilygo.has_value());
    TEST_ASSERT_EQUAL_STRING(SHA_A, lilygo->sha256.c_str());
    // Older manifests without the GUITION image offer it nothing instead of another board's image.
    const std::string old = std::string("version v1.10.2\nfile gemilaimate-display-firmware.bin 3982800 ") + SHA_A + "\n";
    TEST_ASSERT_FALSE(gm_ota::manifestEntry(old, "gemilaimate-guition-jc3636w518c-firmware.bin").has_value());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(display_image_target_blocks_cross_installs);
    RUN_TEST(display_manifest_offers_each_board_its_asset);
    RUN_TEST(builds_asset_directory_for_each_channel);
    RUN_TEST(rejects_wrong_repository_or_display_namespace);
    RUN_TEST(rejects_missing_or_malformed_versions);
    RUN_TEST(limits_controller_to_supported_series);
    RUN_TEST(installs_only_controllers_with_a_verified_protocol);
    RUN_TEST(verified_controllers_pin_an_image);
    RUN_TEST(minimum_pump_power_needs_gm307_controller);
    RUN_TEST(nightly_follows_each_repository);
    RUN_TEST(vanilla_rollback_targets_supported_gaggimate_release);
    RUN_TEST(vanilla_rollback_picks_newest_release_of_the_series);
    RUN_TEST(parses_github_release_list);
    RUN_TEST(reads_release_list_in_chunks_with_pauses);
    RUN_TEST(release_list_that_stops_halfway_is_not_used);
    RUN_TEST(reads_display_manifest);
    RUN_TEST(offers_display_only_with_a_checked_manifest);
    RUN_TEST(rejects_malformed_manifests);
    RUN_TEST(own_controller_needs_a_manifest_with_a_protocol);
    RUN_TEST(controller_goes_back_to_the_newest_listed_release);
    RUN_TEST(installs_only_the_offer_chosen);
    RUN_TEST(follows_github_next_page_links);
    RUN_TEST(vanilla_rollback_reads_every_page);
    return UNITY_END();
}
