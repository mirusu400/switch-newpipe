#include "newpipe/playback_controls.hpp"
#include <cassert>

int main() {
    using namespace std::chrono_literals;
    newpipe::SeekGesture seek;
    auto t = newpipe::SeekGesture::Clock::now();
    seek.begin(1, 40, t);
    assert(!seek.advance(100, t + 399ms));
    assert(!seek.release(-1));
    assert(seek.release(1) == 50);
    seek.begin(1, 40, t);
    assert(seek.advance(100, t + 400ms) && seek.target() == 50);
    assert(seek.advance(100, t + 2s) && seek.target() == 80);
    assert(seek.advance(100, t + 4s) && seek.target() == 100);
    assert(seek.release(1) == 100 && !seek.scrubbing());
    seek.begin(-1, 5, t);
    assert(seek.advance(100, t + 1s) && seek.target() == 0);
    seek.cancel();
    assert(!seek.release(-1));
    assert(newpipe::next_countdown(92, 100) == 8);
    assert(newpipe::next_countdown(99.2, 100) == 1);
    assert(!newpipe::next_countdown(91, 100));
    assert(!newpipe::next_countdown(0, 0));
    assert(!newpipe::next_countdown(1, 5));
    newpipe::NextVideo next;
    assert(!next.update(95, 100, true, false, false) && next.seconds == 5);
    assert(!next.update(95, 100, true, true, false) && !next.seconds);
    assert(!next.update(99, 100, false, false, true));
    assert(!next.update(100, 100, true, true, true));
    assert(next.update(100, 100, true, false, true));
    next.cancel();
    assert(!next.update(100, 100, true, false, true) && !next.seconds);
}
