#pragma once

#include <functional>
#include <string>

namespace newpipe {

struct PlaybackRequest {
    std::string title;
    std::string url;
    std::string referer;
    std::string http_header_fields;
    double resume_seconds = 0.0;
    std::function<void(double position, double duration, bool completed)> save_progress;
    // Empty at the end of the loaded feed. No references to Borealis views survive.
    std::string next_title;
    std::function<void()> play_next;
};

bool run_switch_player(const PlaybackRequest& request, std::string& error);

}  // namespace newpipe
