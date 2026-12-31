#include "tab/subscriptions_tab.hpp"
#include "view/grid_row.hpp"
#include "newpipe/i18n.hpp"
#include "newpipe/auth_store.hpp"
#include "newpipe/log.hpp"
#include "qrcodegen/qrcodegen.h"
#include <cmath>
#include <borealis/views/dropdown.hpp>
#include "newpipe/image_loader.hpp"
#include <algorithm>

namespace {
using Clock = std::chrono::steady_clock;
using Google = newpipe::GoogleDevice;

class QrView final : public brls::Box {
    static constexpr int capacity = qrcodegen_BUFFER_LEN_FOR_VERSION(10);
    uint8_t data[capacity]{};
public:
    explicit QrView(const std::string& url) {
        uint8_t tmp[capacity]{};
        if (qrcodegen_encodeText(url.c_str(), tmp, data, qrcodegen_Ecc_MEDIUM,
                                 1, 10, qrcodegen_Mask_AUTO, true))
            setHeight(284);
        else setVisibility(brls::Visibility::GONE);
    }

    void draw(NVGcontext* vg, float x, float y, float w, float h,
              brls::Style, brls::FrameContext*) override {
        const int n = qrcodegen_getSize(data);
        const float unit = std::floor(std::min(w, h) / (n + 8));
        const float side = unit * (n + 8);
        x = std::round(x + (w - side) / 2);
        y = std::round(y + (h - side) / 2);
        nvgSave(vg);
        nvgShapeAntiAlias(vg, 0);
        nvgBeginPath(vg);
        nvgRect(vg, x, y, side, side);
        nvgFillColor(vg, nvgRGB(255,255,255));
        nvgFill(vg);
        nvgBeginPath(vg);
        for (int row = 0; row < n; ++row)
            for (int col = 0; col < n; ++col)
                if (qrcodegen_getModule(data, col, row))
                    nvgRect(vg, x + (4 + col) * unit, y + (4 + row) * unit, unit, unit);
        nvgFillColor(vg, nvgRGB(0,0,0));
        nvgFill(vg);
        nvgRestore(vg);
    }
};
}

void SubscriptionsTab::onHide() {
    if (channelRequest_) {
        channelRequest_.reset();
        loadingText_.clear();
    }
    if (signingIn_) {
        loadingText_.clear();
        google_.reset();
        signingIn_ = false;
        restoreOnShow_ = true;
    }
}

void SubscriptionsTab::onShow() {
    if (restoreOnShow_ || revision_ != Google::revision() ||
        cookieRevision_ != newpipe::AuthStore::instance().revision()) {
        restoreOnShow_ = false;
        refresh();
    }
}

void SubscriptionsTab::googleAction() {
    if (signingIn_) {
        refresh();
        return;
    }
    Google device;
    if (!device.configure()) return googleError("setup");
    int selected = -1;
    auto names = device.accounts(selected);
    if (names.empty()) return startLogin();
    for (size_t i = 0; i < names.size(); ++i)
        if (names[i].empty()) names[i] = newpipe::tr("google/account", i + 1);
    const int count = int(names.size());
    names.push_back(newpipe::tr(newpipe::AuthStore::instance().has_session() ? "topbar/cookie" : "topbar/guest"));
    names.push_back(newpipe::tr("google/add"));
    if (selected >= 0) names.push_back(newpipe::tr("google/logout"));
    auto* menu = new brls::Dropdown(newpipe::tr("google/accounts"), names, [](int) {},
        selected < 0 ? count : selected, [this, count, selected](int choice) {
            if (choice < 0) return;
            if (choice <= count) {
                const int index = choice == count ? -1 : choice;
                if (index != selected) changeAccount(index);
                else backToChannels();
                return;
            }
            if (choice == count + 1) return startLogin();
            auto* dialog = new brls::Dialog(newpipe::tr("google/logout_prompt"));
            dialog->addButton(newpipe::tr("google/logout"), [this]() { changeAccount(-2); });
            dialog->addButton(newpipe::tr("common/close"), [] {});
            dialog->setCancelable(true);
            dialog->open();
        });
    brls::Application::pushActivity(new brls::Activity(menu));
}

void SubscriptionsTab::changeAccount(int index) {
    Google device;
    if (!device.configure() || !(index == -2 ? device.logout() : device.selectAccount(index))) {
        brls::Application::notify(newpipe::tr("google/storage"));
        return;
    }
    if (accountChanged) accountChanged();
    refresh();
}

