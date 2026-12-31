#pragma once

#include <chrono>
#include <memory>
#include <vector>
#include <unordered_map>

#include <borealis.hpp>

#include "newpipe/models.hpp"
#include "newpipe/settings_store.hpp"
#include "newpipe/youtube_catalog_service.hpp"
#include "view/auto_tab_frame.hpp"

class HomeTab : public AttachedView {
public:
    explicit HomeTab(std::string category = "recommended");

    void onCreate() override;
    void draw(NVGcontext* vg, float x, float y, float w, float h,
              brls::Style style, brls::FrameContext* ctx) override;
    brls::View* hitTest(brls::Point point) override;
    brls::View* getDefaultFocus() override;
    void loadChannel(newpipe::StreamItem item);
    void showChannel(newpipe::HomeFeed feed);
    void onShow() override;
    void onHide() override;

    static brls::View* create() { return new HomeTab(); }

private:
    void scheduleLoadHome(long delay_ms, bool refresh = false);
    void displayFeed(newpipe::HomeFeed feed);
    void cancelLoad();
    void buildGrid();
    bool allowInitialInput() const;
    void playStream(const newpipe::StreamItem& item);
    void openStream(const newpipe::StreamItem& item);

    BRLS_BIND(brls::Label, statusLabel, "home/status");
    BRLS_BIND(brls::ScrollingFrame, scrollFrame, "home/scroll");
    BRLS_BIND(brls::Box, gridBox, "home/grid");

    newpipe::YouTubeCatalogService service_;
    const std::string category_;
    std::vector<newpipe::StreamItem> items_;
    std::string displayedFeed_;
    using Clock = std::chrono::steady_clock;
    struct CachedFeed {
        newpipe::HomeFeed feed;
        Clock::time_point expires;
        bool hideShorts;
    };
    std::unordered_map<std::string, CachedFeed> cachedFeeds_;
    std::shared_ptr<int> scheduledLoad_;
    std::string pendingId_;
    std::string loadingText_;
    std::chrono::steady_clock::time_point readyAt_;
};
