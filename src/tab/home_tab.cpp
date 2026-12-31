#include "tab/home_tab.hpp"

#include "activity/stream_detail_activity.hpp"
#include "newpipe/i18n.hpp"
#include "newpipe/library_store.hpp"
#include "newpipe/log.hpp"
#include "newpipe/playback_helper.hpp"
#include "newpipe/runtime.hpp"
#include "newpipe/settings_store.hpp"
#include "view/video_grid.hpp"
#include "view/tab_focus.hpp"


#include "newpipe/google_device.hpp"

HomeTab::HomeTab(std::string category) : category_(std::move(category)) {
    this->inflateFromXMLRes("xml/tabs/home.xml");
    statusLabel->setText(newpipe::tr("home/preparing"));
    readyAt_ = Clock::now() + std::chrono::milliseconds(700);
}

void HomeTab::onShow() {
    scheduleLoadHome(180);
}

void HomeTab::onHide() {
    cancelLoad();
}

void HomeTab::onCreate() {
    // Tab actions are mirrored on the sidebar item so they stay usable while the
    // sidebar holds focus, and when the feed is empty and nothing here is focusable.
    this->registerTabAction(newpipe::tr("common/refresh"), brls::ControllerButton::BUTTON_X, [this](brls::View*) {
        scheduleLoadHome(0, true);
        return true;
    });
}

void HomeTab::cancelLoad() {
    scheduledLoad_.reset();
    pendingId_.clear();
    loadingText_.clear();
}

void HomeTab::scheduleLoadHome(long delay_ms, bool refresh) {
    const auto& id = category_;
    if (id == pendingId_) return;
    cancelLoad();
    const bool hideShorts = newpipe::SettingsStore::instance().settings().hide_short_videos;
    auto account = std::make_shared<newpipe::GoogleDevice>();
    const bool linked = (id == "recommended" || id == "picks" || id == "live")
        && account->configure() && account->restore();
    const bool personalized = linked || (id == "recommended" && service_.has_auth_session());
    if (!linked) account.reset();
    // Check before clearing the grid. Returning from an account or channel
    // can leave a different feed on screen even though the public cache is valid.
    const auto it = cachedFeeds_.find(id);
    if (!refresh && !personalized && it != cachedFeeds_.end() &&
        it->second.hideShorts == hideShorts && Clock::now() < it->second.expires) {
        newpipe::logf("home: cache hit id=%s", id.c_str());
        if (displayedFeed_ != id || items_.empty()) displayFeed(it->second.feed);
        return;
    }
    if (id == "recommended" || id == "picks" || id == "live") {
        newpipe::release_grid_focus(this, gridBox);
        items_.clear();
        gridBox->clearViews();
        displayedFeed_.clear();
        statusLabel->setText("");
    }
    if (id == "picks" && !linked) {
        statusLabel->setText(newpipe::tr("topbar/sign_in"));
        return;
    }
    pendingId_ = id;
    loadingText_ = newpipe::tr("home/loading_category", newpipe::tr(id == "picks" ? "topbar/picks" : "settings/home_kiosk/options/" + id));
    newpipe::release_grid_focus(this, gridBox);
    scheduledLoad_ = std::make_shared<int>(0);
    std::weak_ptr<int> pending = scheduledLoad_;
    // Discard superseded category changes before they start network work.
    brls::delay(delay_ms, [this, pending, id, hideShorts, personalized, account, refresh]() {
        if (pending.expired()) return;
        newpipe::logf("home: request id=%s", id.c_str());
        brls::async([this, pending, id, hideShorts, personalized, account, refresh]() {
            if (pending.expired()) return;
            const auto start = Clock::now();
            // A catalog owns mutable caches. Do not share them with the UI or another job.
            auto feed = account ? account->feed(id, refresh, hideShorts, pending)
                                : newpipe::YouTubeCatalogService().get_home_feed(id);
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
            newpipe::logf("home: request done id=%s ms=%lld ok=%d", id.c_str(),
                          static_cast<long long>(ms), int(feed.has_value()));
            brls::sync([this, pending, id, hideShorts, personalized, feed = std::move(feed)]() mutable {
                if (pending.expired()) return;
                cancelLoad();
                if (!feed) {
                    if (items_.empty()) statusLabel->setText(newpipe::tr("home/load_failed"));
                    else brls::Application::notify(newpipe::tr("home/load_failed"));
                    return;
                }
                // Never reuse a signed-in recommendation feed across account changes.
                if (!personalized && feed->kiosk.id == id)
                    cachedFeeds_[id] = {*feed, Clock::now() + std::chrono::minutes(2), hideShorts};
                displayFeed(std::move(*feed));
            });
        });
    });
}

void HomeTab::displayFeed(newpipe::HomeFeed feed) {
    displayedFeed_ = feed.kiosk.id;
    items_ = std::move(feed.items);
    newpipe::logf("home: feed=%s items=%zu", displayedFeed_.c_str(), items_.size());
    buildGrid();
    if (displayedFeed_.rfind("account_", 0) == 0) {
        auto title = newpipe::tr("topbar/" + displayedFeed_);
        if (items_.empty()) title = newpipe::tr(category_ == "live" ? "topbar/no_live" : "topbar/no_videos");
        statusLabel->setText(title);
        return;
    }
    auto title = displayedFeed_ == "FEwhat_to_watch" ? newpipe::tr("topbar/personal")
        : displayedFeed_ == "recommended" ? newpipe::tr("topbar/general")
        : newpipe::tr("settings/home_kiosk/options/" + displayedFeed_);
    statusLabel->setText(newpipe::tr("common/count_with_title", title, items_.size()));
}

