#pragma once

#include <optional>
#include <vector>

#include "newpipe/models.hpp"
#include "newpipe/switch_player.hpp"

namespace newpipe {

// Snapshot the remaining loaded feed before the UI is destroyed. Without a
// feed, the stream detail's related list supplies the queue, if available.
std::optional<PlaybackRequest> build_playback_request(
    const StreamItem& item,
    const std::optional<StreamDetail>& detail,
    const std::vector<StreamItem>& feed = {});

}  // namespace newpipe
