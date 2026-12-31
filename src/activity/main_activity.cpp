#include "activity/main_activity.hpp"

#include "newpipe/i18n.hpp"
#include "newpipe/log.hpp"
#include "view/svg_image.hpp"
#include "view/video_menu.hpp"
#include "newpipe/auth_store.hpp"
#include "newpipe/google_device.hpp"
#include "tab/home_tab.hpp"
#include "tab/subscriptions_tab.hpp"
#include "newpipe/settings_store.hpp"

namespace {

size_t startup_tab_index(const std::string& tab_id) {
    if (tab_id == "search") {
        return 1;
    }
    if (tab_id == "subscriptions") {
        return 2;
    }
    if (tab_id == "library") {
        return 7;
    }
    if (tab_id == "settings") {
        return 8;
    }
    if (tab_id == "home") {
        const auto category = newpipe::SettingsStore::instance().settings().home_kiosk;
        if (category == "live") return 4;
        if (category == "music") return 5;
        if (category == "gaming") return 6;
    }
    return 0;
}

}  // namespace

void MainActivity::onContentAvailable() {
    registerAction(newpipe::tr("queue/title"), brls::BUTTON_LT, [](brls::View*) {
        newpipe::open_play_queue();
        return true;
    });
    this->registerAction(newpipe::tr("common/info"), brls::ControllerButton::BUTTON_Y, [this](brls::View*) {
        auto* dialog = new brls::Dialog(newpipe::tr("app/info_body", APP_VERSION));
        dialog->addButton(newpipe::tr("hints/ok"), [] {});
        dialog->setCancelable(true);
        dialog->open();
        return true;
    });

    if (this->tabsFrame) {
        buildHeader();
        readAccount();
        tabsFrame->setTabChangedAction([this](size_t) { updateHeader(); });
        const size_t index = channelSource_ ? 0 : startup_tab_index(newpipe::SettingsStore::instance().settings().startup_tab);
        this->tabsFrame->setDefaultTabIndex(index);
        this->tabsFrame->focusTab(static_cast<int>(index));
        if (channelSource_) {
            if (auto* home = dynamic_cast<HomeTab*>(tabsFrame->getActiveTab()))
                home->loadChannel(std::move(*channelSource_));
            channelSource_.reset();
        }
        updateHeader();
    }
}

void MainActivity::onResume() {
    if (revision_ == newpipe::GoogleDevice::revision() &&
        cookieRevision_ == newpipe::AuthStore::instance().revision()) return;
    readAccount();
    if (auto* subs = dynamic_cast<SubscriptionsTab*>(tabsFrame->getActiveTab())) subs->onShow();
    if (auto* home = dynamic_cast<HomeTab*>(tabsFrame->getActiveTab())) home->onShow();
}

void MainActivity::readAccount() {
    revision_ = newpipe::GoogleDevice::revision();
    cookieRevision_ = newpipe::AuthStore::instance().revision();
    accountRequest_.reset();
    avatarBox_->clearViews();
    auto* fallback = new SVGImage();
    fallback->setDimensions(32, 32);
    fallback->setImageFromSVGRes("svg/account.svg");
    avatarBox_->addView(fallback);
    newpipe::GoogleDevice account;
    const bool linked = account.configure() && account.restore();
    const bool cookies = newpipe::AuthStore::instance().has_session();
    accountLabel_->setText(newpipe::tr(linked ? "topbar/google" : cookies ? "topbar/cookie" : "topbar/guest"));
    if (!linked) return;
    if (!account.displayName.empty()) accountLabel_->setText(account.displayName);
    accountRequest_ = std::make_shared<int>(0);
    std::weak_ptr<int> pending = accountRequest_;
    brls::async([this, pending, account = std::move(account)]() mutable {
        if (pending.expired()) return;
        auto oldName = account.displayName;
        std::string avatarUrl;
        auto name = account.channelName(&avatarUrl);
        brls::sync([this, pending, account = std::move(account), oldName, name]() {
            if (pending.expired() || revision_ != newpipe::GoogleDevice::revision() || name.empty()) return;
            accountLabel_->setText(name);
            if (oldName != name) account.rememberProfile();
        });
        if (pending.expired() || avatarUrl.empty()) return;
        auto bytes = newpipe::GoogleDevice::fetchProfileImage(avatarUrl);
        brls::sync([this, pending, bytes = std::move(bytes)] {
            if (pending.expired() || revision_ != newpipe::GoogleDevice::revision()) return;
            if (bytes.empty()) return;
            auto* photo = new brls::Image();
            photo->setDimensions(32, 32);
            photo->setCornerRadius(16);
            photo->setScalingType(brls::ImageScalingType::FILL);
            photo->setInterpolation(brls::ImageInterpolation::LINEAR);
            photo->setImageFromMem(reinterpret_cast<const unsigned char*>(bytes.data()), int(bytes.size()));
            if (photo->getTexture() <= 0) {
                delete photo;
                return;
            }
            avatarBox_->clearViews();
            avatarBox_->addView(photo);
            newpipe::log_line("google: profile image ready");
        });
    });
}

void MainActivity::buildHeader() {
    auto* spacer = new brls::Box();
    spacer->setGrow(1);
    header->addView(spacer);
    auto* box = new brls::Box(brls::Axis::ROW);
    box->setHeight(40);
    box->setCornerRadius(20);
    box->setHighlightCornerRadius(20);
    box->setPadding(0, 16, 0, 4);
    box->setAlignItems(brls::AlignItems::CENTER);
    box->setFocusable(true);
    box->setBackgroundColor(nvgRGB(48, 54, 64));
    avatarBox_ = new brls::Box(brls::Axis::ROW);
    avatarBox_->setDimensions(32, 32);
    avatarBox_->setMarginRight(10);
    avatarBox_->setShrink(0);
    box->addView(avatarBox_);
    accountLabel_ = new brls::Label();
    accountLabel_->setFontSize(18);
    accountLabel_->setSingleLine(true);
    accountLabel_->setMaxWidth(470);
    accountLabel_->setTextColor(nvgRGB(232, 234, 239));
    box->addView(accountLabel_);
    box->registerClickAction([this](brls::View*) {
        tabsFrame->focusTab(2);
        if (auto* subs = dynamic_cast<SubscriptionsTab*>(tabsFrame->getActiveTab()))
            subs->googleAction();
        return true;
    });
    box->registerAction(newpipe::tr("hints/back"), brls::BUTTON_B, [this](brls::View*) {
        brls::Application::giveFocus(tabsFrame);
        return true;
    });
    box->addGestureRecognizer(new brls::TapGestureRecognizer(box));
    header->addView(box);
    tabsFrame->getTab(size_t{0})->setCustomNavigationRoute(brls::FocusDirection::UP, box);
    box->setCustomNavigationRoute(brls::FocusDirection::DOWN, tabsFrame);
}

void MainActivity::updateHeader() {
    if (auto* subs = dynamic_cast<SubscriptionsTab*>(tabsFrame->getActiveTab()))
        subs->accountChanged = [this] { readAccount(); };
}
