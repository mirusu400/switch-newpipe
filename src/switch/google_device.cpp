#include "newpipe/google_device.hpp"
#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <cstdio>
#include <fstream>
#include <algorithm>
#include <chrono>
#include <mutex>
#include "newpipe/log.hpp"

namespace newpipe {
namespace {
using Json = nlohmann::json;
constexpr auto config = "sdmc:/switch/switch_newpipe_google.json";
constexpr auto session = "sdmc:/switch/switch_newpipe_google_session.json";
constexpr auto tokenUrl = "https://oauth2.googleapis.com/token";
#ifdef NEWPIPE_OAUTH_ORIGIN
constexpr auto origin = NEWPIPE_OAUTH_ORIGIN;
#else
constexpr auto origin = "";
#endif

Json read(const char* path) {
    std::ifstream in(path);
    return in ? Json::parse(in, nullptr, false) : Json();
}

std::string field(const Json& obj, const char* key) {
    auto it = obj.find(key);
    return it != obj.end() && it->is_string() ? it->get<std::string>() : "";
}

int seconds(const Json& obj, const char* key, int fallback) {
    auto it = obj.find(key);
    return it != obj.end() && it->is_number_integer() && *it > 0 && *it <= 86400
        ? it->get<int>() : fallback;
}

std::string encode(const std::string& value) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : value) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') out += c;
        else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
    }
    return out;
}

size_t append(char* bytes, size_t size, size_t count, void* data) {
    auto& out = *static_cast<std::string*>(data);
    if (out.size() + size * count > 1024 * 1024) return 0;
    out.append(bytes, size * count);
    return size * count;
}

// Keep OAuth separate from the catalog's permissive TLS and redirect settings.
std::string requestBody(const std::string& url, const std::string& form, const std::string& bearer,
                        CURL* connection, long timeout) {
    auto* curl = connection ? connection : curl_easy_init();
    if (!curl) return {};
    std::string body;
    curl_slist* headers = nullptr;
    if (!bearer.empty()) {
        headers = curl_slist_append(nullptr, ("Authorization: Bearer " + bearer).c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    }
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, append);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    if (!form.empty()) curl_easy_setopt(curl, CURLOPT_POSTFIELDS, form.c_str());
    auto result = curl_easy_perform(curl);
    if (connection) curl_easy_reset(curl);
    else curl_easy_cleanup(curl);
    curl_slist_free_all(headers);
    if (result != CURLE_OK) return {};
    return body;
}

Json request(const std::string& url, const std::string& form, const std::string& bearer = {},
             CURL* connection = nullptr) {
    auto body = requestBody(url, form, bearer, connection, 15L);
    return body.empty() ? Json() : Json::parse(body, nullptr, false);
}

std::string thumbnailUrl(const Json& snippet) {
    if (!snippet.contains("thumbnails")) return {};
    const auto& thumbnails = snippet["thumbnails"];
    for (auto size : {"default", "medium"}) {
        if (!thumbnails.contains(size)) continue;
        auto url = field(thumbnails[size], "url");
        if (url.rfind("https://", 0) == 0) return url;
    }
    return {};
}

Json token(const GoogleDevice& g, bool renew) {
    const std::string form = renew ? "refresh_token=" + encode(g.refresh)
                                   : "device_code=" + encode(g.device);
    if (g.secret.empty()) {
        return request(std::string(origin) + (renew ? "/refresh" : "/poll"), form);
    }
    const auto grant = renew ? "refresh_token" : "urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code";
    return request(tokenUrl, "client_id=" + encode(g.id) + "&client_secret=" + encode(g.secret)
        + "&" + form + "&grant_type=" + grant);
}
}

bool GoogleDevice::configure() {
    *this = GoogleDevice{};
    auto root = read(config);
    // Never send a local client's refresh token to a release service.
    if (root.is_null() && *origin) {
        id = origin;
        secret.clear();
        return true;
    }
    const auto& obj = root.contains("installed") ? root.at("installed") : root;
    id = field(obj, "client_id");
    secret = field(obj, "client_secret");
    return !id.empty() && !secret.empty();
}

// Session changes happen on the UI thread. Workers retain their original snapshot.
struct GoogleDevice::Snapshot {
    std::mutex lock;
    std::chrono::steady_clock::time_point expires{};
    std::string nextPage;
    std::vector<StreamItem> videos;
};
std::shared_ptr<GoogleDevice::Snapshot> GoogleDevice::current = std::make_shared<Snapshot>();

