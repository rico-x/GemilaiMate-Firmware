#pragma once

#include <array>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gm_ota {
inline constexpr std::string_view displayReleases = "https://github.com/rico-x/GemilaiMate-Firmware/releases/";
inline constexpr std::string_view controllerReleases = "https://github.com/jniebuhr/gaggimate/releases/";
inline constexpr std::string_view displayTagPrefix = "gemilaimate-v";
// Pre-releases that a nightly workflow keeps moving, each with a version.txt next to the firmware.
inline constexpr std::string_view displayNightlyTag = "gemilaimate-nightly";
inline constexpr std::string_view controllerNightlyTag = "nightly";

// Two builds exist for the same controller boards: GaggiMate's and GemilaiMate's own (env:controller), published next to
// the display images. The controller gets updates of the build it runs; going over to the other one is a separate
// choice. The own build has a manifest of its own, as displays up to v1.10.3 refuse a manifest.txt with a line they do
// not know:
//   version v1.10.4
//   protocol 16
//   file gemilaimate-controller-firmware.bin 759712 <64 hex digits SHA-256>
inline constexpr std::string_view officialControllerAsset = "board-firmware.bin";
inline constexpr std::string_view ownControllerAsset = "gemilaimate-controller-firmware.bin";
inline constexpr std::string_view ownControllerManifest = "controller-manifest.txt";

inline std::string nightlyDirectory(bool controller) {
    return std::string(controller ? controllerReleases : displayReleases) + "download/" +
           std::string(controller ? controllerNightlyTag : displayNightlyTag) + "/";
}

// The upstream series this display was built against and the BLE protocol it speaks. After rebasing onto a new
// GaggiMate release, update both values and verifiedControllers; GitHubOTA.cpp fails the build while the protocol
// differs.
inline constexpr std::string_view controllerSeries = "1.10.";
inline constexpr uint32_t controllerProtocol = 16;

// GaggiMate publishes no BLE protocol with its releases, so the display only installs controller images listed here.
// Each protocol was read from the GaggiMate source of that exact build and the SHA-256 is the one of its
// board-firmware.bin, so a replaced or newer image is never installed under the listed version.
// scripts/controller_protocols.py checks the entries and prints new ones.
struct VerifiedController {
    std::string_view version;
    uint32_t protocol;
    std::string_view sha256;
};
inline constexpr VerifiedController verifiedControllers[] = {
    {"1.10.0", 16, "bdb1382f08dc285abface6ceeb498abecb177e21a617f0a8a9efc9783cb6b5fa"},
    {"1.10.0-11-g459b16fc", 16, "831b835b1e328d40971fed6f7b801a0d927163918f3d76015da4e8f80ada2971"}, // nightly
};

enum class ControllerCheck : uint8_t {
    Compatible,      // listed with this display's protocol
    OutsideSeries,   // another GaggiMate series
    UnknownProtocol, // this series, but the protocol of this image was never checked
    OtherProtocol,   // this series, checked, and it speaks another protocol
};

// Rolling a display back to the official firmware: the newest stable GaggiMate release of the supported series
// with an image for this display, or the release this fork is based on while the release list is out of reach.
inline constexpr std::string_view vanillaBaseVersion = "1.10.0";

inline std::string releaseDirectory(bool controller, std::string_view version) {
    return std::string(controller ? controllerReleases : displayReleases) + "download/" +
           std::string(controller ? "v" : displayTagPrefix) + std::string(version) + "/";
}

inline std::string_view withoutV(std::string_view version) {
    if (!version.empty() && version.front() == 'v')
        version.remove_prefix(1);
    return version;
}

inline bool inControllerSeries(std::string_view version) {
    version = withoutV(version);
    return version.substr(0, controllerSeries.size()) == controllerSeries;
}

inline const VerifiedController *findVerifiedController(std::string_view version,
                                                        const VerifiedController *first = std::begin(verifiedControllers),
                                                        const VerifiedController *last = std::end(verifiedControllers)) {
    version = withoutV(version);
    for (auto it = first; it != last; ++it)
        if (it->version == version)
            return it;
    return nullptr;
}

inline ControllerCheck checkController(std::string_view version,
                                       const VerifiedController *first = std::begin(verifiedControllers),
                                       const VerifiedController *last = std::end(verifiedControllers)) {
    if (!inControllerSeries(version))
        return ControllerCheck::OutsideSeries;
    const auto *verified = findVerifiedController(version, first, last);
    if (!verified)
        return ControllerCheck::UnknownProtocol;
    return verified->protocol == controllerProtocol ? ControllerCheck::Compatible : ControllerCheck::OtherProtocol;
}

