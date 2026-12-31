#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>

namespace newpipe {

class SeekGesture {
public:
    using Clock = std::chrono::steady_clock;
    void begin(int direction, double position, Clock::time_point now) {
        scrubbing_ = false;
        direction_ = direction;
        started_ = now;
        next_ = now + std::chrono::milliseconds(400);
        origin_ = position;
        target_ = position;
    }

    bool advance(double upper, Clock::time_point now) {
        if (!direction_ || now < next_) return false;
        auto elapsed = now - started_;
        double step = elapsed < std::chrono::seconds(2) ? 10 :
                      elapsed < std::chrono::seconds(4) ? 30 : 60;
        target_ = std::clamp(target_ + direction_ * step, 0.0, std::max(0.0, upper));
        if (direction_ > 0) target_ = std::max(origin_, target_);
        next_ = now + std::chrono::milliseconds(220);
        scrubbing_ = true;
        return true;
    }

    std::optional<double> release(int direction, double current) {
        if (!direction_ || direction != direction_) return std::nullopt;
        double result = scrubbing_ ? target_ : origin_ + direction_ * 10;
        cancel();
        if (direction > 0 && result <= current) return std::nullopt;
        return result;
    }

    void cancel() { direction_ = 0; scrubbing_ = false; }
    int direction() const { return direction_; }
    bool scrubbing() const { return scrubbing_; }
    double target() const { return target_; }

private:
    int direction_ = 0;
    bool scrubbing_ = false;
    double origin_ = 0, target_ = 0;
    Clock::time_point started_{}, next_{};
};

inline int next_countdown(double position, double duration) {
    if (!std::isfinite(duration) || !std::isfinite(position) || duration < 2 || position <= 0)
        return 0;
    const double remaining = duration - position;
    if (remaining < 0 || remaining > std::min(8.0, duration / 2)) return 0;
    return std::max(1, static_cast<int>(std::ceil(remaining)));
}

struct NextVideo {
    int seconds = 0;
    bool cancelled = false;

    bool presented = false;

    void hide() {
        seconds = 0;
        presented = false;
    }

    void cancel() {
        hide();
        cancelled = true;
    }

    // The countdown follows media time, so pausing/buffering never skips a video.
    // EOF comes from mpv, not the estimated duration or a wall-clock timer.
    bool update(double position, double duration, bool available, bool blocked, bool eof, bool preview = false) {
        const bool active = available && !cancelled && !blocked && !preview;
        seconds = active ? next_countdown(position, duration) : 0;
        if (!seconds) presented = false;
        return active && eof;
    }
};

}  // namespace newpipe
