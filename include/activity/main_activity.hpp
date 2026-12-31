#pragma once

#include <borealis.hpp>

#include "view/auto_tab_frame.hpp"
#include "newpipe/models.hpp"

class MainActivity : public brls::Activity {
public:
    MainActivity() = default;
    explicit MainActivity(newpipe::HomeFeed channel) : initialChannel_(std::move(channel)) {}

    CONTENT_FROM_XML_RES("activity/main.xml");

    void onContentAvailable() override;
    void onResume() override;

private:
    std::optional<newpipe::HomeFeed> initialChannel_;
    void buildHeader();
    void updateHeader();
    void readAccount();
    size_t revision_ = 0;
    size_t cookieRevision_ = 0;
    brls::Box* avatarBox_ = nullptr;
    brls::Label* accountLabel_ = nullptr;
    std::shared_ptr<int> accountRequest_;
    BRLS_BIND(brls::Box, header, "main/header");
    BRLS_BIND(AutoTabFrame, tabsFrame, "main/tabs");
};