void SubscriptionsTab::startLogin() {
    if (backChip->isFocused()) brls::Application::giveFocus(getTabBar());
    currentChannel_.clear();
    backChip->setVisibility(brls::Visibility::GONE);
    cookieRequest_.reset();
    google_ = std::make_shared<Google>();
    newpipe::log_line("google: requesting device authorization");
    signingIn_ = true;
    if (!google_->configure()) return googleError("setup");
    runGoogle(Job::Start);
}

void SubscriptionsTab::googleError(const std::string& key) {
    newpipe::log_line("google: failed " + key);
    if (signingIn_) google_.reset();
    signingIn_ = false;
    clearGrid();
    loadingText_.clear();
    statusLabel->setText(newpipe::tr("google/action"));
    bodyLabel->setText(newpipe::tr("google/" + key));
}

void SubscriptionsTab::runGoogle(Job job) {
    channelRequest_.reset();
    if (job != Job::Poll) {
        clearGrid();
        scrollFrame->setContentOffsetY(0, false);
        loadingText_ = newpipe::tr("google/loading");
        statusLabel->setText("");
        bodyLabel->setText("");
    } else if (Clock::now() >= deadline_) return googleError("expired");

    // Each login/refresh owns one handle. A late result cannot update a replaced tab or save a canceled login.
    std::weak_ptr<Google> handle = google_;
    brls::async([this, job, handle, state = *google_]() mutable {
        if (handle.expired()) return;
        auto result = job == Job::Start ? state.start() :
                      job == Job::Poll ? state.poll() : state.loadPage();
        if (job == Job::Poll && result.empty() && !handle.expired()) state.channelName();
        brls::sync([this, job, handle, state = std::move(state), result]() mutable {
            auto account = handle.lock();
            if (!account) return;
            *account = std::move(state);
            loadingText_.clear();
            if (!result.empty() && result != "pending") return googleError(result);
            if (job == Job::Page) return showChannels();
            if (job == Job::Start) {
                deadline_ = Clock::now() + std::chrono::seconds(account->lifetime);
                statusLabel->setText(newpipe::tr("google/scan"));
                std::string instructions = account->url;
                if (account->secret.empty())
                    instructions += "\n" + newpipe::tr("google/service", account->id);
                bodyLabel->setText(instructions);
                gridBox->addView(new QrView(account->url));
                auto* code = new brls::Label();
                code->setHorizontalAlign(brls::HorizontalAlign::CENTER);
                code->setFontSize(36);
                code->setText(account->code);
                gridBox->addView(code);
                newpipe::log_line("google: waiting for approval");
            } else if (result.empty()) {
                if (!account->save()) return googleError("storage");
                newpipe::log_line("google: session saved");
                revision_ = Google::revision();
                signingIn_ = false;
                if (accountChanged) accountChanged();
                runGoogle(Job::Page);
                return;
            }
            auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline_ - Clock::now()).count();
            if (remaining <= 0) return googleError("expired");
            brls::delay(std::min<long long>(account->interval * 1000, remaining + 1), [this, handle]() {
                if (!handle.expired()) runGoogle(Job::Poll);
            });
        });
    });
}

bool SubscriptionsTab::backToChannels() {
    if (channelRequest_) {
        channelRequest_.reset();
        loadingText_.clear();
        return true;
    }
    if (currentChannel_.empty() || !google_) return false;
    auto restore = std::move(currentChannel_);
    currentChannel_.clear();
    if (backChip->isFocused()) brls::Application::giveFocus(getTabBar());
    backChip->setVisibility(brls::Visibility::GONE);
    clearGrid();
    showChannels(restore);
    return true;
}