inline bool compatibleController(std::string_view version) {
    return checkController(version) == ControllerCheck::Compatible;
}

// Strict "X.Y.Z": decimal fields without leading zeros.
inline std::optional<std::array<uint32_t, 3>> parseVersionCore(std::string_view core) {
    std::array<uint32_t, 3> fields{};
    for (int field = 0; field < 3; ++field) {
        const auto dot = core.find('.');
        const auto number = core.substr(0, dot);
        if (number.empty() || number.size() > 9 || number.find_first_not_of("0123456789") != std::string_view::npos ||
            (number.size() > 1 && number.front() == '0') || (dot == std::string_view::npos) != (field == 2))
            return std::nullopt;
        fields[field] = static_cast<uint32_t>(std::stoul(std::string(number)));
        if (field < 2)
            core.remove_prefix(dot + 1);
    }
    return fields;
}

// Taking a controller back from the GemilaiMate build: the newest listed GaggiMate release with this display's protocol.
// Releases only: a listed nightly image is gone as soon as GaggiMate builds the next one.
inline const VerifiedController *officialControllerRelease(const VerifiedController *first = std::begin(verifiedControllers),
                                                           const VerifiedController *last = std::end(verifiedControllers)) {
    const VerifiedController *best = nullptr;
    for (auto it = first; it != last; ++it) {
        const auto core = parseVersionCore(it->version);
        if (core && it->protocol == controllerProtocol && (!best || *core > *parseVersionCore(best->version)))
            best = it;
    }
    return best;
}

// GM-307: the controller holds a gear pump at the minimum power from PumpSettings field 13. Official 1.10.0 skips the
// field. GaggiMate master has it from 459b16fc, which git describe names 1.10.0-11; master is linear, so later nightly
// builds and every release after 1.10.0 keep it. Unknown version formats (a simulator, a custom build) count as missing.
inline constexpr std::array<uint32_t, 3> minPumpPowerRelease = {1, 10, 0};
inline constexpr uint32_t minPumpPowerCommits = 11;
inline bool controllerHasMinPumpPower(std::string_view version) {
    version = withoutV(version);
    const auto dash = version.find('-');
    const auto core = parseVersionCore(version.substr(0, dash));
    if (!core)
        return false;
    uint32_t commits = 0;
    if (dash != std::string_view::npos) {
        // "N-g<sha>" with an optional "-dirty" from git describe
        const auto describe = version.substr(dash + 1);
        const auto gap = describe.find('-');
        const auto count = describe.substr(0, gap);
        if (count.empty() || count.size() > 9 || count.find_first_not_of("0123456789") != std::string_view::npos ||
            gap == std::string_view::npos || describe.substr(gap + 1, 1) != "g")
            return false;
        commits = static_cast<uint32_t>(std::stoul(std::string(count)));
    }
    if (*core != minPumpPowerRelease)
        return *core > minPumpPowerRelease;
    return commits >= minPumpPowerCommits;
}

// The update the user chose is still the one on offer: same version and same SHA-256. Every offer carries a hash
// (display: manifest.txt, controller: verifiedControllers); one without is never installed.
inline bool sameOffer(std::string_view offeredVersion, std::string_view offeredSha256, std::string_view chosenVersion,
                      std::string_view chosenSha256) {
    return !offeredVersion.empty() && !offeredSha256.empty() && offeredVersion == chosenVersion &&
           offeredSha256 == chosenSha256;
}

// GitHub's release list, reduced to what the rollback needs.
struct PublishedRelease {
    std::string tag;
    bool prerelease = false;
    bool draft = false;
    std::vector<std::string> assets;
};

// The newest stable GaggiMate release of the supported series that ships `asset`, the official image of this
// display variant; the fork's base release when the list has none.
inline std::string vanillaVersion(const std::vector<PublishedRelease> &releases, std::string_view asset) {
    std::string best(vanillaBaseVersion);
    auto bestCore = parseVersionCore(best);
    for (const auto &release : releases) {
        if (release.prerelease || release.draft || release.tag.size() < 2 || release.tag.front() != 'v')
            continue;
        const auto version = std::string_view(release.tag).substr(1);
        const auto core = parseVersionCore(version);
        if (!core || !inControllerSeries(version) || (bestCore && *core <= *bestCore))
            continue;
        bool shipsAsset = false;
        for (const auto &name : release.assets)
            shipsAsset = shipsAsset || name == asset;
        if (shipsAsset) {
            best = std::string(version);
            bestCore = core;
        }
    }
    return best;
}

