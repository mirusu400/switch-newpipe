#include "newpipe/segments.hpp"
#include <cassert>
#include <iostream>

int main() {
    using namespace newpipe;
    assert(parse_chapters("bad json").empty());
    assert(parse_chapters(R"({"playerOverlays":[]})").empty());
    const auto chapters = parse_chapters(R"({
      "playerOverlays":{"playerOverlayRenderer":{"decoratedPlayerBarRenderer":{
        "decoratedPlayerBarRenderer":{"playerBar":{"multiMarkersPlayerBarRenderer":{"markersMap":[
          {"key":"AUTO_CHAPTERS","value":{"chapters":[
            {"chapterRenderer":{"title":{"simpleText":"Generated"},"timeRangeStartMillis":0}}
          ]}},
          {"key":"DESCRIPTION_CHAPTERS","value":{"chapters":[
            {"chapterRenderer":{"title":{"runs":[{"text":"Part "},{"text":"two"}]},"timeRangeStartMillis":20500}},
            {"chapterRenderer":{"title":{"simpleText":"Intro"},"timeRangeStartMillis":0}},
            {"chapterRenderer":{"title":{"simpleText":"Malformed"},"timeRangeStartMillis":"123"}},
            {"chapterRenderer":{"title":{"simpleText":"Negative"},"timeRangeStartMillis":-1}},
            {"chapterRenderer":{"title":{"simpleText":"Part two"},"timeRangeStartMillis":20500}}
          ]}}
        ]}}}}}}
    })");
    assert(chapters.size() == 2);
    assert(chapters[0].start == 0 && chapters[0].title == "Intro");
    assert(chapters[1].start == 20.5 && chapters[1].title == "Part two");
    assert(current_chapter({}, 0) == -1);
    assert(current_chapter(chapters, 20.49) == 0);
    assert(current_chapter(chapters, 20.5) == 1);
    assert(parse_sponsors("not json", "id").empty());
    const auto ranges = parse_sponsors(R"([
      {"videoID":"other","segments":[{"category":"sponsor","actionType":"skip","segment":[0,10]}]},
      {"videoID":"id","segments":[
        {"category":"sponsor","actionType":"skip","segment":[30,42]},
        {"category":"sponsor","actionType":"skip","segment":[15,30.5]},
        {"category":"intro","actionType":"skip","segment":[0,1]},
        {"category":"sponsor","actionType":"mute","segment":[2,4]},
        {"category":"sponsor","actionType":"skip","segment":[4,3]},
        {"category":"sponsor","actionType":"skip","segment":[2,"no"]},
        {"category":"sponsor","actionType":"skip","segment":[-3,3]}
      ]}
    ])", "id");
    assert(ranges.size() == 1 && ranges.front().start == 15 && ranges.front().end == 42);
    assert(!segment_reachable(42, 60, 43.9));
    assert(segment_reachable(42, 60, 44));
    assert(segment_reachable(42, 60, -1));
    assert(!segment_reachable(42, 42, -1));
    assert(!segment_reachable(-3, 60, -1));
    std::cout << "Chapter and SponsorBlock tests passed\n";
}
