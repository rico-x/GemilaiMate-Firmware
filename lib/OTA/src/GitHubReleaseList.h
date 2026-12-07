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

// GitHub pages its lists. The URL of rel="next" in a Link header, empty on the last page; only api.github.com is
// followed. Link: <https://api.github.com/...&page=2>; rel="next", <https://api.github.com/...&page=3>; rel="last"
inline std::string nextPageUrl(std::string_view link) {
    constexpr std::string_view api = "https://api.github.com/";
    while (!link.empty()) {
        const auto open = link.find('<');
        const auto close = link.find('>', open == std::string_view::npos ? 0 : open);
        if (open == std::string_view::npos || close == std::string_view::npos)
            break;
        const auto url = link.substr(open + 1, close - open - 1);
        auto params = link.substr(close + 1);
        const auto comma = params.find(',');
        params = params.substr(0, comma);
        if (params.find("rel=\"next\"") != std::string_view::npos)
            return url.substr(0, api.size()) == api ? std::string(url) : std::string();
        if (comma == std::string_view::npos)
            break;
        link = link.substr(close + 1 + comma + 1);
    }
    return {};
}

struct ReleasePage {
    std::vector<PublishedRelease> releases;
    std::string next; // the next page, empty on the last one
};

// Every release of a paged list, newest first: fetchPage(url) returns a page or nullopt when it cannot be read.
// One unreadable page fails the whole list, so the rollback never picks from a partial one. Reads at most maxPages.
template <typename FetchPage>
std::optional<std::vector<PublishedRelease>> collectReleases(FetchPage &&fetchPage, std::string url, size_t maxPages) {
    std::vector<PublishedRelease> releases;
    for (size_t page = 0; page < maxPages && !url.empty(); ++page) {
        std::optional<ReleasePage> result = fetchPage(url);
        if (!result)
            return std::nullopt;
        for (auto &release : result->releases)
            releases.push_back(std::move(release));
        url = std::move(result->next);
    }
    return releases;
}
} // namespace gm_ota
