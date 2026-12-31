#pragma once

#include <optional>
#include <vector>

#include "newpipe/models.hpp"
#include "newpipe/switch_player.hpp"

namespace newpipe {

// Snapshot the manual queue before the UI is destroyed. If empty and autoplay
// is on, use the remaining feed or the detail page's related list.
std::optional<PlaybackRequest> build_playback_request(
    const StreamItem& item,
    const std::optional<StreamDetail>& detail,
    const std::vector<StreamItem>& feed = {});

}  // namespace newpipe
