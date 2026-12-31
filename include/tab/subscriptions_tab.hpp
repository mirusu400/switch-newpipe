#pragma once

#include <chrono>
#include <memory>
#include "newpipe/google_device.hpp"
#include <string>
#include <vector>

#include <borealis.hpp>

#include "newpipe/models.hpp"
#include "newpipe/youtube_catalog_service.hpp"
#include "view/auto_tab_frame.hpp"

class SubscriptionsTab : public AttachedView {
public:
    SubscriptionsTab();

    void onCreate() override;
    std::function<void()> accountChanged;
    bool backToChannels();
    void googleAction();
    void onHide() override;
    void draw(NVGcontext* vg, float x, float y, float w, float h,
              brls::Style style, brls::FrameContext* ctx) override;
    brls::View* hitTest(brls::Point point) override;
    void onShow() override;

    static brls::View* create() { return new SubscriptionsTab(); }

private:
    enum class Job { Start, Poll, Page };
    void startLogin();
    void changeAccount(int index);
    size_t revision_ = 0;
    size_t cookieRevision_ = 0;
    void runGoogle(Job job);
    void showChannels(const std::string& restoreId = {});
    std::string currentChannel_;
    void showVideos(std::string title, std::vector<newpipe::StreamItem> videos);
    BRLS_BIND(brls::Box, backChip, "subscriptions/back");
    void openChannel(const newpipe::GoogleChannel& channel);
    std::shared_ptr<int> channelRequest_;
    void googleError(const std::string& key);
    std::shared_ptr<newpipe::GoogleDevice> google_;
    std::chrono::steady_clock::time_point deadline_;
    bool signingIn_ = false;
    bool restoreOnShow_ = false;
    void refresh();
    void buildGrid();
    void clearGrid();
    void showSignedOutState();
    void openSessionDialog();
    void handleManualCookieInput(const std::string& text);
    bool allowInitialInput() const;
    void playStream(const newpipe::StreamItem& item);
    void openStream(const newpipe::StreamItem& item);

    BRLS_BIND(brls::Label, statusLabel, "subscriptions/status");
    BRLS_BIND(brls::Label, bodyLabel, "subscriptions/body");
    std::string loadingText_;
    void showCookieFeed(const std::optional<newpipe::HomeFeed>& feed, const std::string& error);
    std::shared_ptr<int> cookieRequest_;
    BRLS_BIND(brls::ScrollingFrame, scrollFrame, "subscriptions/scroll");
    BRLS_BIND(brls::Box, gridBox, "subscriptions/grid");

    newpipe::YouTubeCatalogService service_;
    std::vector<newpipe::StreamItem> items_;
    std::chrono::steady_clock::time_point readyAt_;
};
