#include "tab/subscriptions_tab.hpp"
#include <cmath>

#include "activity/stream_detail_activity.hpp"
#include "newpipe/auth_store.hpp"
#include "newpipe/i18n.hpp"
#include "newpipe/library_store.hpp"
#include "newpipe/log.hpp"
#include "newpipe/playback_helper.hpp"
#include "newpipe/runtime.hpp"
#include "view/video_grid.hpp"
#include "view/tab_focus.hpp"


SubscriptionsTab::SubscriptionsTab() : service_() {
    this->inflateFromXMLRes("xml/tabs/subscriptions.xml");
    newpipe::log_line("subscriptions: construct");
    readyAt_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(700);

    this->refresh();
}

void SubscriptionsTab::onCreate() {
    // Handle Back inside this tab before the frame moves focus to the sidebar.
    auto back = [this](brls::View*) { return backToChannels(); };
    for (brls::View* view : std::vector<brls::View*>{gridBox, backChip, getTabBar()})
        view->registerAction(newpipe::tr("hints/back"), brls::BUTTON_B, back, true);
    backChip->registerClickAction(back);
    backChip->addGestureRecognizer(new brls::TapGestureRecognizer(backChip));
    this->registerTabAction(newpipe::tr("google/action"), brls::BUTTON_LB, [this](brls::View*) {
        googleAction();
        return true;
    });
    // Keep these shortcuts available while focus is on the sidebar.
    this->registerTabAction(newpipe::tr("common/refresh"), brls::ControllerButton::BUTTON_X, [this](brls::View*) {
        refresh();
        return true;
    });
    this->registerTabAction(newpipe::tr("subscriptions/session_action"), brls::ControllerButton::BUTTON_RB, [this](brls::View*) {
        if (signingIn_) refresh();
        this->openSessionDialog();
        return true;
    });
}

bool SubscriptionsTab::allowInitialInput() const {
    return std::chrono::steady_clock::now() >= readyAt_;
}

void SubscriptionsTab::refresh() {
    if (backChip->isFocused() && getTabBar()) brls::Application::giveFocus(getTabBar());
    revision_ = newpipe::GoogleDevice::revision();
    const auto cookieRevision = newpipe::AuthStore::instance().revision();
    if (cookieRevision_ != cookieRevision) {
        cookieRevision_ = cookieRevision;
        if (accountChanged) accountChanged();
    }
    clearGrid();
    currentChannel_.clear();
    backChip->setVisibility(brls::Visibility::GONE);
    loadingText_.clear();
    cookieRequest_.reset();
    channelRequest_.reset();
    google_.reset();
    signingIn_ = false;
    auto account = std::make_shared<newpipe::GoogleDevice>();
    if (account->configure() && account->restore()) {
        google_ = account;
        service_.load_auth_session(nullptr);
        runGoogle(Job::Page);
        return;
    }
    newpipe::log_line("subscriptions: refresh");

    std::string auth_error;
    if (!this->service_.load_auth_session(&auth_error)) {
        if (this->statusLabel) {
            this->statusLabel->setText(
                auth_error.empty() ? newpipe::tr("subscriptions/session_load_failed") : auth_error);
        }
        if (this->bodyLabel) {
            this->bodyLabel->setText(newpipe::tr("subscriptions/session_load_failed_body"));
        }
        this->clearGrid();
        return;
    }

    if (!this->service_.has_auth_session()) {
        this->showSignedOutState();
        return;
    }

    clearGrid();
    loadingText_ = newpipe::tr("google/videos_loading");
    cookieRequest_ = std::make_shared<int>(0);
    std::weak_ptr<int> pending = cookieRequest_;
    brls::async([this, pending]() {
        if (pending.expired()) return;
        newpipe::YouTubeCatalogService catalog;
        auto feed = catalog.get_subscriptions_feed();
        brls::sync([this, pending, feed = std::move(feed), error = catalog.error_message()]() {
            if (pending.expired()) return;
            cookieRequest_.reset();
            loadingText_.clear();
            showCookieFeed(feed, error);
        });
    });
}