void SubscriptionsTab::showChannels(const std::string& restoreId) {
    brls::Box* selected = nullptr;
    newpipe::log_line("google: channel page loaded");
    statusLabel->setText(newpipe::tr("google/channels"));
    bodyLabel->setText(newpipe::tr(google_->channels.empty() ? "google/empty" : "google/controls"));
    // Keep the initial behind the image while loading or if decoding fails.
    brls::Box* row = nullptr;
    size_t index = 0;
    for (const auto& channel : google_->channels) {
        if (index++ % 3 == 0) {
            row = new newpipe::GridRow();
            row->setMarginBottom(12);
            gridBox->addView(row);
        }
        auto* card = new brls::Box(brls::Axis::ROW);
        card->setWidthPercentage(32);
        card->setHeight(94);
        card->setMarginRight(10);
        card->setPadding(14);
        card->setCornerRadius(14);
        card->setFocusable(true);
        card->setAlignItems(brls::AlignItems::CENTER);
        card->setBackgroundColor(nvgRGB(32, 36, 44));

        auto* badge = new brls::Box(brls::Axis::COLUMN);
        badge->setWidth(54);
        badge->setHeight(54);
        badge->setCornerRadius(27);
        badge->setMarginRight(14);
        badge->setJustifyContent(brls::JustifyContent::CENTER);
        unsigned hue = 0;
        for (unsigned char c : channel.id) hue = (hue * 31 + c) % 360;
        badge->setBackgroundColor(nvgHSL(hue / 360.f, 0.56f, 0.36f));
        auto* initial = new brls::Label();
        size_t end = 1;
        while (end < channel.name.size() && (channel.name[end] & 0xc0) == 0x80) ++end;
        initial->setText(channel.name.empty() ? "?" : channel.name.substr(0, end));
        initial->setTextColor(nvgRGB(255, 255, 255));
        initial->setHorizontalAlign(brls::HorizontalAlign::CENTER);
        initial->setFontSize(25);
        badge->addView(initial);
        if (!channel.avatar.empty()) {
            auto* photo = new brls::Image();
            photo->setPositionType(brls::PositionType::ABSOLUTE);
            photo->setPositionTop(0);
            photo->setPositionLeft(0);
            photo->setWidth(54);
            photo->setHeight(54);
            photo->setCornerRadius(27);
            photo->setScalingType(brls::ImageScalingType::FILL);
            photo->setInterpolation(brls::ImageInterpolation::LINEAR);
            badge->addView(photo);
            newpipe::ImageLoader::instance().load(channel.avatar, photo);
        }
        card->addView(badge);

        auto* name = new brls::Label();
        name->setFontSize(18);
        name->setTextColor(nvgRGB(248, 249, 252));
        name->setSingleLine(true);
        name->setShrink(1);
        name->setText(channel.name);
        card->addView(name);
        card->registerClickAction([this, channel](brls::View*) {
            openChannel(channel);
            return true;
        });
        card->addGestureRecognizer(new brls::TapGestureRecognizer(card));
        row->addView(card);
        if (channel.id == restoreId) selected = card;
    }
    if (!google_->next.empty()) {
        auto* more = new brls::Button();
        more->setText(newpipe::tr("google/more"));
        more->registerClickAction([this](brls::View*) {
            if (loadingText_.empty()) runGoogle(Job::Page);
            return true;
        });
        gridBox->addView(more);
    }
    if (selected) {
        scrollFrame->setContentOffsetY(0, false);
        brls::Application::giveFocus(selected);
    }
}


void SubscriptionsTab::openChannel(const newpipe::GoogleChannel& channel) {
    if (!loadingText_.empty()) return;
    channelRequest_ = std::make_shared<int>(0);
    std::weak_ptr<int> pending = channelRequest_;
    loadingText_ = newpipe::tr("google/videos_loading");
    brls::async([this, pending, channel]() {
        if (pending.expired()) return;
        newpipe::StreamItem item{};
        item.channel_name = channel.name;
        item.channel_id = channel.id;
        newpipe::YouTubeCatalogService catalog;
        auto feed = catalog.get_channel_feed(item);
        brls::sync([this, pending, channel, feed = std::move(feed)]() mutable {
            if (pending.expired()) return;
            channelRequest_.reset();
            loadingText_.clear();
            if (!feed || feed->items.empty()) {
                brls::Application::notify(newpipe::tr("detail/channel_load_failed"));
                return;
            }
            currentChannel_ = channel.id;
            showVideos(channel.name, std::move(feed->items));
        });
    });
}

void SubscriptionsTab::showVideos(std::string title, std::vector<newpipe::StreamItem> videos) {
    items_ = std::move(videos);
    statusLabel->setText(title);
    bodyLabel->setText(newpipe::tr("feed/subtitle"));
    backChip->setVisibility(brls::Visibility::VISIBLE);
    buildGrid();
    scrollFrame->setContentOffsetY(0, false);
    if (getTabBar()->isActive()) brls::Application::giveFocus(gridBox);
}
