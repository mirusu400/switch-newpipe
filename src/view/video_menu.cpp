#include "view/video_menu.hpp"

#include <algorithm>
#include <functional>
#include <borealis.hpp>

#include "activity/main_activity.hpp"
#include "activity/stream_detail_activity.hpp"
#include "newpipe/i18n.hpp"
#include "newpipe/library_store.hpp"
#include "newpipe/play_queue.hpp"
#include "newpipe/playback_helper.hpp"
#include "newpipe/runtime.hpp"

namespace newpipe {
namespace {
using Commands = std::vector<std::pair<std::string, std::function<void()>>>;

// Run commands only after the dropdown has finished popping. In particular,
// opening another menu during didSelectRowAt would pop the new activity.
void choose(const std::string& title, Commands commands, int selected = 0) {
    std::vector<std::string> labels;
    for (const auto& command : commands) labels.push_back(command.first);
    auto* menu = new brls::Dropdown(title, labels, [](int) {}, selected,
        [commands = std::move(commands)](int row) {
            if (row >= 0 && size_t(row) < commands.size()) commands[row].second();
        });
    brls::Application::pushActivity(new brls::Activity(menu));
}

void play(const StreamItem& item, const std::vector<StreamItem>& feed = {}) {
    auto request = build_playback_request(item, std::nullopt, feed);
    if (!request) return brls::Application::notify(tr("detail/playback_url_failed"));
    LibraryStore::instance().add_history(item);
    queue_playback(std::move(*request));
    brls::Application::quit();
}

void edit(size_t index) {
    auto& queue = PlayQueue::instance();
    if (index >= queue.items().size()) return;
    const auto item = queue.items()[index];
    Commands commands;
    commands.emplace_back(tr("detail/play_action"), [item] { play(item); });
    if (index > 0) {
        commands.emplace_back(tr("queue/up"), [index] {
            PlayQueue::instance().move(index, index - 1);
            open_play_queue(index - 1);
        });
        commands.emplace_back(tr("queue/next"), [index] {
            PlayQueue::instance().move(index, 0);
            open_play_queue();
        });
    }
    if (index + 1 < queue.items().size()) {
        commands.emplace_back(tr("queue/down"), [index] {
            PlayQueue::instance().move(index, index + 1);
            open_play_queue(index + 1);
        });
    }
    commands.emplace_back(tr("queue/remove"), [index, url = item.url] {
        auto& queue = PlayQueue::instance();
        queue.remove(url);
        if (!queue.items().empty()) open_play_queue(index);
        else brls::Application::notify(tr("queue/removed"));
    });
    choose(item.title, std::move(commands));
}

void confirm_clear() {
    auto* dialog = new brls::Dialog(tr("queue/confirm"));
    dialog->addButton(tr("common/close"), [] {});
    dialog->addButton(tr("queue/clear"), [] {
        PlayQueue::instance().clear();
        brls::Application::notify(tr("queue/cleared"));
    });
    dialog->setCancelable(true);
    dialog->open();
}
} // namespace

void open_play_queue(size_t selected) {
    const auto& items = PlayQueue::instance().items();
    if (items.empty()) return brls::Application::notify(tr("queue/empty"));

    Commands commands;
    commands.emplace_back(tr("queue/play_all"), [] {
        const auto& queue = PlayQueue::instance().items();
        if (!queue.empty()) play(queue.front());
    });
    for (size_t i = 0; i < items.size(); ++i) {
        commands.emplace_back(std::to_string(i + 1) + ".  " + items[i].title,
                              [i] { edit(i); });
    }
    commands.emplace_back(tr("queue/clear"), confirm_clear);
    choose(tr("common/count_with_title", tr("queue/title"), items.size()),
           std::move(commands), int(1 + std::min(selected, items.size() - 1)));
}

void open_video_menu(const std::vector<StreamItem>& items, size_t index) {
    if (index >= items.size()) return;
    const auto& item = items[index];
    Commands commands;
    // Copy the feed only when opening the menu. Never retain an activity
    // reference while the menu is up, since its list can refresh in the meantime.
    commands.emplace_back(tr("detail/play_action"), [items, index] { play(items[index], items); });
    auto& queue = PlayQueue::instance();
    if (PlayQueue::eligible(item)) {
        commands.emplace_back(tr("queue/next"), [item] {
            PlayQueue::instance().add(item, true);
            brls::Application::notify(tr("queue/first"));
        });
        if (queue.index(item.url) == queue.items().size()) {
            commands.emplace_back(tr("queue/add"), [item] {
                PlayQueue::instance().add(item);
                brls::Application::notify(tr("queue/added"));
            });
        } else {
            commands.emplace_back(tr("queue/remove"), [url = item.url] {
                PlayQueue::instance().remove(url);
                brls::Application::notify(tr("queue/removed"));
            });
        }
    }
    commands.emplace_back(tr("queue/title"), [] { open_play_queue(); });
    if (!item.url.empty()) {
        const bool favorite = LibraryStore::instance().is_favorite(item.url);
        commands.emplace_back(tr(favorite ? "detail/unfavorite_action" : "detail/favorite_action"), [item] {
            bool added = false;
            if (!LibraryStore::instance().toggle_favorite(item, &added))
                brls::Application::notify(tr("detail/favorite_save_failed"));
            else brls::Application::notify(tr(added ? "detail/favorite_added" : "detail/favorite_removed"));
        });
    }
    if (!item.channel_id.empty() || !item.channel_url.empty())
        commands.emplace_back(tr("detail/channel_action"), [item] {
            brls::Application::pushActivity(new MainActivity(item));
        });
    commands.emplace_back(tr("detail/default_title"), [item] {
        brls::Application::pushActivity(new StreamDetailActivity(item));
    });
    choose(item.title, std::move(commands));
}
} // namespace newpipe
