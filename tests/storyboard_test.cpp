#include "newpipe/storyboard.hpp"

#include <cassert>
#include <iostream>

int main() {
    using newpipe::Storyboard;
    const std::string base = "https://i.ytimg.com/sb/VIDEO/storyboard3_L$L/$N.jpg?x=1|";
    const std::string overview = "48#27#100#10#10#0#default#x";
    const auto board = Storyboard::parse(base + overview +
        "|80#45#113#10#10#10000#M$M#y|160#90#113#5#5#10000#M$M#z");
    assert(board && board->width == 160 && board->page_size() == 25);
    assert(board->frame_at(-1, 1126) == 0);
    assert(board->frame_at(249.999, 1126) == 24);
    assert(board->frame_at(250, 1126) == 25);
    assert(board->frame_at(1200, 1126) == 112);
    assert(board->page_url(1) == "https://i.ytimg.com/sb/VIDEO/storyboard3_L2/M1.jpg?x=1&sigh=z");
    assert(!board->page_url(4).empty() && board->page_url(5).empty());
    const auto single = Storyboard::parse(base + overview);
    assert(single && single->frame_at(45, 90) == 50);
    assert(single->frame_at(90, 90) == 99 && single->frame_at(5, 0) == 0);
    assert(!Storyboard::parse(""));
    assert(!Storyboard::parse("https://i.ytimg.com.example/sb/$N|" + overview));
    assert(!Storyboard::parse(base + "512#512#100#64#64#10000#M$M#x"));
    assert(!Storyboard::parse(base + "512#512#100#0#0#10000#M$M#x"));
    assert(!Storyboard::parse(base + "160#90#100#5#5#10000#default#x"));
    assert(!Storyboard::parse(base + "160#90#100#5#5#10000#M$M#x\n"));
    assert(!Storyboard::parse(base + "160#90#999999999999999999#5#5#10000#M$M#x"));
    std::cout << "Storyboard tests passed\n";
}
