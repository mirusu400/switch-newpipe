#include "newpipe/storyboard.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <utility>

namespace newpipe {
namespace {

std::string_view take(std::string_view& text, char separator) {
    const auto end = text.find(separator);
    auto item = text.substr(0, end);
    text.remove_prefix(end == text.npos ? text.size() : end + 1);
    return item;
}

bool number(std::string_view field, int& value, int limit) {
    if (field.empty()) return false;
    auto end = field.data() + field.size();
    auto result = std::from_chars(field.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end && value >= 0 && value <= limit;
}

void substitute(std::string& text, const char* key, const std::string& value) {
    size_t pos = 0;
    while ((pos = text.find(key, pos)) != text.npos) {
        text.replace(pos, 2, value);
        pos += value.size();
    }
}

bool allowed_host(std::string_view url) {
    for (auto prefix : {"https://i.ytimg.com/sb/", "https://i1.ytimg.com/sb/",
                        "https://i2.ytimg.com/sb/", "https://i3.ytimg.com/sb/",
                        "https://i4.ytimg.com/sb/"}) {
        if (url.rfind(prefix, 0) == 0) return true;
    }
    return false;
}

}  // namespace

std::optional<Storyboard> Storyboard::parse(std::string_view spec) {
    if (spec.size() > 16384 || std::any_of(spec.begin(), spec.end(), [](unsigned char c) {
            return c <= ' ' || c > 126 || c == '\\';
        })) return {};
    const auto base = take(spec, '|');
    if (!allowed_host(base) || base.size() > 4096) return {};

    std::optional<Storyboard> best;
    int best_score = 0;
    for (int level = 0; level < 16 && !spec.empty(); ++level) {
        auto fields = take(spec, '|');
        Storyboard sheet{};
        if (!number(take(fields, '#'), sheet.width, 512) || !sheet.width ||
            !number(take(fields, '#'), sheet.height, 512) || !sheet.height ||
            !number(take(fields, '#'), sheet.count, 1000000) || !sheet.count ||
            !number(take(fields, '#'), sheet.columns, 64) || !sheet.columns ||
            !number(take(fields, '#'), sheet.rows, 64) || !sheet.rows ||
            !number(take(fields, '#'), sheet.interval_ms, 86400000)) continue;
        if (sheet.width * sheet.columns > 2048 || sheet.height * sheet.rows > 2048 ||
            sheet.width * sheet.height * sheet.page_size() > 1024 * 1024) continue;
        if (fields.find('#') == fields.npos) continue;
        const auto name = take(fields, '#');
        if (name.empty() || name.size() > 64 || fields.find('#') != fields.npos) continue;

        // Prefer a timed 160-pixel level. A single untimed overview is useful
        // for videos with no higher-resolution levels.
        const int score = std::abs(sheet.width - 160) + (sheet.interval_ms ? 0 : 1000);
        if (best && score >= best_score) continue;
        sheet.url_template = base;
        substitute(sheet.url_template, "$L", std::to_string(level));
        substitute(sheet.url_template, "$N", std::string(name));
        if (sheet.count > sheet.page_size() && sheet.url_template.find("$M") == std::string::npos) continue;
        if (!fields.empty()) {
            sheet.url_template += base.find('?') == base.npos ? "?sigh=" : "&sigh=";
            sheet.url_template += fields;
        }
        best_score = score;
        best = std::move(sheet);
    }
    return best;
}

int Storyboard::frame_at(double seconds, double duration) const {
    if (!std::isfinite(seconds) || seconds <= 0) return 0;
    const double index = interval_ms ? seconds * 1000 / interval_ms
        : duration > 0 ? seconds / duration * count : 0;
    return static_cast<int>(std::min(index, double(count - 1)));
}

std::string Storyboard::page_url(int page) const {
    if (page < 0 || page > (count - 1) / page_size()) return {};
    auto url = url_template;
    substitute(url, "$M", std::to_string(page));
    return url;
}

}  // namespace newpipe
