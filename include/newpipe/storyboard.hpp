#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace newpipe {

// A single level of a YouTube VOD storyboard. Each image is a row-major
// grid of thumbnails. Only the page containing the seek target is fetched.
struct Storyboard {
    int width, height, count, columns, rows, interval_ms;
    std::string url_template;

    static std::optional<Storyboard> parse(std::string_view spec);
    int frame_at(double seconds, double duration) const;
    int page_size() const { return columns * rows; }
    std::string page_url(int page) const;
};

}  // namespace newpipe
