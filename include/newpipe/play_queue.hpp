#pragma once

#include <algorithm>
#include <vector>
#include "newpipe/models.hpp"

namespace newpipe {

// The UI and player run successively on the application thread. Keep only
// metadata across their transitions, never references to cards or activities.
class PlayQueue {
public:
    static PlayQueue& instance() {
        static PlayQueue queue;
        return queue;
    }

    static bool eligible(const StreamItem& item) {
        return !item.is_live && !item.url.empty() &&
            item.title.find_first_not_of(" \t\n\r") != std::string::npos;
    }

    const std::vector<StreamItem>& items() const { return items_; }

    size_t index(const std::string& url) const {
        auto it = std::find_if(items_.begin(), items_.end(),
            [&](const StreamItem& item) { return item.url == url; });
        return static_cast<size_t>(it - items_.begin());
    }

    bool add(StreamItem item, bool playNext = false) {
        if (!eligible(item)) return false;
        const auto existing = index(item.url);
        if (existing < items_.size()) {
            if (!playNext) return false;
            items_.erase(items_.begin() + existing);
        }
        items_.insert(playNext ? items_.begin() : items_.end(), std::move(item));
        return true;
    }

    void remove(const std::string& url) {
        const auto i = index(url);
        if (i < items_.size()) items_.erase(items_.begin() + i);
    }

    void move(size_t from, size_t to) {
        if (from >= items_.size() || to >= items_.size()) return;
        auto item = std::move(items_[from]);
        items_.erase(items_.begin() + from);
        items_.insert(items_.begin() + to, std::move(item));
    }

    void clear() { items_.clear(); }

private:
    std::vector<StreamItem> items_;
};
} // namespace newpipe
