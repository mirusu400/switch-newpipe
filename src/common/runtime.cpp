#include "newpipe/runtime.hpp"
#include "newpipe/library_store.hpp"
#include "newpipe/log.hpp"
#include "newpipe/playback_helper.hpp"

#include <algorithm>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_set>
#include <utility>

namespace newpipe {
namespace {

std::mutex g_runtime_mutex;
std::optional<PlaybackRequest> g_pending_playback;
std::string g_last_playback_error;

using Queue = std::shared_ptr<const std::vector<StreamItem>>;

void prepare_playback(PlaybackRequest& request, const StreamItem& history, Queue queue, size_t index) {
    if (history.is_live) return;
    if (!history.url.empty()) {
        request.resume_seconds = LibraryStore::instance().resume_seconds(history.url);
        request.save_progress = [url = history.url](double position, double duration, bool completed) {
            if (!LibraryStore::instance().save_progress(url, position, duration, completed))
                log_line("library: progress save failed");
        };
    }
    if (index >= queue->size()) return;
    request.next_title = (*queue)[index].title;
    request.play_next = [queue, index] {
        const auto& item = (*queue)[index];
        if (!LibraryStore::instance().add_history(item))
            log_line("library: autoplay history save failed");
        PlaybackRequest next;
        next.url = next.referer = item.url;
        next.title = item.title;
        prepare_playback(next, item, queue, index + 1);
        queue_playback(std::move(next));
    };
}

}  // namespace

std::optional<PlaybackRequest> build_playback_request(
    const StreamItem& item, const std::optional<StreamDetail>& detail,
    const std::vector<StreamItem>& feed) {
    PlaybackRequest request;
    request.title = item.title;
    request.url = request.referer = item.url;
    if (request.url.empty() && detail && detail->playback_url) {
        request.url = *detail->playback_url;
        request.http_header_fields =
            "Accept: */*,Accept-Encoding: identity,Connection: close,Cache-Control: no-cache";
    }
    if (request.url.empty()) return std::nullopt;

    const auto& history = detail ? detail->item : item;
    if (item.is_live || history.is_live) return request;
    const auto& list = feed.empty() && detail ? detail->related_items : feed;
    auto start = list.begin();
    if (!feed.empty()) {
        // Grid handlers supply a reference to the selected card. Prefer that
        // exact row if a list contains the same video more than once.
        start = std::find_if(list.begin(), list.end(),
            [&](const StreamItem& entry) { return &entry == &item; });
        if (start == list.end() && !item.url.empty())
            start = std::find_if(list.begin(), list.end(),
                [&](const StreamItem& entry) { return entry.url == item.url; });
        if (start != list.end()) ++start;
    }
    auto queue = std::make_shared<std::vector<StreamItem>>();
    std::unordered_set<std::string> seen{item.url, history.url};
    for (auto it = start; it != list.end(); ++it) {
        if (it->is_live || it->url.empty() || it->title.find_first_not_of(" \t\n\r") == std::string::npos
            || !seen.insert(it->url).second)
            continue;
        queue->push_back(*it);
    }
    prepare_playback(request, history, std::move(queue), 0);
    return request;
}

void queue_playback(PlaybackRequest request) {
    std::lock_guard<std::mutex> lock(g_runtime_mutex);
    g_pending_playback = std::move(request);
}

std::optional<PlaybackRequest> take_pending_playback() {
    std::lock_guard<std::mutex> lock(g_runtime_mutex);
    std::optional<PlaybackRequest> request = std::move(g_pending_playback);
    g_pending_playback.reset();
    return request;
}

void clear_pending_playback() {
    std::lock_guard<std::mutex> lock(g_runtime_mutex);
    g_pending_playback.reset();
}

void set_last_playback_error(std::string error_message) {
    std::lock_guard<std::mutex> lock(g_runtime_mutex);
    g_last_playback_error = std::move(error_message);
}

std::string take_last_playback_error() {
    std::lock_guard<std::mutex> lock(g_runtime_mutex);
    std::string error = std::move(g_last_playback_error);
    g_last_playback_error.clear();
    return error;
}

}  // namespace newpipe