// manifest.txt next to the GemilaiMate display images ties a build to the exact bytes of each image:
//   version v1.10.0-9-ge0dddc63
//   file gemilaimate-display-firmware.bin 3982800 <64 hex digits SHA-256>
struct ManifestEntry {
    std::string version; // without the leading "v"
    uint32_t size = 0;
    std::string sha256;
    std::optional<uint32_t> protocol; // controller-manifest.txt only
};

inline bool isSha256(std::string_view hex) {
    return hex.size() == 64 && hex.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

inline std::optional<ManifestEntry> manifestEntry(std::string_view text, std::string_view asset) {
    std::optional<std::string> version;
    std::optional<uint32_t> protocol;
    std::optional<ManifestEntry> file;
    while (!text.empty()) {
        const auto end = text.find('\n');
        auto line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        if (line.empty())
            continue;
        const auto space = line.find(' ');
        const auto key = line.substr(0, space);
        const auto value = space == std::string_view::npos ? std::string_view() : line.substr(space + 1);
        if (key == "version") {
            if (version || value.size() < 2 || value.front() != 'v' || value.size() > 64 ||
                value.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.-+", 1) !=
                    std::string_view::npos)
                return std::nullopt;
            version = std::string(value.substr(1));
        } else if (key == "protocol") {
            if (protocol || value.empty() || value.size() > 4 || value.find_first_not_of("0123456789") != std::string_view::npos)
                return std::nullopt;
            protocol = static_cast<uint32_t>(std::stoul(std::string(value)));
        } else if (key == "file") {
            const auto first = value.find(' ');
            const auto second = first == std::string_view::npos ? first : value.find(' ', first + 1);
            if (second == std::string_view::npos)
                return std::nullopt;
            const auto name = value.substr(0, first);
            const auto size = value.substr(first + 1, second - first - 1);
            const auto sha256 = value.substr(second + 1);
            if (size.empty() || size.size() > 9 || size.find_first_not_of("0123456789") != std::string_view::npos ||
                !isSha256(sha256))
                return std::nullopt;
            if (name == asset) {
                if (file)
                    return std::nullopt;
                file = ManifestEntry{{}, static_cast<uint32_t>(std::stoul(std::string(size))), std::string(sha256)};
            }
        } else {
            return std::nullopt;
        }
    }
    if (!version || !file)
        return std::nullopt;
    file->version = *version;
    file->protocol = protocol;
    return file;
}

// The display build a release offers, from its manifest.txt (empty when it could not be read). Stable and nightly
// alike: without a manifest entry for the asset there is no SHA-256 to check the image against, so no offer. A stable
// release's manifest must name the release's own version.
inline std::optional<ManifestEntry> displayOffer(std::string_view manifest, std::string_view asset, bool nightly,
                                                 std::string_view releaseVersion) {
    auto entry = manifestEntry(manifest, asset);
    if (!entry || (!nightly && entry->version != releaseVersion))
        return std::nullopt;
    return entry;
}

// The GemilaiMate controller build next to that display release, from its controller-manifest.txt, under the same rules.
// Without a protocol it is no offer: nothing would tell whether the display can still talk to the controller after it.
inline std::optional<ManifestEntry> ownControllerOffer(std::string_view manifest, bool nightly, std::string_view releaseVersion) {
    auto entry = displayOffer(manifest, ownControllerAsset, nightly, releaseVersion);
    if (!entry || !entry->protocol)
        return std::nullopt;
    return entry;
}

struct ReleaseLocation {
    std::string version;
    std::string directory;
};

// GitHub's "latest" redirect must stay within the requested repository and tag namespace.
inline std::optional<ReleaseLocation> stableRelease(bool controller, std::string_view redirect) {
    const auto base = controller ? controllerReleases : displayReleases;
    const auto tagPrefix = controller ? std::string_view("v") : displayTagPrefix;
    const auto locationPrefix = std::string(base) + "tag/" + std::string(tagPrefix);
    if (redirect.substr(0, locationPrefix.size()) != locationPrefix)
        return std::nullopt;
    const auto version = redirect.substr(locationPrefix.size());
    if (version.empty() || version.size() > 64 ||
        version.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.-+") != std::string_view::npos)
        return std::nullopt;
    const auto core = version.substr(0, version.find_first_of("-+"));
    if (!parseVersionCore(core))
        return std::nullopt;
    if (!controller && core != version)
        return std::nullopt;
    return ReleaseLocation{std::string(version),
                           std::string(base) + "download/" + std::string(tagPrefix) + std::string(version) + "/"};
}
} // namespace gm_ota
