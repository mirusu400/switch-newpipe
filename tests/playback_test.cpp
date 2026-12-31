#include <cassert>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "newpipe/library_store.hpp"
#include "newpipe/playback_helper.hpp"
#include "newpipe/runtime.hpp"
#include "newpipe/play_queue.hpp"
#include "newpipe/settings_store.hpp"

using namespace newpipe;
namespace fs = std::filesystem;

static StreamItem video(const std::string& id) {
    StreamItem item;
    item.title = item.id = id;
    item.url = "https://www.youtube.com/watch?v=" + id;
    return item;
}

int main() {
    // Never touch the developer's local library, even when run directly.
    char sandbox[] = "/tmp/newpipe-playback-XXXXXX";
    if (!mkdtemp(sandbox)) return 1;
    const auto previous = fs::current_path();
    fs::current_path(sandbox);
    auto& library = LibraryStore::instance();
    auto a = video("A"), b = video("B"), c = video("C");
    auto live = video("live"), untitled = video("missing-title");
    live.is_live = true;
    untitled.title.clear();
    assert(!build_playback_request({}, std::nullopt));
    assert(library.add_history(b));
    assert(library.save_progress(b.url, 48.5, 120, false));
    assert(library.add_history(a));
    auto first = build_playback_request(a, std::nullopt,
        {video("previous"), a, live, StreamItem{}, untitled, a, b, b, c, a});
    assert(first && first->next_title == "B" && first->save_progress);
    assert(!take_pending_playback());
    first->save_progress(24.5, 120, false);
    first->save_progress(0, 0, false);
    first->save_progress(NAN, 120, false);
    assert(library.reload());
    assert(library.resume_seconds(a.url) == 24);
    first->play_next();
    auto second = take_pending_playback();
    assert(second && second->url == b.url && second->next_title == "C");
    assert(second->resume_seconds == 48);
    assert(library.history_items().front().url == b.url);
    second->save_progress(117, 120, false);
    second->play_next();
    auto third = take_pending_playback();
    assert(third && third->url == c.url && !third->play_next && third->next_title.empty());
    assert(!take_pending_playback());
    first->save_progress(0, 0, true);
    assert(library.reload());
    assert(!library.resume_seconds(a.url) && !library.resume_seconds(b.url));

    auto stream = build_playback_request(live, std::nullopt, {live, a});
    assert(stream && !stream->save_progress && !stream->play_next);
    StreamDetail detail;
    detail.item = a;
    detail.related_items = {a, b, c};
    auto related = build_playback_request(a, detail);
    assert(related && related->next_title == "B");
    assert(!build_playback_request(a, std::nullopt, {b, c})->play_next);
    const std::vector<StreamItem> repeated{a, b, a, c};
    assert(build_playback_request(repeated[2], std::nullopt, repeated)->next_title == "C");
    assert(!build_playback_request(repeated.back(), std::nullopt, repeated)->play_next);
    assert(library.save_progress(a.url, 22, 0, false));
    assert(library.toggle_favorite(a));
    assert(library.clear_history());
    assert(library.reload());
    assert(!library.resume_seconds(a.url) && library.is_favorite(a.url));
    assert(library.add_history(a));
    std::ofstream("switch_newpipe_resume.json") << "{";
    assert(library.reload());
    assert(library.history_items().size() == 1 && !library.resume_seconds(a.url));
    assert(library.save_progress(a.url, 42, 100, false));
    for (int i = 0; i < 120; ++i) assert(library.add_history(video(std::to_string(i))));
    assert(library.history_items().size() == 120 && !library.resume_seconds(a.url));
    assert(library.add_history(a) && library.reload());
    assert(!library.resume_seconds(a.url));

    auto& queue = PlayQueue::instance();
    assert(!queue.add(live) && !queue.add(untitled) && !queue.add({}));
    assert(queue.add(b) && queue.add(c) && !queue.add(c));
    assert(queue.add(c, true) && queue.items().size() == 2);
    assert(queue.items().front().url == c.url);
    queue.move(0, 1);
    queue.move(20, 0);
    assert(queue.items().front().url == b.url);
    auto& prefs = SettingsStore::instance();
    assert(prefs.settings().autoplay && prefs.settings().normalize_volume && !prefs.settings().sponsorblock);
    assert(prefs.update_toggle(&AppSettings::normalize_volume, false));
    assert(prefs.update_toggle(&AppSettings::sponsorblock, true));
    assert(SettingsStore::instance().update_toggle(&AppSettings::autoplay, false));
    assert(SettingsStore::instance().reload() && !SettingsStore::instance().settings().autoplay);
    assert(!prefs.settings().normalize_volume && prefs.settings().sponsorblock);
    auto manual = build_playback_request(a, detail, {a, c});
    assert(manual && manual->next_title == b.title);
    assert(build_playback_request(b, std::nullopt)->next_title == c.title);
    manual->play_next();
    clear_pending_playback();
    assert(queue.items().size() == 2);
    manual->play_next();
    auto queued = take_pending_playback();
    assert(queued && queued->url == b.url && queued->next_title == c.title);
    assert(queue.items().size() == 1 && queue.items().front().url == c.url);
    queued->play_next();
    auto last = take_pending_playback();
    assert(last && !last->play_next && queue.items().empty());
    assert(!build_playback_request(a, detail)->play_next);
    assert(!build_playback_request(a, std::nullopt, {a,b})->play_next);
    assert(queue.add(b) && queue.add(c));
    queue.remove(b.url);
    assert(queue.items().size() == 1 && queue.index(c.url) == 0);
    queue.clear();
    assert(queue.items().empty());
    fs::remove(default_settings_store_path());
    fs::remove(default_library_store_path());
    fs::remove("switch_newpipe_resume.json");
    fs::current_path(previous);
    fs::remove(sandbox);
    std::cout << "Playback queue and resume tests passed\n";
}
