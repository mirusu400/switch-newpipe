#include "newpipe/seek_preview.hpp"

#include "newpipe/storyboard.hpp"

#include "newpipe/player_asset.hpp"
#include <nanovg.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace newpipe {
namespace {

struct Page {
    int index = -1;
    int width = 0, height = 0;
    std::vector<uint8_t> pixels;
};

// Even .jpg storyboard URLs can return WebP. Reuse mpv's linked FFmpeg
// decoders so both formats work without a second image library.
Page decode(std::vector<uint8_t>& bytes) {
    if (bytes.size() < 12) return {};
    AVCodecID codec;
    if (bytes[0] == 0xff && bytes[1] == 0xd8) codec = AV_CODEC_ID_MJPEG;
    else if (!std::memcmp(bytes.data(), "RIFF", 4) && !std::memcmp(bytes.data() + 8, "WEBP", 4))
        codec = AV_CODEC_ID_WEBP;
    else return {};
    const auto* decoder = avcodec_find_decoder(codec);
    if (!decoder) return {};
    auto free_decoder = [](AVCodecContext* p) { avcodec_free_context(&p); };
    auto free_frame = [](AVFrame* p) { av_frame_free(&p); };
    std::unique_ptr<AVCodecContext, decltype(free_decoder)> ctx(avcodec_alloc_context3(decoder), free_decoder);
    std::unique_ptr<AVFrame, decltype(free_frame)> frame(av_frame_alloc(), free_frame);
    if (!ctx || !frame) return {};
    ctx->max_pixels = 1024 * 1024;
    ctx->thread_count = 1;
    if (avcodec_open2(ctx.get(), decoder, nullptr) < 0) return {};
    AVPacket packet{};
    packet.size = static_cast<int>(bytes.size());
    bytes.resize(bytes.size() + AV_INPUT_BUFFER_PADDING_SIZE, 0);
    packet.data = bytes.data();
    if (avcodec_send_packet(ctx.get(), &packet) < 0 || avcodec_receive_frame(ctx.get(), frame.get()) < 0)
        return {};
    const int w = frame->width, h = frame->height;
    if (w <= 0 || h <= 0 || w > 2048 || h > 2048 || w * h > ctx->max_pixels) return {};
    std::unique_ptr<SwsContext, decltype(&sws_freeContext)> converter(
        sws_getContext(w, h, static_cast<AVPixelFormat>(frame->format), w, h, AV_PIX_FMT_RGBA,
                       SWS_BILINEAR, nullptr, nullptr, nullptr), sws_freeContext);
    if (!converter) return {};
    Page page;
    page.width = w;
    page.height = h;
    page.pixels.resize(w * h * 4 + AV_INPUT_BUFFER_PADDING_SIZE);
    uint8_t* output[] = {page.pixels.data(), nullptr, nullptr, nullptr};
    int stride[] = {w * 4, 0, 0, 0};
    if (sws_scale(converter.get(), frame->data, frame->linesize, 0, h, output, stride) != h) return {};
    return page;
}

Page download(CURL* curl, const std::string& url, std::atomic<bool>& stopping) {
    PlayerAsset sheet{1024 * 1024, {}};
    return sheet.fetch(curl, url, stopping) ? decode(sheet.bytes) : Page{};
}

}  // namespace

struct SeekPreview::State {
    explicit State(Storyboard spec) : board(std::move(spec)) {}
    ~State() {
        {
            std::lock_guard<std::mutex> guard(mutex);
            stopping = true;
        }
        changed.notify_one();
        if (worker.joinable()) worker.join();
    }

    void run() {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        std::unique_lock<std::mutex> lock(mutex);
        while (true) {
            changed.wait(lock, [&] { return stopping || wanted >= 0; });
            if (stopping) return;
            const int index = std::exchange(wanted, -1);
            lock.unlock();
            auto page = download(curl.get(), board.page_url(index), stopping);
            lock.lock();
            page.index = index;
            ready = std::move(page);
        }
    }

    // Single-slot queue. While scrubbing quickly only the latest page matters.
    bool load(NVGcontext* vg, int index, int& image) {
        if (index == displayed && image) return true;
        if (!worker.joinable()) worker = std::thread(&State::run, this);
        Page page;
        {
            std::lock_guard<std::mutex> guard(mutex);
            if (ready.index == index) {
                page = std::exchange(ready, Page{});
            } else {
                const auto now = std::chrono::steady_clock::now();
                if (index != requested || now >= retry_at) {
                    requested = wanted = index;
                    retry_at = now + std::chrono::seconds(10);
                    changed.notify_one();
                }
                return false;
            }
        }
        if (page.pixels.empty()) return false;
        if (image) nvgDeleteImage(vg, image);
        image = nvgCreateImageRGBA(vg, page.width, page.height, 0, page.pixels.data());
        if (!image) return false;
        displayed = index;
        width = page.width;
        height = page.height;
        return true;
    }

    const Storyboard board;
    std::thread worker;
    std::atomic<bool> stopping{false};
    std::mutex mutex;
    std::condition_variable changed;
    int wanted = -1;
    Page ready;
    // Render-thread only.
    int requested = -1, displayed = -1;
    int width = 0, height = 0;
    std::chrono::steady_clock::time_point retry_at{};
};

SeekPreview::SeekPreview() = default;
SeekPreview::~SeekPreview() = default;

void SeekPreview::set_spec(const std::string& spec) {
    auto board = Storyboard::parse(spec);
    state_ = board ? std::make_unique<State>(std::move(*board)) : nullptr;
}

void SeekPreview::shutdown(NVGcontext* vg) {
    state_.reset();
    if (vg && image_) nvgDeleteImage(vg, image_);
    image_ = 0;
}

bool SeekPreview::draw(NVGcontext* vg, double seconds, double duration,
                       float x, float y, float w, float h) {
    if (!state_ || !vg || w <= 0 || h <= 0) return false;
    const auto& board = state_->board;
    const int frame = board.frame_at(seconds, duration);
    const int index = frame / board.page_size();
    if (!state_->load(vg, index, image_)) return false;

    // Final pages may have fewer rows. Use actual sheet dimensions for
    // rounding differences between metadata and the encoded JPEG.
    const int remaining = board.count - index * board.page_size();
    const int columns = std::min(board.columns, remaining);
    const int rows = std::min(board.rows, (remaining + board.columns - 1) / board.columns);
    const int col = frame % board.columns;
    const int row = (frame % board.page_size()) / board.columns;
    const float tw = state_->width / float(state_->width >= board.width * board.columns ? board.columns : columns);
    const float th = state_->height / float(state_->height >= board.height * board.rows ? board.rows : rows);
    if (tw <= 1 || th <= 1) return false;
    const float sx = w / (tw - 1), sy = h / (th - 1);
    const auto paint = nvgImagePattern(vg, x - (col * tw + 0.5f) * sx, y - (row * th + 0.5f) * sy,
                                       state_->width * sx, state_->height * sy, 0, image_, 1);
    nvgSave(vg);
    nvgBeginPath(vg);
    nvgRect(vg, x, y, w, h);
    nvgFillPaint(vg, paint);
    nvgFill(vg);
    nvgRestore(vg);
    return true;
}

}  // namespace newpipe
