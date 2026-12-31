#pragma once

#include <string>
#include <vector>

namespace newpipe {

struct Chapter {
    double start;
    std::string title;
};

struct SponsorRange {
    double start;
    double end;
};

std::vector<Chapter> parse_chapters(const std::string& response);
std::vector<SponsorRange> parse_sponsors(const std::string& response, const std::string& video_id);
int current_chapter(const std::vector<Chapter>& chapters, double position);
bool segment_reachable(double target, double duration, double buffered_end);

#ifdef __SWITCH__
std::string sponsor_lookup_url(const std::string& video_id);
#endif

}  // namespace newpipe