namespace {
constexpr auto backup = "sdmc:/switch/switch_newpipe_google_backup.json";
constexpr auto temporary = "sdmc:/switch/switch_newpipe_google_pending.json";
size_t sessionRevision = 0;

// Clients have separate stores. Never offer a standalone token to a service client.
Json sessions() {
    auto data = read(session);
    if (data.is_null()) data = read(backup);
    if (data.is_null()) return Json::object();
    if (!data.is_object()) return nullptr;
    auto client = field(data, "client_id");
    if (!client.empty() && !field(data, "refresh_token").empty()) {
        return Json{{client, {{"active", 0}, {"accounts", Json::array({data})}}}};
    }
    if (!data.contains("clients") || !data["clients"].is_object()) return nullptr;
    return data["clients"];
}

int selectedIndex(const Json& group) {
    if (!group.contains("accounts") || !group["accounts"].is_array() ||
        !group.contains("active") || !group["active"].is_number_integer()) return -1;
    auto index = group["active"].get<int>();
    return index >= 0 && size_t(index) < group["accounts"].size() ? index : -1;
}

bool writeSessions(const Json& clients, bool changed = true) {
    std::ofstream out(temporary, std::ios::trunc);
    out << Json{{"clients", clients}};
    out.close();
    if (!out.good()) { std::remove(temporary); return false; }
    const bool existing = std::ifstream(session).good();
    if (existing) {
        std::remove(backup);
        if (std::rename(session, backup) != 0) { std::remove(temporary); return false; }
    }
    if (std::rename(temporary, session) != 0) {
        if (existing) std::rename(backup, session);
        std::remove(temporary);
        return false;
    }
    std::remove(backup);
    if (changed) ++sessionRevision;
    return true;
}
}

size_t GoogleDevice::revision() { return sessionRevision; }

bool GoogleDevice::restore() {
    snapshot = current;
    auto clients = sessions();
    if (!clients.contains(id)) return false;
    auto& group = clients[id];
    int active = selectedIndex(group);
    if (active < 0) return false;
    const auto& saved = group["accounts"][active];
    refresh = field(saved, "refresh_token");
    channelId = field(saved, "channel_id");
    displayName = field(saved, "name");
    return !refresh.empty();
}

std::vector<std::string> GoogleDevice::accounts(int& selected) const {
    auto clients = sessions();
    std::vector<std::string> names;
    selected = -1;
    if (!clients.contains(id)) return names;
    const auto& group = clients[id];
    selected = selectedIndex(group);
    if (group.contains("accounts") && group["accounts"].is_array())
        for (const auto& account : group["accounts"]) names.push_back(field(account, "name"));
    return names;
}

void GoogleDevice::rememberProfile() const {
    auto clients = sessions();
    if (!clients.contains(id) || channelId.empty() || displayName.empty()) return;
    auto& group = clients[id];
    int active = selectedIndex(group);
    if (active < 0) return;
    auto& saved = group["accounts"][active];
    if (field(saved, "refresh_token") != refresh) return;
    saved["channel_id"] = channelId;
    saved["name"] = displayName;
    writeSessions(clients, false);
}

bool GoogleDevice::save() const {
    if (id.empty() || refresh.empty()) return false;
    auto clients = sessions();
    if (!clients.is_object()) return false;
    auto& group = clients[id];
    if (group.is_null()) group = Json{{"accounts", Json::array()}};
    if (!group.contains("accounts") || !group["accounts"].is_array()) return false;
    auto& list = group["accounts"];
    size_t index = 0;
    for (; index < list.size(); ++index) {
        if ((!channelId.empty() && field(list[index], "channel_id") == channelId)
            || field(list[index], "refresh_token") == refresh) break;
    }
    list[index] = Json{{"refresh_token", refresh}, {"channel_id", channelId}, {"name", displayName}};
    group["active"] = index;
    if (!writeSessions(clients)) return false;
    current = std::make_shared<Snapshot>();
    return true;
}

bool GoogleDevice::selectAccount(int index) const {
    auto clients = sessions();
    if (!clients.contains(id)) return false;
    auto& group = clients[id];
    if (!group.contains("accounts") || !group["accounts"].is_array()
        || index < -1 || index >= int(group["accounts"].size())) return false;
    group["active"] = index;
    if (!writeSessions(clients)) return false;
    current = std::make_shared<Snapshot>();
    return true;
}

bool GoogleDevice::logout() const {
    auto clients = sessions();
    if (!clients.contains(id)) return false;
    auto& group = clients[id];
    int index = selectedIndex(group);
    if (index < 0) return false;
    group["accounts"].erase(size_t(index));
    group["active"] = -1;
    if (group["accounts"].empty()) clients.erase(id);
    if (!writeSessions(clients)) return false;
    current = std::make_shared<Snapshot>();
    return true;
}

