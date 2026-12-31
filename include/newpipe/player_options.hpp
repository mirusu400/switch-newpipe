#pragma once

#include <memory>
#include <optional>
#include <utility>
#include "newpipe/youtube_resolver.hpp"

namespace newpipe {

class WebVtt;

struct PlayerOptions {
    PlaybackQualityMode quality = PlaybackQualityMode::BEST;
    int speed = 2;
    std::string caption;
    // Keep the current VOD's cues across a quality change.
    std::shared_ptr<const WebVtt> cues;
    double volume = 100;
    bool paused = false;
    bool restart = false;
    double position = 0;
};

struct QualitySwitch {
    PlayerOptions options;
    std::optional<PlayerOptions> previous;
    bool restoring = false;
    bool next_cancelled = false;

    void change(PlayerOptions next, double position, double volume, bool paused) {
        options.position = position;
        options.volume = volume;
        options.paused = paused;
        previous = options;
        if (next.caption != options.caption) next.cues.reset();
        next.position = position;
        next.volume = volume;
        next.paused = paused;
        options = std::move(next);
        options.restart = true;
    }

    bool rollback() {
        if (!previous) return false;
        options = std::move(*previous);
        previous.reset();
        restoring = true;
        return true;
    }

    void started() {
        previous.reset();
        restoring = false;
    }
};

}  // namespace newpipe
