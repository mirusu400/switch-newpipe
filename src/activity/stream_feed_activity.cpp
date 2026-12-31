#include "activity/stream_feed_activity.hpp"

#include "activity/stream_detail_activity.hpp"
#include "newpipe/i18n.hpp"
#include "newpipe/library_store.hpp"
#include "newpipe/log.hpp"
#include "newpipe/playback_helper.hpp"
#include "newpipe/runtime.hpp"
#include "view/video_grid.hpp"


StreamFeedActivity::StreamFeedActivity(std::string title, std::vector<newpipe::StreamItem> items)
    : title_(std::move(title))
    , items_(std::move(items))
    , service_() {
}

void StreamFeedActivity::onContentAvailable() {
    brls::delay(500, [this]() { interactionReady_.store(true); });
    this->registerAction(newpipe::tr("hints/back"), brls::BUTTON_B, [](brls::View*) {
        brls::Application::popActivity();
        return true;
    });

    if (this->statusLabel) {
        this->statusLabel->setText(this->title_);
    }
    if (this->subtitleLabel) {
        this->subtitleLabel->setText(newpipe::tr("feed/subtitle"));
    }

    this->buildGrid();
}

bool StreamFeedActivity::allowInitialInput() const {
    return interactionReady_.load();
}

void StreamFeedActivity::buildGrid() {
    if (!this->gridBox) {
        return;
    }

    this->gridBox->clearViews();
    newpipe::append_video_rows(gridBox, items_,
        [this](size_t idx) { playStream(items_[idx]); },
        [this](size_t idx) { openStream(items_[idx]); });
}

void StreamFeedActivity::playStream(const newpipe::StreamItem& item) {
    if (!allowInitialInput()) {
        return;
    }
    // A watch URL is enough for the player. Keep detail requests on Y.
    const auto detail = item.url.empty() ? service_.get_stream_detail(item.url) : std::nullopt;
    const auto request = newpipe::build_playback_request(item, detail, items_);
    if (!request.has_value()) {
        this->openStream(item);
        return;
    }

    const newpipe::StreamItem history_item = detail.has_value() ? detail->item : item;
    std::string ignored_error;
    newpipe::LibraryStore::instance().add_history(history_item, &ignored_error);
    newpipe::logf("feed_activity: queue playback url=%s", request->url.c_str());
    newpipe::queue_playback(*request);
    brls::Application::quit();
}

void StreamFeedActivity::openStream(const newpipe::StreamItem& item) {
    if (!allowInitialInput()) {
        return;
    }
    brls::Application::pushActivity(new StreamDetailActivity(item));
}
