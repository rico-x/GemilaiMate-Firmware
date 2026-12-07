#pragma once

#include "ReleaseChannel.h"
#include <ArduinoJson.h>

namespace gm_ota {
// The GitHub API release list (/repos/{owner}/{repo}/releases), filtered while parsing so release notes never
// reach memory. Empty when the body is not a release list.
template <typename Input> std::optional<std::vector<PublishedRelease>> parseReleaseList(Input &&input) {
    JsonDocument filter;
    filter[0]["tag_name"] = true;
    filter[0]["prerelease"] = true;
    filter[0]["draft"] = true;
    filter[0]["assets"][0]["name"] = true;
    JsonDocument doc;
    if (deserializeJson(doc, input, DeserializationOption::Filter(filter)) || !doc.is<JsonArray>())
        return std::nullopt;
    std::vector<PublishedRelease> releases;
    for (JsonObject item : doc.as<JsonArray>()) {
        PublishedRelease release;
        release.tag = item["tag_name"] | "";
        release.prerelease = item["prerelease"] | true;
        release.draft = item["draft"] | true;
        for (JsonObject asset : item["assets"].as<JsonArray>())
            release.assets.emplace_back(asset["name"] | "");
        releases.push_back(std::move(release));
    }
    return releases;
}
} // namespace gm_ota