void HomeTab::buildGrid() {
    newpipe::release_grid_focus(this, gridBox);
    gridBox->clearViews();
    scrollFrame->setContentOffsetY(0, false);
    newpipe::append_video_rows(gridBox, items_,
        [this](size_t idx) { playStream(items_[idx]); },
        [this](size_t idx) { openStream(items_[idx]); });
}

brls::View* HomeTab::hitTest(brls::Point point) {
    return loadingText_.empty() ? brls::Box::hitTest(point) : nullptr;
}

brls::View* HomeTab::getDefaultFocus() {
    return loadingText_.empty() ? brls::Box::getDefaultFocus() : nullptr;
}

void HomeTab::draw(NVGcontext* vg, float x, float y, float w, float h,
                   brls::Style style, brls::FrameContext* ctx) {
    brls::Box::draw(vg, x, y, w, h, style, ctx);
    if (loadingText_.empty() || w < 100 || h < 150) return;
    nvgSave(vg);
    nvgIntersectScissor(vg, x, y, w, h);
    nvgBeginPath(vg);
    nvgRect(vg, x, y, w, h);
    nvgFillColor(vg, nvgRGBA(5, 8, 13, 185));
    nvgFill(vg);
    const float cx = x + w / 2, cy = y + h / 2;
    const float panel = std::min(320.f, w - 32.f);
    nvgBeginPath(vg);
    nvgRoundedRect(vg, cx - panel / 2, cy - 69, panel, 138, 18);
    nvgFillColor(vg, nvgRGB(35, 39, 48));
    nvgFill(vg);
    constexpr float tau = 6.2831853f;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
    const float angle = tau * (ms % 950) / 950.f;
    nvgStrokeWidth(vg, 5);
    nvgLineCap(vg, NVG_ROUND);
    nvgBeginPath(vg);
    nvgCircle(vg, cx, cy - 17, 24);
    nvgStrokeColor(vg, nvgRGB(70, 76, 87));
    nvgStroke(vg);
    nvgBeginPath(vg);
    nvgArc(vg, cx, cy - 17, 24, angle, angle + tau * .33f, NVG_CW);
    nvgStrokeColor(vg, nvgRGB(255, 83, 77));
    nvgStroke(vg);
    nvgFontFaceId(vg, statusLabel->getFont());
    nvgFontSize(vg, 20);
    nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, nvgRGB(248, 249, 252));
    nvgText(vg, cx, cy + 34, loadingText_.c_str(), nullptr);
    nvgRestore(vg);
}

void HomeTab::loadChannel(newpipe::StreamItem item) {
    cancelLoad();
    loadingText_ = newpipe::tr("queue/loading");
    scheduledLoad_ = std::make_shared<int>(0);
    std::weak_ptr<int> pending = scheduledLoad_;
    brls::async([this, pending, item = std::move(item)] {
        if (pending.expired()) return;
        auto feed = newpipe::YouTubeCatalogService().get_channel_feed(item);
        if (feed && !item.channel_name.empty()) feed->kiosk.title = item.channel_name;
        brls::sync([this, pending, feed = std::move(feed)]() mutable {
            if (pending.expired()) return;
            if (feed) showChannel(std::move(*feed));
            else {
                cancelLoad();
                statusLabel->setText(newpipe::tr("detail/channel_load_failed"));
            }
        });
    });
}

void HomeTab::showChannel(newpipe::HomeFeed feed) {
    cancelLoad();
    displayedFeed_ = "channel";
    items_ = std::move(feed.items);
    statusLabel->setText(newpipe::tr("common/count_with_title", feed.kiosk.title, items_.size()));
    gridBox->registerAction(newpipe::tr("hints/back"), brls::BUTTON_B, [this](brls::View*) {
        if (displayedFeed_ != "channel") return false;
        brls::Application::popActivity();
        return true;
    });
    buildGrid();
    if (gridBox->getDefaultFocus()) brls::Application::giveFocus(gridBox);
}

bool HomeTab::allowInitialInput() const {
    if (std::chrono::steady_clock::now() >= readyAt_) {
        return true;
    }

    newpipe::log_line("home: ignored startup input");
    return false;
}

void HomeTab::playStream(const newpipe::StreamItem& item) {
    if (!allowInitialInput() || !loadingText_.empty()) {
        return;
    }
    newpipe::logf("home: playStream url=%s", item.url.c_str());
    const auto request = newpipe::build_playback_request(item, std::nullopt, items_);
    if (!request.has_value()) {
        openStream(item);
        return;
    }

    std::string ignored_error;
    newpipe::LibraryStore::instance().add_history(item, &ignored_error);
    newpipe::logf("home: queue playback url=%s", request->url.c_str());
    newpipe::queue_playback(*request);
    brls::Application::quit();
}

void HomeTab::openStream(const newpipe::StreamItem& item) {
    if (!allowInitialInput() || !loadingText_.empty()) {
        return;
    }
    newpipe::logf("home: openStream url=%s", item.url.c_str());
    brls::Application::pushActivity(new StreamDetailActivity(item));
}
