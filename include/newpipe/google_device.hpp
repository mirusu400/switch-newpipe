#pragma once
#include <string>
#include <memory>
#include "newpipe/models.hpp"
#include <vector>

namespace newpipe {
struct GoogleChannel {
    std::string id, name, avatar;
};

struct GoogleDevice {
    std::string id, secret, device, url, code, refresh, access, next;
    int interval = 5, lifetime = 0;
    std::vector<GoogleChannel> channels;

    bool configure();
    bool restore();
    std::string channelId, displayName;
    bool save() const;
    void rememberProfile() const;
    std::vector<std::string> accounts(int& selected) const;
    bool selectAccount(int index) const;
    bool logout() const;
    static size_t revision();
    // Empty means success. Other values are translation keys or "pending".
    std::string start();
    std::string poll();
    std::string channelName(std::string* avatarUrl = nullptr);
    static std::string fetchProfileImage(const std::string& url);
    std::string loadPage(bool ranked = false);
    std::optional<HomeFeed> feed(const std::string& category, bool advance, bool hideShorts,
                                 std::weak_ptr<int> pending);
private:
    std::string authorize();
    struct Snapshot;
    static std::shared_ptr<Snapshot> current;
    std::shared_ptr<Snapshot> snapshot;
};
}
