#include "newpipe/image_loader.hpp"

#include <chrono>

#ifdef __SWITCH__
#include <curl/curl.h>
#include <memory>
#else
#include "newpipe/http_client.hpp"
#endif
#include "newpipe/log.hpp"

namespace newpipe {

namespace {

constexpr size_t maxImageBytes = 2 * 1024 * 1024;
constexpr size_t maxCacheBytes = 8 * 1024 * 1024;

#ifdef __SWITCH__
size_t appendImage(char* bytes, size_t size, size_t count, void* context) {
    auto& body = *static_cast<std::string*>(context);
    if (size && count > (maxImageBytes - body.size()) / size) return 0;
    body.append(bytes, size * count);
    return size * count;
}

int cancelOnStop(void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    return static_cast<std::atomic<bool>*>(context)->load() ? 0 : 1;
}

// Owned by the image worker only. Reuse HTTPS connections between cards,
// without sharing handles or authentication with the catalog or the player.
class ImageClient {
public:
    explicit ImageClient(std::atomic<bool>& running) {
        auto* curl = handle_.get();
        if (!curl) return;
#if LIBCURL_VERSION_NUM >= 0x075500
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
#else
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
#endif
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
        curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "Mozilla/5.0 (Nintendo Switch; Switch-NewPipe)");
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, appendImage);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, cancelOnStop);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &running);
    }

    std::string get(const std::string& url) {
        auto* curl = handle_.get();
        if (!curl) return {};
        std::string data;
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &data);
        const auto result = curl_easy_perform(curl);
        long status = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        if (result != CURLE_OK || status != 200) {
            if (result != CURLE_ABORTED_BY_CALLBACK)
                logf("image: fetch failed curl=%d status=%ld", int(result), status);
            return {};
        }
        return data;
    }

private:
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle_{curl_easy_init(), curl_easy_cleanup};
};
#endif

// nanovg/stb_image can't decode WebP, so YouTube's vi_webp/*.webp thumbnails come
// back as a 0 texture. Rewrite to the equivalent JPG that stb_image can decode.
std::string rewrite_unsupported_image_url(const std::string& url) {
    std::string rewritten = url;
    const std::string webp_path = "/vi_webp/";
    const std::string jpg_path = "/vi/";
    auto pos = rewritten.find(webp_path);
    if (pos != std::string::npos) {
        rewritten.replace(pos, webp_path.size(), jpg_path);
    }
    const std::string webp_ext = ".webp";
    if (rewritten.size() >= webp_ext.size()) {
        const auto ext_pos = rewritten.rfind(webp_ext);
        if (ext_pos != std::string::npos) {
            const auto query_pos = rewritten.find('?', ext_pos);
            if (query_pos == std::string::npos
                && ext_pos + webp_ext.size() == rewritten.size()) {
                rewritten.replace(ext_pos, webp_ext.size(), ".jpg");
            }
        }
    }
    return rewritten;
}

}  // namespace

ImageLoader& ImageLoader::instance() {
    static ImageLoader loader;
    return loader;
}

ImageLoader::~ImageLoader() {
    stop();
}

void ImageLoader::start() {
    if (running_) {
        return;
    }

    running_ = true;
    log_line("image: start worker");
    thread_ = std::thread([this]() { worker(); });
}

void ImageLoader::stop() {
    std::queue<AsyncRequest> canceled;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        running_ = false;
        canceled.swap(queue_);
    }
    ready_.notify_one();
    if (thread_.joinable()) {
        thread_.join();
    }
    // Release Borealis' async image references without fetching old rows
    // when the UI restarts after playback.
    while (!canceled.empty()) {
        canceled.front().callback("", 0);
        canceled.pop();
    }
    log_line("image: stop worker");
}

void ImageLoader::load(const std::string& url, brls::Image* target) {
    if (!target || url.empty()) {
        return;
    }

    const std::string fetch_url = rewrite_unsupported_image_url(url);
    target->setImageAsync([fetch_url, this](std::function<void(const std::string&, size_t)> cb) {
        std::string cached;
        if (tryGetCached(fetch_url, &cached)) {
            cb(cached, cached.size());
            return;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (running_) {
                queue_.push({fetch_url, std::move(cb)});
                ready_.notify_one();
                return;
            }
        }
        cb("", 0);
    });
}

bool ImageLoader::tryGetCached(const std::string& url, std::string* out) {
    std::lock_guard<std::mutex> lock(cache_mutex_);
    auto it = cache_.find(url);
    if (it == cache_.end()) {
        return false;
    }
    *out = it->second;
    return true;
}

void ImageLoader::putCache(const std::string& url, const std::string& data) {
    if (data.empty() || data.size() > maxImageBytes) return;
    std::lock_guard<std::mutex> lock(cache_mutex_);
    if (cache_.count(url)) return;
    while (cacheBytes_ + data.size() > maxCacheBytes || cache_.size() >= 256) {
        auto oldest = cache_.find(cacheOrder_.front());
        cacheBytes_ -= oldest->second.size();
        cache_.erase(oldest);
        cacheOrder_.pop();
    }
    cacheBytes_ += data.size();
    cacheOrder_.push(url);
    cache_.emplace(url, data);
}

void ImageLoader::worker() {
#ifdef __SWITCH__
    ImageClient client(running_);
#else
    HttpsHttpClient client;
#endif
    log_line("image: worker entered");

    using Clock = std::chrono::steady_clock;
    Clock::time_point start;
    size_t total = 0, loaded = 0;
    while (running_) {
        AsyncRequest request;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            ready_.wait(lock, [this] { return !running_ || !queue_.empty(); });
            if (!running_) break;
            request = std::move(queue_.front());
            queue_.pop();
        }

        if (total++ == 0) start = Clock::now();
        std::string data;
        if (!tryGetCached(request.url, &data)) {
#ifdef __SWITCH__
            data = client.get(request.url);
#else
            data = client.get(request.url).value_or("");
#endif
            putCache(request.url, data);
        }
        request.callback(data, data.size());
        if (!data.empty()) ++loaded;
        bool idle;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            idle = queue_.empty();
        }
        if (idle) {
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
            logf("image: loaded=%zu/%zu ms=%lld", loaded, total, static_cast<long long>(ms.count()));
            loaded = total = 0;
        }
    }

    log_line("image: worker exit");
}

}  // namespace newpipe
