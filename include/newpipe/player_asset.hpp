#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>
#include <curl/curl.h>

namespace newpipe {

// For player metadata and assets on known HTTPS endpoints.
// Keep URLs out of logs, bound memory, and let player teardown cancel the request.
struct PlayerAsset {
    const size_t limit;
    std::vector<uint8_t> bytes;

    static size_t append(char* data, size_t unit, size_t count, void* opaque) {
        auto& asset = *static_cast<PlayerAsset*>(opaque);
        if (!unit || count > (asset.limit - asset.bytes.size()) / unit) return 0;
        asset.bytes.insert(asset.bytes.end(), data, data + unit * count);
        return unit * count;
    }

    static int cancel(void* opaque, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
        return static_cast<std::atomic<bool>*>(opaque)->load() ? 1 : 0;
    }

    bool fetch(CURL* curl, const std::string& url, std::atomic<bool>& stopping,
               const std::string& body = {}) {
        if (!curl || stopping || url.rfind("https://", 0) != 0) return false;
        curl_easy_reset(curl);
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
#ifdef __SWITCH__
        curl_easy_setopt(curl, CURLOPT_CAINFO, "romfs:/updater-ca.crt");
#endif
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "Mozilla/5.0 (Nintendo Switch; Switch-NewPipe)");
        curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 2500L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 5000L);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, append);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, this);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, cancel);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &stopping);
        char content_type[] = "Content-Type: application/json";
        curl_slist header{content_type, nullptr};
        if (!body.empty()) {
            curl_easy_setopt(curl, CURLOPT_HTTPHEADER, &header);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
        }
        for (int attempt = 0; attempt < 2 && !stopping; ++attempt) {
            bytes.clear();
            const auto rc = curl_easy_perform(curl);
            long status = 0;
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
            if (rc == CURLE_OK) return status == 200 && !bytes.empty() && !stopping;
            if (rc != CURLE_OPERATION_TIMEDOUT && rc != CURLE_PARTIAL_FILE && rc != CURLE_RECV_ERROR)
                break;
        }
        return false;
    }
};

}  // namespace newpipe