std::string GoogleDevice::start() {
    auto obj = secret.empty() ? request(std::string(origin) + "/device", "start=1") :
        request("https://oauth2.googleapis.com/device/code",
        "client_id=" + encode(id) + "&scope=https%3A%2F%2Fwww.googleapis.com%2Fauth%2Fyoutube.readonly");
    url = field(obj, "verification_url");
    code = field(obj, "user_code");
    device = field(obj, "device_code");
    interval = seconds(obj, "interval", 5);
    lifetime = seconds(obj, "expires_in", 0);
    if (!obj.is_object() || field(obj, "error") == "unavailable") return "network";
    if (url.rfind("https://", 0) != 0 || device.empty() || code.empty() || !lifetime) return "setup";
    return {};
}

std::string GoogleDevice::poll() {
    auto obj = token(*this, false);
    if (!obj.is_object() || field(obj, "error") == "unavailable") return "network";
    auto error = field(obj, "error");
    if (error == "slow_down") interval += 5;
    if (error == "authorization_pending" || error == "slow_down") return "pending";
    if (error == "expired_token") return "expired";
    if (error == "access_denied") return "denied";
    access = field(obj, "access_token");
    refresh = field(obj, "refresh_token");
    return access.empty() || refresh.empty() ? "setup" : "";
}

std::string GoogleDevice::authorize() {
    if (access.empty()) {
        auto obj = token(*this, true);
        if (!obj.is_object() || field(obj, "error") == "unavailable") return "network";
        access = field(obj, "access_token");
        if (access.empty()) return "expired";
    }
    return {};
}

std::string GoogleDevice::fetchProfileImage(const std::string& url) {
    // A public image request must not carry the account bearer or log the profile URL.
    if (url.rfind("https://", 0) != 0) return {};
    return requestBody(url, {}, {}, nullptr, 5L);
}

std::string GoogleDevice::channelName(std::string* avatarUrl) {
    if (!authorize().empty()) return {};
    auto obj = request("https://www.googleapis.com/youtube/v3/channels?part=snippet&mine=true"
                       "&fields=items(id,snippet(title,thumbnails(default(url),medium(url))))", {}, access);
    if (!obj.contains("items") || !obj["items"].is_array() || obj["items"].empty()) return {};
    auto& item = obj["items"][0];
    if (avatarUrl && item.contains("snippet")) *avatarUrl = thumbnailUrl(item["snippet"]);
    channelId = field(item, "id");
    displayName = item.contains("snippet") ? field(item["snippet"], "title") : "";
    return displayName;
}

std::string GoogleDevice::loadPage(bool ranked) {
    auto error = authorize();
    if (!error.empty()) return error;
    std::string api = "https://www.googleapis.com/youtube/v3/subscriptions?part=snippet&mine=true";
    api += ranked ? "&maxResults=6&order=relevance" : "&maxResults=12&order=alphabetical";
    api += "&fields=nextPageToken,items(snippet(title,resourceId(channelId)";
    if (!ranked) api += ",thumbnails(default(url),medium(url))";
    api += "))";
    if (!next.empty()) api += "&pageToken=" + encode(next);
    auto obj = request(api, {}, access);
    if (!obj.is_object()) return "network";
    if (!obj.contains("items") || !obj["items"].is_array()) return "api";
    channels.clear();
    for (const auto& item : obj["items"]) {
        if (!item.contains("snippet")) continue;
        const auto& snippet = item["snippet"];
        if (!snippet.contains("resourceId")) continue;
        auto channel = field(snippet["resourceId"], "channelId");
        if (!channel.empty()) channels.push_back({channel, field(snippet, "title"), thumbnailUrl(snippet)});
    }
    next = field(obj, "nextPageToken");
    return {};
}

namespace {
std::string durationText(const std::string& iso) {
    if (iso.compare(0, 2, "PT") != 0) return {};
    int value = 0, h = 0, m = 0, s = 0;
    for (char c : iso.substr(2)) {
        if (c >= '0' && c <= '9') {
            if (value > 99999) return {};
            value = value * 10 + c - '0';
            continue;
        }
        if (c == 'H') h = value;
        if (c == 'M') m = value;
        if (c == 'S') s = value;
        value = 0;
    }
    char out[40];
    if (h) std::snprintf(out, sizeof(out), "%d:%02d:%02d", h, m, s);
    else std::snprintf(out, sizeof(out), "%d:%02d", m, s);
    return out;
}
}