void SubscriptionsTab::showCookieFeed(const std::optional<newpipe::HomeFeed>& feed,
                                      const std::string& error) {
    if (!feed.has_value()) {
        if (this->statusLabel) {
            this->statusLabel->setText(error.empty()
                    ? newpipe::tr("subscriptions/feed_load_failed")
                    : error);
        }
        const auto session = this->service_.auth_session();
        if (this->bodyLabel) {
            std::string body = newpipe::tr("subscriptions/feed_load_failed_body");
            if (!session.source_path.empty()) {
                body += "\n\n" + newpipe::tr("subscriptions/current_source", session.source_path);
            }
            this->bodyLabel->setText(body);
        }
        this->clearGrid();
        return;
    }

    this->items_ = feed->items;
    this->buildGrid();

    if (this->statusLabel) {
        this->statusLabel->setText(newpipe::tr("common/count_with_title", feed->kiosk.title, this->items_.size()));
    }
    if (this->bodyLabel) {
        const auto session = this->service_.auth_session();
        std::string session_name;
        if (!session.display_name.empty()) {
            session_name = session.display_name;
        } else if (!session.source_path.empty()) {
            session_name = session.source_path;
        } else {
            session_name = newpipe::tr("settings/session/saved");
        }
        std::string body = newpipe::tr("subscriptions/session_prefix", session_name);
        body += "\n" + newpipe::tr("subscriptions/controls");
        this->bodyLabel->setText(body);
    }
}

void SubscriptionsTab::buildGrid() {
    if (!this->gridBox) {
        return;
    }

    newpipe::release_grid_focus(this, this->gridBox);
    this->gridBox->clearViews();
    newpipe::append_video_rows(gridBox, items_,
        [this](size_t idx) { playStream(items_[idx]); },
        [this](size_t idx) { openStream(items_[idx]); });
}

void SubscriptionsTab::clearGrid() {
    this->items_.clear();
    if (this->gridBox) {
        newpipe::release_grid_focus(this, this->gridBox);
        this->gridBox->clearViews();
    }
}

void SubscriptionsTab::showSignedOutState() {
    this->clearGrid();
    auto* login = new brls::Button();
    login->setText(newpipe::tr("google/action"));
    login->setHeight(60);
    login->registerClickAction([this](brls::View*) {
        googleAction();
        return true;
    });
    gridBox->addView(login);
    if (this->statusLabel) {
        this->statusLabel->setText(newpipe::tr("subscriptions/signed_out_title"));
    }
    if (this->bodyLabel) {
        const std::string body = newpipe::tr(
            "subscriptions/signed_out_body", newpipe::default_auth_import_path());
        this->bodyLabel->setText(body);
    }
}

void SubscriptionsTab::openSessionDialog() {
    const auto session = this->service_.auth_session();

    std::string body;
    if (this->service_.has_auth_session()) {
        if (!session.source_path.empty()) {
            body = newpipe::tr("subscriptions/session_dialog/saved", session.source_path);
        } else if (!session.source_label.empty()) {
            body = newpipe::tr("subscriptions/session_dialog/saved", session.source_label);
        } else {
            body = newpipe::tr("subscriptions/session_dialog/saved", "manual");
        }
    } else {
        body = newpipe::tr("subscriptions/session_dialog/signed_out", newpipe::default_auth_import_path());
    }

    // Borealis dismisses the dialog before invoking a button callback.
    auto* dialog = new brls::Dialog(body);
    dialog->addButton(newpipe::tr("subscriptions/session_dialog/load_file"), [this]() {
        std::string error;
        if (this->service_.import_auth_session_from_file({}, &error)) {
            brls::Application::notify(newpipe::tr("subscriptions/session_dialog/load_file_done"));
        } else {
            brls::Application::notify(
                error.empty() ? newpipe::tr("subscriptions/session_dialog/load_file_failed") : error);
        }
        this->refresh();
    });
    dialog->addButton(newpipe::tr("subscriptions/session_dialog/input_cookie"), [this]() {
        brls::Application::getImeManager()->openForText(
            [this](const std::string& text) { this->handleManualCookieInput(text); },
            newpipe::tr("subscriptions/session_dialog/ime_title"),
            newpipe::tr("subscriptions/session_dialog/ime_subtitle"),
            4096,
            "");
    });
    if (this->service_.has_auth_session()) {
        dialog->addButton(newpipe::tr("subscriptions/session_dialog/logout"), [this]() {
            std::string error;
            if (this->service_.clear_auth_session(&error)) {
                brls::Application::notify(newpipe::tr("subscriptions/session_dialog/logout_done"));
            } else {
                brls::Application::notify(
                    error.empty() ? newpipe::tr("subscriptions/session_dialog/logout_failed") : error);
            }
            this->refresh();
        });
    } else {
        // Dialog supports three buttons. With a saved session B cancels.
        dialog->addButton(newpipe::tr("common/close"), [] {});
    }
    dialog->setCancelable(true);
    dialog->open();
}

