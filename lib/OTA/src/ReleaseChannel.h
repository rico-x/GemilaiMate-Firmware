#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace gm_ota {
inline constexpr std::string_view displayReleases = "https://github.com/rico-x/GemilaiMate-Firmware/releases/";
inline constexpr std::string_view controllerReleases = "https://github.com/jniebuhr/gaggimate/releases/";
inline constexpr std::string_view displayTagPrefix = "gemilaimate-v";
// Pre-releases that a nightly workflow keeps moving, each with a version.txt next to the firmware.
inline constexpr std::string_view displayNightlyTag = "gemilaimate-nightly";
inline constexpr std::string_view controllerNightlyTag = "nightly";

inline std::string nightlyDirectory(bool controller) {
    return std::string(controller ? controllerReleases : displayReleases) + "download/" +
           std::string(controller ? controllerNightlyTag : displayNightlyTag) + "/";
}

// The display only offers controller releases of the upstream series it was built against, so a GaggiMate
// release with a newer BLE protocol cannot lock the controller out of this display. After rebasing onto a new
// GaggiMate release, update both values; GitHubOTA.cpp fails the build while the protocol differs.
inline constexpr std::string_view controllerSeries = "1.10.";
inline constexpr uint32_t controllerProtocol = 16;

// Rolling a display back to the official firmware: the newest GaggiMate release of the supported series, or the
// release this fork is based on while GitHub is out of reach or the latest release left the series.
inline constexpr std::string_view vanillaBaseVersion = "1.10.0";

inline std::string releaseDirectory(bool controller, std::string_view version) {
    return std::string(controller ? controllerReleases : displayReleases) + "download/" +
           std::string(controller ? "v" : displayTagPrefix) + std::string(version) + "/";
}

inline bool compatibleController(std::string_view version) {
    if (!version.empty() && version.front() == 'v')
        version.remove_prefix(1);
    return version.substr(0, controllerSeries.size()) == controllerSeries;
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
    auto remaining = core;
    for (int field = 0; field < 3; ++field) {
        const auto dot = remaining.find('.');
        const auto number = remaining.substr(0, dot);
        if (number.empty() || number.size() > 9 || number.find_first_not_of("0123456789") != std::string_view::npos ||
            (number.size() > 1 && number.front() == '0') || (dot == std::string_view::npos) != (field == 2))
            return std::nullopt;
        if (field < 2)
            remaining.remove_prefix(dot + 1);
    }
    if (!controller && core != version)
        return std::nullopt;
    return ReleaseLocation{std::string(version),
                           std::string(base) + "download/" + std::string(tagPrefix) + std::string(version) + "/"};
}
} // namespace gm_ota