std::optional<HomeFeed> GoogleDevice::feed(const std::string& category, bool advance,
                                          bool hideShorts, std::weak_ptr<int> pending) {
    using Clock = std::chrono::steady_clock;
    if (!snapshot) return {};
    std::lock_guard<std::mutex> guard(snapshot->lock);
    if (pending.expired()) return {};
    if (advance || Clock::now() >= snapshot->expires) {
        if (advance) next = snapshot->nextPage;
        auto error = loadPage(true);
        if (!error.empty()) {
            logf("google: ranked subscriptions failed %s", error.c_str());
            return {};
        }
        // Reuse a single verified Google API connection throughout this batch.
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> connection(curl_easy_init(), curl_easy_cleanup);
        if (!connection) return {};
        auto get = [this, &connection](const std::string& path) -> Json {
            auto obj = request("https://www.googleapis.com/youtube/v3/" + path, {}, access, connection.get());
            if (obj.contains("items") && obj["items"].is_array()) return std::move(obj["items"]);
            logf("google: feed request failed endpoint=%s", path.substr(0, path.find('?')).c_str());
            return nullptr;
        };
        std::string ids;
        for (const auto& channel : channels) {
            if (!ids.empty()) ids += ",";
            ids += encode(channel.id);
        }
        std::vector<StreamItem> videos;
        if (!ids.empty()) {
            auto lists = get("channels?part=contentDetails&fields=items(id,contentDetails(relatedPlaylists(uploads)))&id=" + ids);
            if (lists.empty()) return {};
            std::vector<std::string> ordered;
            size_t loaded = 0;
            for (const auto& channel : channels) {
                if (pending.expired()) return {};
                std::string uploads;
                for (auto& list : lists) {
                    if (field(list, "id") == channel.id && list.contains("contentDetails")
                        && list["contentDetails"].contains("relatedPlaylists"))
                        uploads = field(list["contentDetails"]["relatedPlaylists"], "uploads");
                }
                if (uploads.empty()) continue;
                auto items = get("playlistItems?part=contentDetails&maxResults=6&fields=items(contentDetails(videoId))&playlistId=" + encode(uploads));
                if (items.is_null()) continue;
                ++loaded;
                for (const auto& item : items) {
                    if (!item.contains("contentDetails")) continue;
                    auto video = field(item["contentDetails"], "videoId");
                    if (!video.empty()) ordered.push_back(video);
                }
            }
            if (!loaded || pending.expired()) return {};
            ids.clear();
            for (const auto& video : ordered) {
                if (!ids.empty()) ids += ",";
                ids += encode(video);
            }
            if (!ids.empty()) {
                auto data = get("videos?part=snippet,contentDetails&fields=items(id,snippet(title,channelId,channelTitle,publishedAt,liveBroadcastContent),contentDetails(duration))&id=" + ids);
                if (data.is_null()) return {};
                for (const auto& video : ordered) {
                    for (const auto& entry : data) {
                        if (field(entry,"id") != video || !entry.contains("snippet")) continue;
                        const auto& info = entry["snippet"];
                        auto state = field(info,"liveBroadcastContent");
                        if (state == "upcoming") continue;
                        StreamItem item;
                        item.id = video;
                        item.url = "https://www.youtube.com/watch?v=" + video;
                        item.thumbnail_url = "https://i.ytimg.com/vi/" + video + "/mqdefault.jpg";
                        item.channel_id = field(info,"channelId");
                        item.channel_url = "https://www.youtube.com/channel/" + item.channel_id;
                        item.channel_name = field(info,"channelTitle");
                        item.title = field(info,"title");
                        item.published_text = field(info,"publishedAt");
                        item.is_live = state == "live";
                        if (entry.contains("contentDetails"))
                            item.duration_text = durationText(field(entry["contentDetails"],"duration"));
                        videos.push_back(std::move(item));
                        break;
                    }
                }
            }
        }
        logf("google: ranked channels=%zu videos=%zu more=%d", channels.size(), videos.size(), int(!next.empty()));
        snapshot->videos = std::move(videos);
        snapshot->expires = Clock::now() + std::chrono::minutes(2);
        snapshot->nextPage = next;
    }

    HomeFeed result{{"account_" + category, {}}, {}};
    for (const auto& video : snapshot->videos) {
        if (category == "live" && !video.is_live) continue;
        if (!video.is_live && hideShorts && video.duration_text != "0:00"
            && (video.duration_text.rfind("0:", 0) == 0 || video.duration_text.rfind("1:", 0) == 0)
            && std::count(video.duration_text.begin(), video.duration_text.end(), ':') == 1) continue;
        result.items.push_back(video);
    }
    if (category == "picks") {
        std::stable_sort(result.items.begin(), result.items.end(), [](const auto& a, const auto& b) {
            return a.published_text > b.published_text;
        });
    } else if (category == "recommended") {
        // Interleave uploads without losing YouTube's channel relevance order.
        std::vector<StreamItem> mixed;
        for (int round = 0; round < 3; ++round) {
            std::vector<std::string> seen;
            for (auto it = result.items.begin(); it != result.items.end();) {
                if (std::find(seen.begin(), seen.end(), it->channel_id) != seen.end()) { ++it; continue; }
                seen.push_back(it->channel_id);
                mixed.push_back(std::move(*it));
                it = result.items.erase(it);
            }
        }
        result.items = std::move(mixed);
    }
    if (result.items.size() > 18) result.items.resize(18);
    for (auto& item : result.items) item.published_text = item.published_text.substr(0, 10);
    return result;
}
}
