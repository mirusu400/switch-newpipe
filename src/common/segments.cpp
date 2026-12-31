#include "newpipe/segments.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <nlohmann/json.hpp>
#ifdef __SWITCH__
#include <mbedtls/sha256.h>
#endif

namespace newpipe {
namespace {
using Json = nlohmann::json;

const Json& field(const Json& obj, const char* name) {
    static const Json missing;
    auto it = obj.find(name);
    return it == obj.end() ? missing : *it;
}

std::string title_text(const Json& title) {
    const auto& text = field(title, "simpleText");
    if (text.is_string()) return text.get<std::string>();
    const auto& runs = field(title, "runs");
    std::string result;
    if (runs.is_array()) {
        for (const auto& run : runs) {
            const auto& part = field(run, "text");
            if (part.is_string()) result += part.get_ref<const std::string&>();
        }
    }
    return result;
}
}  // namespace

std::vector<Chapter> parse_chapters(const std::string& response) {
    const auto root = Json::parse(response, nullptr, false);
    const Json* markers = &root;
    for (const char* key : {"playerOverlays", "playerOverlayRenderer", "decoratedPlayerBarRenderer",
                            "decoratedPlayerBarRenderer", "playerBar", "multiMarkersPlayerBarRenderer",
                            "markersMap"}) {
        markers = &field(*markers, key);
    }
    if (!markers->is_array()) return {};
    std::vector<Chapter> chapters;
    for (const char* type : {"DESCRIPTION_CHAPTERS", "AUTO_CHAPTERS"}) {
        for (const auto& marker : *markers) {
            if (field(marker, "key") != type) continue;
            const auto& items = field(field(marker, "value"), "chapters");
            if (!items.is_array()) continue;
            for (const auto& entry : items) {
                const auto& renderer = field(entry, "chapterRenderer");
                const auto& millis = field(renderer, "timeRangeStartMillis");
                if (!millis.is_number() || millis.get<double>() < 0) continue;
                auto title = title_text(field(renderer, "title"));
                if (title.empty() || title.size() > 2048) continue;
                chapters.push_back({millis.get<double>() / 1000, std::move(title)});
                if (chapters.size() >= 500) break;
            }
            if (!chapters.empty()) break;
        }
        if (!chapters.empty()) break;
    }
    std::sort(chapters.begin(), chapters.end(), [](const Chapter& a, const Chapter& b) {
        return a.start < b.start;
    });
    chapters.erase(std::unique(chapters.begin(), chapters.end(), [](const Chapter& a, const Chapter& b) {
        return a.start == b.start;
    }), chapters.end());
    return chapters;
}

int current_chapter(const std::vector<Chapter>& chapters, double position) {
    const auto it = std::upper_bound(chapters.begin(), chapters.end(), position,
        [](double time, const Chapter& c) { return time < c.start; });
    return static_cast<int>(it - chapters.begin()) - 1;
}

#ifdef __SWITCH__
std::string sponsor_lookup_url(const std::string& video_id) {
    // The service returns all matches for a 16-bit prefix. Never send a watch URL.
    unsigned char digest[32];
    if (mbedtls_sha256_ret(reinterpret_cast<const unsigned char*>(video_id.data()),
                           video_id.size(), digest, 0) != 0) return {};
    char prefix[5];
    std::snprintf(prefix, sizeof(prefix), "%02x%02x", unsigned(digest[0]), unsigned(digest[1]));
    return std::string("https://sponsor.ajay.app/api/skipSegments/") + prefix + "?category=sponsor";
}
#endif

std::vector<SponsorRange> parse_sponsors(const std::string& response, const std::string& video_id) {
    const auto root = Json::parse(response, nullptr, false);
    if (!root.is_array() || video_id.empty()) return {};
    std::vector<SponsorRange> ranges;
    for (const auto& video : root) {
        if (field(video, "videoID") != video_id) continue;
        const auto& items = field(video, "segments");
        if (!items.is_array()) continue;
        for (const auto& item : items) {
            if (field(item, "actionType") != "skip" || field(item, "category") != "sponsor") continue;
            const auto& span = field(item, "segment");
            if (!span.is_array() || span.size() != 2 || !span[0].is_number() || !span[1].is_number()) continue;
            double start = span[0].get<double>(), end = span[1].get<double>();
            if (start >= 0 && end > start) ranges.push_back({start, end});
            if (ranges.size() >= 128) break;
        }
        break;
    }
    std::sort(ranges.begin(), ranges.end(), [](auto a, auto b) { return a.start < b.start; });
    std::vector<SponsorRange> merged;
    for (auto range : ranges) {
        if (merged.empty() || merged.back().end < range.start) merged.push_back(range);
        else merged.back().end = std::max(merged.back().end, range.end);
    }
    return merged;
}

bool segment_reachable(double target, double duration, double buffered_end) {
    return std::isfinite(target) && target >= 0 && target <= duration - 1 &&
           (buffered_end < 0 || target <= buffered_end - 2);
}

}  // namespace newpipe