void SubscriptionsTab::handleManualCookieInput(const std::string& text) {
    if (text.empty()) {
        brls::Application::notify(newpipe::tr("subscriptions/session_dialog/empty_input"));
        return;
    }

    std::string error;
    if (this->service_.update_auth_session_from_cookie(text, "manual input", &error)) {
        brls::Application::notify(newpipe::tr("subscriptions/session_dialog/save_cookie_done"));
    } else {
        brls::Application::notify(
            error.empty() ? newpipe::tr("subscriptions/session_dialog/save_cookie_failed") : error);
    }
    this->refresh();
}

void SubscriptionsTab::playStream(const newpipe::StreamItem& item) {
    if (!allowInitialInput()) {
        return;
    }
    newpipe::logf("subscriptions: playStream url=%s", item.url.c_str());
    // A watch URL is enough for the player. Keep detail requests on Y.
    const auto request = newpipe::build_playback_request(item, std::nullopt, items_);
    if (!request.has_value()) {
        this->openStream(item);
        return;
    }

    std::string ignored_error;
    newpipe::LibraryStore::instance().add_history(item, &ignored_error);
    newpipe::queue_playback(*request);
    brls::Application::quit();
}

void SubscriptionsTab::openStream(const newpipe::StreamItem& item) {
    if (!allowInitialInput()) {
        return;
    }
    brls::Application::pushActivity(new StreamDetailActivity(item));
}


brls::View* SubscriptionsTab::hitTest(brls::Point point) {
    return loadingText_.empty() ? brls::Box::hitTest(point) : nullptr;
}

void SubscriptionsTab::draw(NVGcontext* vg, float x, float y, float w, float h,
                            brls::Style style, brls::FrameContext* ctx) {
    brls::Box::draw(vg, x, y, w, h, style, ctx);
    if (loadingText_.empty() || w < 80 || h < 100) return;

    // Draw over the content without changing layout or capturing the sidebar.
    nvgSave(vg);
    nvgIntersectScissor(vg, x, y, w, h);
    auto fill = [vg](float left, float top, float width, float height, float r, NVGcolor color) {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, left, top, width, height, r);
        nvgFillColor(vg, color);
        nvgFill(vg);
    };
    fill(x, y, w, h, 0, nvgRGBA(5, 8, 13, 180));
    const float cx = x + w / 2, cy = y + h / 2;
    const float panel = std::min(360.f, w - 24.f);
    fill(cx - panel / 2, cy - 56, panel, 112, 16, nvgRGB(35, 39, 48));
    nvgFontFaceId(vg, statusLabel->getFont());
    nvgFontSize(vg, 20);
    nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, nvgRGB(248, 249, 252));
    nvgText(vg, cx, cy - 14, loadingText_.c_str(), nullptr);
    const float track = panel - 48, left = cx - track / 2;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    const float phase = 0.5f - 0.5f * std::cos((ms % 1600) * 0.0039269908f);
    fill(left, cy + 17, track, 6, 3, nvgRGB(70, 76, 87));
    fill(left + track * .7f * phase, cy + 17, track * .3f, 6, 3, nvgRGB(255, 80, 75));
    nvgRestore(vg);
}
