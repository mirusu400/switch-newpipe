#include "newpipe/player_options.hpp"
#include "newpipe/playback_controls.hpp"
#include <cassert>

int main() {
    using namespace std::chrono_literals;
    newpipe::SeekGesture seek;
    auto t = newpipe::SeekGesture::Clock::now();
    seek.begin(1, 40, t);
    assert(!seek.advance(100, t + 399ms));
    assert(!seek.release(-1, 40));
    assert(seek.release(1, 40) == 50);
    seek.begin(1, 40, t);
    assert(seek.advance(100, t + 400ms) && seek.target() == 50);
    assert(seek.advance(100, t + 2s) && seek.target() == 80);
    assert(seek.advance(100, t + 4s) && seek.target() == 100);
    assert(seek.release(1, 40) == 100 && !seek.scrubbing());
    seek.begin(-1, 5, t);
    assert(seek.advance(100, t + 1s) && seek.target() == 0);
    seek.cancel();
    assert(!seek.release(-1, 40));
    assert(newpipe::next_countdown(92, 100) == 8);
    assert(newpipe::next_countdown(99.2, 100) == 1);
    assert(!newpipe::next_countdown(91, 100));
    assert(!newpipe::next_countdown(0, 0));
    assert(!newpipe::next_countdown(1, 5));
    seek.begin(1, 100, t);
    assert(seek.advance(99, t + 450ms) && seek.target() == 100);
    assert(!seek.release(1, 100));
    seek.begin(1, 100, t);
    assert(seek.advance(101, t + 450ms));
    assert(!seek.release(1, 102));

    newpipe::QualitySwitch session;
    session.options.caption = "ko";
    auto draft = session.options;
    draft.quality = newpipe::PlaybackQualityMode::HD_1080;
    draft.speed = 4;
    draft.caption.clear();
    session.change(draft, 125, 65, true);
    assert(session.options.restart && session.options.speed == 4);
    assert(session.rollback() && session.restoring && !session.rollback());
    assert(session.options.position == 125 && session.options.volume == 65);
    assert(session.options.paused && session.options.caption == "ko");
    assert(session.options.quality == newpipe::PlaybackQualityMode::BEST);
    assert(session.options.speed == 2);
    session.started();
    session.change(draft, 126, 70, false);
    session.started();
    assert(!session.restoring && !session.rollback());

    newpipe::NextVideo next;
    assert(!next.update(95, 100, true, false, false) && next.seconds == 5);
    assert(!next.update(95, 100, true, true, false) && !next.seconds);
    assert(!next.update(99, 100, false, false, true));
    assert(!next.update(100, 100, true, true, true));
    assert(next.update(100, 100, true, false, true));
    assert(!next.presented);
    next.presented = true;
    assert(!next.update(98, 100, true, false, false, true));
    assert(!next.presented && !next.seconds);
    assert(!next.update(100, 100, true, false, true, true));
    next.cancel();
    assert(!next.update(100, 100, true, false, true) && !next.seconds);
}
