#include "newpipe/switch_player.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <condition_variable>
#include <fcntl.h>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

#include <switch.h>

#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>
#include <SDL2/SDL_opengles2.h>
#include <curl/curl.h>
#include <mpv/client.h>
#include <mpv/render.h>
#include <mpv/render_gl.h>
#include <mpv/stream_cb.h>

// The player owns a GLES2 context independent of the Borealis GL3 window.
#include <nanovg.h>
#define NANOVG_GLES2_IMPLEMENTATION
#include <nanovg_gl.h>

#include "newpipe/i18n.hpp"
#include "newpipe/player_overlay.hpp"
#include "newpipe/player_asset.hpp"
#include "newpipe/playback_controls.hpp"
#include "newpipe/segments.hpp"
#include "newpipe/player_options.hpp"
#include "newpipe/settings_store.hpp"
#include "newpipe/seek_preview.hpp"
#include "newpipe/webvtt.hpp"
#include "newpipe/log.hpp"
#include "newpipe/ump.hpp"
#include "newpipe/youtube_resolver.hpp"

namespace newpipe {
namespace {

constexpr const char* kUserAgent =
    "Mozilla/5.0 (Nintendo Switch; Switch-NewPipe)";
constexpr const char* kDownloadUserAgent =
    "com.google.android.youtube/20.10.38 (Linux; U; Android 11) gzip";
constexpr const char* kUmpDownloadUserAgent =
    "com.google.android.apps.youtube.vr.oculus/1.65.10 "
    "(Linux; U; Android 12L; eureka-user Build/SQ3A.220605.009.A1) gzip";
constexpr const char* kProtocolPrefix = "switchcache://";
constexpr float kPi = 3.14159265f;
constexpr size_t kInitialStreamBufferBytes = 512 * 1024;
constexpr std::array<double, 7> kSpeeds{0.5, 0.75, 1, 1.25, 1.5, 1.75, 2};
constexpr std::array<const char*, 7> kSpeedNames{"0.5x", "0.75x", "1x", "1.25x", "1.5x", "1.75x", "2x"};

constexpr double kLongSeekSeconds = 60.0;

std::string translate_loading_text(const std::string& value) {
    if (value == "RESOLVING YOUTUBE STREAM") {
        return newpipe::tr("player/loading/resolving_youtube_stream");
    }
    if (value == "CONTACTING PLAYER API") {
        return newpipe::tr("player/loading/contacting_player_api");
    }
    if (value == "SELECTING PLAYABLE FORMAT") {
        return newpipe::tr("player/loading/selecting_playable_format");
    }
    if (value == "REQUESTING HLS STREAM") {
        return newpipe::tr("player/loading/requesting_hls_stream");
    }
    if (value == "REQUESTING AVC STREAM") {
        return newpipe::tr("player/loading/requesting_avc_stream");
    }
    if (value == "REQUESTING PROGRESSIVE STREAM") {
        return newpipe::tr("player/loading/requesting_progressive_stream");
    }
    if (value == "REQUESTING UMP STREAM") {
        return newpipe::tr("player/loading/requesting_ump_stream");
    }
    return value;
}

struct StreamSession {
    class SwitchPlayer* player = nullptr;
    size_t position = 0;
    bool is_audio = false;
};

struct FileDownloadContext {
    int fd = -1;
    size_t offset = 0;
    std::atomic<size_t>* progress = nullptr;
};

struct CurlByteBuffer {
    std::vector<uint8_t> bytes;
};

struct Glyph {
    char ch;
    std::array<const char*, 7> rows;
};

constexpr std::array<const char*, 7> kBlankRows = {
    "00000",
    "00000",
    "00000",
    "00000",
    "00000",
    "00000",
    "00000",
};

constexpr Glyph kGlyphs[] = {
    {'A', {"01110", "10001", "10001", "11111", "10001", "10001", "10001"}},
    {'B', {"11110", "10001", "10001", "11110", "10001", "10001", "11110"}},
    {'C', {"01110", "10001", "10000", "10000", "10000", "10001", "01110"}},
    {'D', {"11100", "10010", "10001", "10001", "10001", "10010", "11100"}},
    {'E', {"11111", "10000", "10000", "11110", "10000", "10000", "11111"}},
    {'F', {"11111", "10000", "10000", "11110", "10000", "10000", "10000"}},
    {'G', {"01110", "10001", "10000", "10111", "10001", "10001", "01110"}},
    {'H', {"10001", "10001", "10001", "11111", "10001", "10001", "10001"}},
    {'I', {"11111", "00100", "00100", "00100", "00100", "00100", "11111"}},
    {'J', {"00111", "00010", "00010", "00010", "00010", "10010", "01100"}},
    {'K', {"10001", "10010", "10100", "11000", "10100", "10010", "10001"}},
    {'L', {"10000", "10000", "10000", "10000", "10000", "10000", "11111"}},
    {'M', {"10001", "11011", "10101", "10101", "10001", "10001", "10001"}},
    {'N', {"10001", "11001", "10101", "10011", "10001", "10001", "10001"}},
    {'O', {"01110", "10001", "10001", "10001", "10001", "10001", "01110"}},
    {'P', {"11110", "10001", "10001", "11110", "10000", "10000", "10000"}},
    {'Q', {"01110", "10001", "10001", "10001", "10101", "10010", "01101"}},
    {'R', {"11110", "10001", "10001", "11110", "10100", "10010", "10001"}},
    {'S', {"01111", "10000", "10000", "01110", "00001", "00001", "11110"}},
    {'T', {"11111", "00100", "00100", "00100", "00100", "00100", "00100"}},
    {'U', {"10001", "10001", "10001", "10001", "10001", "10001", "01110"}},
    {'V', {"10001", "10001", "10001", "10001", "10001", "01010", "00100"}},
    {'W', {"10001", "10001", "10001", "10101", "10101", "10101", "01010"}},
    {'X', {"10001", "10001", "01010", "00100", "01010", "10001", "10001"}},
    {'Y', {"10001", "10001", "01010", "00100", "00100", "00100", "00100"}},
    {'Z', {"11111", "00001", "00010", "00100", "01000", "10000", "11111"}},
    {'0', {"01110", "10001", "10011", "10101", "11001", "10001", "01110"}},
    {'1', {"00100", "01100", "00100", "00100", "00100", "00100", "01110"}},
    {'2', {"01110", "10001", "00001", "00010", "00100", "01000", "11111"}},
    {'3', {"11110", "00001", "00001", "01110", "00001", "00001", "11110"}},
    {'4', {"00010", "00110", "01010", "10010", "11111", "00010", "00010"}},
    {'5', {"11111", "10000", "10000", "11110", "00001", "00001", "11110"}},
    {'6', {"01110", "10000", "10000", "11110", "10001", "10001", "01110"}},
    {'7', {"11111", "00001", "00010", "00100", "01000", "01000", "01000"}},
    {'8', {"01110", "10001", "10001", "01110", "10001", "10001", "01110"}},
    {'9', {"01110", "10001", "10001", "01111", "00001", "00001", "01110"}},
    {'-', {"00000", "00000", "00000", "11111", "00000", "00000", "00000"}},
    {'.', {"00000", "00000", "00000", "00000", "00000", "01100", "01100"}},
    {':', {"00000", "01100", "01100", "00000", "01100", "01100", "00000"}},
    {'/', {"00001", "00010", "00100", "01000", "10000", "00000", "00000"}},
    {'?', {"01110", "10001", "00001", "00010", "00100", "00000", "00100"}},
    {'(', {"00010", "00100", "01000", "01000", "01000", "00100", "00010"}},
    {')', {"01000", "00100", "00010", "00010", "00010", "00100", "01000"}},
    {' ', {"00000", "00000", "00000", "00000", "00000", "00000", "00000"}},
};

const Glyph& glyph_for_char(char ch) {
    const char upper = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    for (const auto& glyph : kGlyphs) {
        if (glyph.ch == upper) {
            return glyph;
        }
    }

    static constexpr Glyph kBlank = {' ', kBlankRows};
    return kBlank;
}

std::string trim_text(std::string value) {
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front()))) {
        value.erase(value.begin());
    }
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) {
        value.pop_back();
    }
    return value;
}

std::string uppercase_ascii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        if (ch >= 32 && ch <= 126) {
            return static_cast<char>(std::toupper(ch));
        }
        return static_cast<char>(' ');
    });
    return trim_text(value);
}

std::string clamp_text(const std::string& text, size_t max_length) {
    if (text.size() <= max_length) {
        return text;
    }

    if (max_length <= 3) {
        return text.substr(0, max_length);
    }

    return text.substr(0, max_length - 3) + "...";
}

std::string trim(std::string value) {
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), [](unsigned char ch) {
        return !std::isspace(ch);
    }));
    value.erase(std::find_if(value.rbegin(), value.rend(), [](unsigned char ch) {
        return !std::isspace(ch);
    }).base(), value.end());
    return value;
}

std::vector<std::string> split_header_fields(const std::string& header_fields) {
    std::vector<std::string> fields;
    size_t start = 0;
    while (start < header_fields.size()) {
        size_t end = header_fields.find(',', start);
        if (end == std::string::npos) {
            end = header_fields.size();
        }

        std::string field = trim(header_fields.substr(start, end - start));
        if (!field.empty()) {
            fields.push_back(std::move(field));
        }

        start = end + 1;
    }

    return fields;
}

std::string format_megabytes(double bytes) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.1f MB", bytes / (1024.0 * 1024.0));
    return buffer;
}

double clamp_double(double value, double min_value, double max_value) {
    return std::max(min_value, std::min(max_value, value));
}

std::string format_playback_time(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0) {
        return "--:--";
    }

    const int total_seconds = static_cast<int>(seconds);
    const int hours = total_seconds / 3600;
    const int minutes = (total_seconds % 3600) / 60;
    const int secs = total_seconds % 60;

    char buffer[32];
    if (hours > 0) {
        std::snprintf(buffer, sizeof(buffer), "%d:%02d:%02d", hours, minutes, secs);
    } else {
        std::snprintf(buffer, sizeof(buffer), "%02d:%02d", minutes, secs);
    }
    return buffer;
}

bool contains_case_insensitive(std::string haystack, std::string needle) {
    std::transform(haystack.begin(), haystack.end(), haystack.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    std::transform(needle.begin(), needle.end(), needle.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return haystack.find(needle) != std::string::npos;
}

bool is_manifest_url(const std::string& url) {
    return contains_case_insensitive(url, ".m3u8")
        || contains_case_insensitive(url, ".mpd")
        || contains_case_insensitive(url, "/manifest/")
        || contains_case_insensitive(url, "manifest.googlevideo.com");
}

std::optional<uint64_t> find_query_u64(const std::string& url, const std::string& key) {
    const std::string pattern = key + "=";
    size_t search_from = 0;
    while (true) {
        const size_t pos = url.find(pattern, search_from);
        if (pos == std::string::npos) {
            return std::nullopt;
        }

        if (pos == 0 || url[pos - 1] == '?' || url[pos - 1] == '&') {
            const size_t value_start = pos + pattern.size();
            const size_t value_end = url.find_first_of("&#", value_start);
            const std::string value = url.substr(
                value_start,
                value_end == std::string::npos ? std::string::npos : value_end - value_start);
            try {
                return static_cast<uint64_t>(std::stoull(value));
            } catch (...) {
                return std::nullopt;
            }
        }

        search_from = pos + 1;
    }
}

size_t write_at_fd(int fd, const char* data, size_t total_size, size_t offset) {
    if (::lseek(fd, static_cast<off_t>(offset), SEEK_SET) < 0) {
        return 0;
    }

    size_t written_total = 0;
    while (written_total < total_size) {
        const ssize_t written =
            ::write(fd, data + written_total, total_size - written_total);
        if (written <= 0) {
            break;
        }
        written_total += static_cast<size_t>(written);
    }
    return written_total;
}

size_t read_at_fd(int fd, char* data, size_t total_size, size_t offset) {
    if (::lseek(fd, static_cast<off_t>(offset), SEEK_SET) < 0) {
        return 0;
    }

    size_t read_total = 0;
    while (read_total < total_size) {
        const ssize_t read = ::read(fd, data + read_total, total_size - read_total);
        if (read <= 0) {
            break;
        }
        read_total += static_cast<size_t>(read);
    }
    return read_total;
}

size_t write_download_chunk(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* context = static_cast<FileDownloadContext*>(userdata);
    if (!context || context->fd < 0) {
        return 0;
    }

    const size_t total_size = size * nmemb;
    const size_t written = write_at_fd(
        context->fd, static_cast<const char*>(ptr), total_size, context->offset);
    context->offset += written;
    if (context->progress) {
        context->progress->store(context->offset);
    }
    return written;
}

size_t append_curl_bytes(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* buffer = static_cast<CurlByteBuffer*>(userdata);
    if (!buffer) {
        return 0;
    }
    const size_t total_size = size * nmemb;
    const auto* first = static_cast<const uint8_t*>(ptr);
    buffer->bytes.insert(buffer->bytes.end(), first, first + total_size);
    return total_size;
}

bool write_text_file(const std::string& path, const std::string& body) {
    FILE* file = std::fopen(path.c_str(), "wb");
    if (!file) {
        return false;
    }

    const size_t written = std::fwrite(body.data(), 1, body.size(), file);
    std::fclose(file);
    return written == body.size();
}

int measure_text_width(const std::string& text, int scale) {
    if (text.empty()) {
        return 0;
    }

    return static_cast<int>(text.size()) * scale * 6 - scale;
}

void fill_rect(int x, int y, int width, int height, int screen_height, float r, float g, float b) {
    if (width <= 0 || height <= 0) {
        return;
    }

    glEnable(GL_SCISSOR_TEST);
    glScissor(x, screen_height - y - height, width, height);
    glClearColor(r, g, b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
}

void draw_text_line(
    int x,
    int y,
    int scale,
    int screen_height,
    const std::string& text,
    float r,
    float g,
    float b) {
    int cursor_x = x;
    for (char ch : text) {
        const Glyph& glyph = glyph_for_char(ch);
        for (size_t row = 0; row < glyph.rows.size(); row++) {
            for (int col = 0; col < 5; col++) {
                if (glyph.rows[row][col] == '1') {
                    fill_rect(
                        cursor_x + col * scale,
                        y + static_cast<int>(row) * scale,
                        scale,
                        scale,
                        screen_height,
                        r,
                        g,
                        b);
                }
            }
        }
        cursor_x += scale * 6;
    }
}

const char* end_reason_to_string(mpv_end_file_reason reason) {
    switch (reason) {
        case MPV_END_FILE_REASON_EOF:
            return "eof";
        case MPV_END_FILE_REASON_STOP:
            return "stop";
        case MPV_END_FILE_REASON_QUIT:
            return "quit";
        case MPV_END_FILE_REASON_ERROR:
            return "error";
        case MPV_END_FILE_REASON_REDIRECT:
            return "redirect";
        default:
            return "unknown";
    }
}

class SwitchPlayer {
public:
    SwitchPlayer(const PlaybackRequest& request, QualitySwitch& session)
        : request_(request), session_(session), options_(session.options) {
        next_.cancelled = session.next_cancelled;
    }

    ~SwitchPlayer() {
        cleanup();
    }

    bool run(std::string& error) {
        log_line("player: run begin");
        appletSetMediaPlaybackState(true);
        set_loading_status(
            newpipe::tr("player/loading/preparing_playback"),
            request_.title);

        if (!init_sdl(error)) {
            logf("player: init_sdl failed error=%s", error.c_str());
            return false;
        }

        log_startup("sdl-ready");
        start_prepare();
        if (!wait_for_prepare(error)) {
            logf("player: prepare failed error=%s", error.c_str());
            return false;
        }

        log_startup("stream-ready");
        if (!init_mpv(error)) {
            logf("player: init_mpv failed error=%s", error.c_str());
            return false;
        }

        set_loading_status(
            newpipe::tr("player/loading/opening_media_stream"),
            active_quality_label_.empty() ? newpipe::tr("player/loading/waiting_for_mpv_load")
                                          : clamp_text(uppercase_ascii(active_quality_label_), 40));
        if (!load_file(error)) {
            logf("player: load_file failed error=%s", error.c_str());
            return false;
        }

        player_input_ready_at_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
        mpv_events_pending_.store(true);
        loop();
        save_position();
        if (seek_errors_ || log_overflows_)
            logf("player: cache seek failures=%zu mpv log overflows=%zu", seek_errors_, log_overflows_);
        error = terminal_error_;
        logf("player: run end ok=%d", terminal_error_.empty() ? 1 : 0);
        return terminal_error_.empty();
    }

private:
    void log_startup(const char* phase) const {
        auto elapsed = std::chrono::steady_clock::now() - startup_begin_;
        logf("player: startup phase=%s ms=%lld", phase,
             static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()));
    }

    static void* get_proc_address(void*, const char* name) {
        return SDL_GL_GetProcAddress(name);
    }

    static void on_mpv_wakeup(void* context) {
        static_cast<SwitchPlayer*>(context)->mpv_events_pending_.store(true);
    }

    static void on_render_update(void* context) {
        static_cast<SwitchPlayer*>(context)->render_update_pending_.store(true);
    }

    static int stream_open(void* context, char* uri, mpv_stream_cb_info* info) {
        auto* player = static_cast<SwitchPlayer*>(context);
        std::string requested_uri = uri ? uri : "";
        if (requested_uri.rfind(kProtocolPrefix, 0) != 0) {
            logf("player: unsupported stream uri=%s", requested_uri.c_str());
            return MPV_ERROR_LOADING_FAILED;
        }

        auto* stream = new StreamSession();
        stream->player = player;
        stream->is_audio = requested_uri == std::string(kProtocolPrefix) + "audio";
        if (stream->is_audio) {
            std::lock_guard<std::mutex> lock(player->audio_mutex_);
            if (player->audio_cache_fd_ < 0) {
                log_line("player: audio cache handle missing");
                delete stream;
                return MPV_ERROR_LOADING_FAILED;
            }
            logf("player: stream opened cached path=%s kind=audio", player->audio_cache_path_.c_str());
        } else {
            std::lock_guard<std::mutex> lock(player->stream_mutex_);
            if (player->stream_cache_fd_ < 0) {
                log_line("player: stream cache handle missing");
                delete stream;
                return MPV_ERROR_LOADING_FAILED;
            }
            logf("player: stream opened cached path=%s kind=video", player->stream_cache_path_.c_str());
        }
        info->cookie = stream;
        info->read_fn = &SwitchPlayer::stream_read;
        info->seek_fn = &SwitchPlayer::stream_seek;
        // size_fn stays null on purpose. The demuxer does not need the total size
        // to seek by byte offset, and with an unknown size ffmpeg cannot attempt
        // SEEK_END. That matters for fragmented MP4: a seekable stream with a known
        // size makes mov_read_mfra() jump to the end of the file for the fragment
        // index, which for a partially downloaded cache file is the one offset we
        // can never serve.
        info->size_fn = nullptr;
        info->close_fn = &SwitchPlayer::stream_close;
        return 0;
    }

    // Seeks are served straight out of the download cache file, so only bytes that
    // already landed can be reached. Targets past the buffered edge are rejected
    // instead of waited for: the downloader walks the stream strictly forward, so
    // blocking on a far target would stall the demuxer for as long as the rest of
    // the download takes.
    static int64_t stream_seek(void* cookie, int64_t offset) {
        auto* stream = static_cast<StreamSession*>(cookie);
        if (!stream || !stream->player) {
            return MPV_ERROR_GENERIC;
        }
        if (offset < 0) {
            return MPV_ERROR_UNSUPPORTED;
        }

        auto* player = stream->player;
        const auto target = static_cast<uint64_t>(offset);
        if (stream->is_audio) {
            std::lock_guard<std::mutex> lock(player->audio_mutex_);
            if (player->audio_cache_fd_ < 0 || target > player->audio_downloaded_bytes_.load()) {
                return MPV_ERROR_UNSUPPORTED;
            }
        } else {
            std::lock_guard<std::mutex> lock(player->stream_mutex_);
            if (player->stream_cache_fd_ < 0 || target > player->streamed_bytes_) {
                return MPV_ERROR_UNSUPPORTED;
            }
        }

        stream->position = static_cast<size_t>(target);
        return offset;
    }

    static int64_t stream_read(void* cookie, char* buffer, uint64_t bytes) {
        auto* stream = static_cast<StreamSession*>(cookie);
        if (!stream || !stream->player) {
            return MPV_ERROR_GENERIC;
        }

        auto* player = stream->player;
        if (stream->is_audio) {
            std::unique_lock<std::mutex> lock(player->audio_mutex_);
            if (player->audio_cache_fd_ < 0) {
                return MPV_ERROR_GENERIC;
            }
            while (stream->position >= player->audio_downloaded_bytes_.load() && !player->audio_download_done_.load()) {
                player->audio_cv_.wait_for(lock, std::chrono::milliseconds(100));
            }

            const size_t available = player->audio_downloaded_bytes_.load() > stream->position
                ? player->audio_downloaded_bytes_.load() - stream->position
                : 0;
            const bool failed = player->audio_download_done_.load() && !player->audio_download_success_.load();
            if (available == 0) {
                return failed ? MPV_ERROR_GENERIC : 0;
            }

            const size_t to_read = std::min<size_t>(available, static_cast<size_t>(bytes));
            const size_t read = read_at_fd(player->audio_cache_fd_, buffer, to_read, stream->position);
            if (read == 0) {
                return MPV_ERROR_GENERIC;
            }
            stream->position += read;
            return static_cast<int64_t>(read);
        }

        std::unique_lock<std::mutex> lock(player->stream_mutex_);
        if (player->stream_cache_fd_ < 0) {
            return MPV_ERROR_GENERIC;
        }
        while (stream->position >= player->streamed_bytes_ && !player->stream_download_done_) {
            player->stream_cv_.wait_for(lock, std::chrono::milliseconds(100));
        }

        const size_t available = player->streamed_bytes_ > stream->position
            ? player->streamed_bytes_ - stream->position
            : 0;
        const bool failed = player->stream_download_done_ && !player->stream_download_success_;
        if (available == 0) {
            return failed ? MPV_ERROR_GENERIC : 0;
        }

        const size_t to_read = std::min<size_t>(available, static_cast<size_t>(bytes));
        const size_t read = read_at_fd(player->stream_cache_fd_, buffer, to_read, stream->position);
        if (read == 0) {
            return MPV_ERROR_GENERIC;
        }
        stream->position += read;
        return static_cast<int64_t>(read);
    }

    static void stream_close(void* cookie) {
        delete static_cast<StreamSession*>(cookie);
    }

    static int on_curl_progress(
        void* clientp,
        curl_off_t dltotal,
        curl_off_t dlnow,
        curl_off_t /*ultotal*/,
        curl_off_t /*ulnow*/) {
        auto* player = static_cast<SwitchPlayer*>(clientp);
        if (player->stream_abort_.load()) {
            return 1;
        }
        player->update_download_progress(dltotal, dlnow);
        return 0;
    }

    static size_t on_stream_write(void* ptr, size_t size, size_t nmemb, void* userdata) {
        auto* player = static_cast<SwitchPlayer*>(userdata);
        const size_t total_size = size * nmemb;
        std::lock_guard<std::mutex> lock(player->stream_mutex_);
        if (player->stream_cache_fd_ < 0) {
            return 0;
        }

        const size_t write_offset = player->streamed_bytes_;
        const size_t written = write_at_fd(
            player->stream_cache_fd_, static_cast<const char*>(ptr), total_size, write_offset);
        player->streamed_bytes_ += written;
        player->stream_cv_.notify_all();
        return written;
    }

    static size_t on_audio_stream_write(void* ptr, size_t size, size_t nmemb, void* userdata) {
        auto* player = static_cast<SwitchPlayer*>(userdata);
        const size_t total_size = size * nmemb;
        std::lock_guard<std::mutex> lock(player->audio_mutex_);
        if (player->audio_cache_fd_ < 0) {
            return 0;
        }

        const size_t write_offset = player->audio_downloaded_bytes_.load();
        const size_t written = write_at_fd(
            player->audio_cache_fd_, static_cast<const char*>(ptr), total_size, write_offset);
        player->audio_downloaded_bytes_.store(write_offset + written);
        if (write_offset == 0 && written > 0) {
            logf("player: audio first bytes received=%zu", written);
        }
        player->audio_cv_.notify_all();
        return written;
    }

    static int on_audio_curl_progress(
        void* clientp,
        curl_off_t /*dltotal*/,
        curl_off_t /*dlnow*/,
        curl_off_t /*ultotal*/,
        curl_off_t /*ulnow*/) {
        auto* player = static_cast<SwitchPlayer*>(clientp);
        return player->audio_download_abort_.load() ? 1 : 0;
    }

    void set_loading_status(const std::string& title, const std::string& detail) {
        std::lock_guard<std::mutex> lock(status_mutex_);
        const auto& normalized_title = title;
        const auto& normalized_detail = detail;
        if (normalized_title == loading_title_ && normalized_detail == loading_detail_) {
            return;
        }
        loading_title_ = normalized_title;
        loading_detail_ = normalized_detail;
        logf("player: status title=%s detail=%s", loading_title_.c_str(), loading_detail_.c_str());
    }

    std::pair<std::string, std::string> get_loading_status() const {
        std::lock_guard<std::mutex> lock(status_mutex_);
        return {loading_title_, loading_detail_};
    }

    void show_osd_message(const std::string& message, int duration_ms = 2500) {
        osd_message_ = message;
        osd_visible_until_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(duration_ms);
    }

    bool is_temporary_osd_visible() const {
        return std::chrono::steady_clock::now() < osd_visible_until_;
    }

    bool should_draw_osd() const {
        return first_frame_rendered_ && (osd_pinned_ || last_pause_state_ || is_temporary_osd_visible());
    }

    void refresh_osd_snapshot(bool force = false) {
        if (!mpv_) {
            return;
        }

        const auto now = std::chrono::steady_clock::now();
        if (!force && now - last_osd_refresh_ < std::chrono::milliseconds(200)) {
            return;
        }
        last_osd_refresh_ = now;

        double value = 0.0;
        if (now >= osd_time_hold_until_
            && mpv_get_property(mpv_, "time-pos", MPV_FORMAT_DOUBLE, &value) >= 0 && std::isfinite(value)) {
            last_time_pos_ = std::max(0.0, value);
        }
        if (mpv_get_property(mpv_, "duration", MPV_FORMAT_DOUBLE, &value) >= 0 && std::isfinite(value)) {
            last_duration_ = std::max(0.0, value);
        }
        if (mpv_get_property(mpv_, "volume", MPV_FORMAT_DOUBLE, &value) >= 0 && std::isfinite(value)) {
            last_volume_ = clamp_double(value / volume_scale_, 0.0, 130.0);
        }

        int paused_flag = 0;
        if (mpv_get_property(mpv_, "pause", MPV_FORMAT_FLAG, &paused_flag) >= 0) {
            last_pause_state_ = paused_flag != 0;
        }

        if (osd_title_.empty()) osd_title_ = get_mpv_property_text("media-title");
        eof_ = flag("eof-reached");
        seeking_ = flag("seeking");
        bool waiting = flag("paused-for-cache") || seeking_;
        if (waiting && !buffering_) buffering_since_ = now;
        buffering_ = waiting;
        if (mpv_get_property(mpv_, "demuxer-cache-time", MPV_FORMAT_DOUBLE, &value) >= 0 && std::isfinite(value))
            cache_time_ = value;
    }

    std::string get_mpv_property_text(const char* name) const {
        if (!mpv_ || !name) {
            return {};
        }

        char* value = mpv_get_property_string(mpv_, name);
        if (!value) {
            return {};
        }

        std::string result = value;
        mpv_free(value);
        return result;
    }

    void log_audio_state(const char* phase) const {
        const std::string aid = get_mpv_property_text("aid");
        const std::string codec = get_mpv_property_text("audio-codec-name");
        const std::string channels = get_mpv_property_text("audio-params/channel-count");
        const std::string rate = get_mpv_property_text("audio-params/samplerate");
        const std::string ao = get_mpv_property_text("current-ao");
        const std::string device = get_mpv_property_text("audio-device");
        logf("player: audio-state phase=%s aid=%s codec=%s channels=%s rate=%s ao=%s device=%s",
             phase ? phase : "unknown",
             aid.empty() ? "none" : aid.c_str(),
             codec.empty() ? "none" : codec.c_str(),
             channels.empty() ? "none" : channels.c_str(),
             rate.empty() ? "none" : rate.c_str(),
             ao.empty() ? "none" : ao.c_str(),
             device.empty() ? "none" : device.c_str());
    }

    void toggle_osd(bool& force_redraw) {
        osd_pinned_ = !osd_pinned_;
        show_osd_message(
            osd_pinned_ ? newpipe::tr("player/osd/locked")
                        : newpipe::tr("player/osd/auto"),
            1800);
        force_redraw = true;
    }

    using Clock = std::chrono::steady_clock;
    SeekGesture gesture_;
    SeekPreview preview_;
    std::vector<SubtitleTrack> subtitles_;
    std::vector<PlaybackQualityMode> qualities_{PlaybackQualityMode::BEST};
    std::thread caption_thread_;
    std::atomic<bool> captions_ready_{false};
    std::atomic<bool> cancel_caption_{false};
    WebVtt downloaded_captions_;
    std::string downloading_label_;
    bool caption_success_ = false;
    int menu_row_ = -1;
    PlayerOptions draft_;
    NextVideo next_;
    bool completed_ = false;
    bool eof_ = false;
    bool buffering_ = false;
    bool seeking_ = false;
    Clock::time_point buffering_since_{};
    Clock::time_point last_save_{};
    Clock::time_point preview_until_{};
    double preview_position_ = 0;
    double cache_time_ = 0;
    bool resume_pending_ = true;
    bool notify_restored_ = false;
    bool defer_save_ = false;

    static std::string ui(const char* key) {
        return newpipe::tr(std::string("player/ui/") + key);
    }

    bool flag(const char* name) {
        int value = 0;
        return mpv_get_property(mpv_, name, MPV_FORMAT_FLAG, &value) >= 0 && value;
    }

    void save_position() {
        if (!request_.save_progress || !first_frame_rendered_ || active_is_live_
            || (!completed_ && (!last_duration_ || resume_pending_ || defer_save_ || seeking_))) return;
        request_.save_progress(last_time_pos_, last_duration_, completed_);
        last_save_ = Clock::now();
    }

    void choose_next(bool& running) {
        if (!request_.play_next) return;
        completed_ = true;
        request_.play_next();
        running = false;
        log_line("player: next requested");
    }

    void start_captions() {
        if (caption_thread_.joinable() || options_.caption.empty() || options_.cues) return;
        for (const auto& track : subtitles_) {
            if (track.label != options_.caption) continue;
            downloading_label_ = track.label;
            cancel_caption_.store(false);
            caption_thread_ = std::thread([this, url = track.url] {
                std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
                PlayerAsset body{4 * 1024 * 1024, {}};
                caption_success_ = body.fetch(curl.get(), url, cancel_caption_) &&
                    downloaded_captions_.parse(std::string_view(
                        reinterpret_cast<const char*>(body.bytes.data()), body.bytes.size()));
                captions_ready_.store(true);
            });
            return;
        }
        options_.caption.clear();
    }

    void poll_captions() {
        if (!captions_ready_.exchange(false)) return;
        caption_thread_.join();
        if (cancel_caption_ || downloading_label_ != options_.caption) {
            start_captions();
        } else if (caption_success_) {
            options_.cues = std::make_shared<WebVtt>(std::move(downloaded_captions_));
            log_line("player: captions loaded");
        } else {
            options_.caption.clear();
            show_osd_message(ui("caption_error"));
        }
    }

#include "segments.inc"

    void update_playback(bool& running, bool& paused, bool& redraw) {
        const auto now = Clock::now();
        refresh_osd_snapshot();
        poll_captions();
        update_segments(paused, redraw);
        if (gesture_.direction()) {
            double end = last_duration_ - 1;
            if (auto limit = buffered_seek_limit_seconds()) end = std::min(end, *limit - 2);
            if (gesture_.advance(end, now)) redraw = true;
        }
        if (resume_pending_ && last_duration_ > 0) {
            resume_pending_ = false;
            last_save_ = now;
            if (!active_is_live_ && request_.resume_seconds > 0 && request_.resume_seconds < last_duration_ - 1) {
                auto limit = buffered_seek_limit_seconds();
                if (!is_media_seekable() || (limit && *limit < request_.resume_seconds + 2)) {
                    defer_save_ = true;
                    show_osd_message(ui("resume_unavailable"));
                } else {
                    seek_relative(request_.resume_seconds - last_time_pos_, redraw);
                    defer_save_ = true;
                    logf("player: resume target=%.1f", request_.resume_seconds);
                }
            }
        }
        if (defer_save_ && now > osd_time_hold_until_ && !seeking_
            && last_time_pos_ >= request_.resume_seconds - 2) defer_save_ = false;
        if (now - last_save_ > std::chrono::seconds(30) && !paused && !seeking_
            && now > osd_time_hold_until_) save_position();

        if (notify_restored_) {
            notify_restored_ = false;
            show_osd_message(newpipe::tr("player/osd/quality_restored"), 3500);
        }
        const bool pending_seek = seeking_ || now < osd_time_hold_until_;
        const bool blocked = paused || chapter_open_ || gesture_.direction() || menu_row_ >= 0
            || exit_choice_ != ExitChoice::Hidden || pending_seek;
        if (eof_ && !pending_seek) completed_ = true;
        if (next_.update(last_time_pos_, last_duration_, !active_is_live_ && request_.play_next,
                         blocked, eof_, now < preview_until_)) choose_next(running);
    }

    void release_seek(int direction, bool& redraw) {
        if (!direction || direction != gesture_.direction()) return;
        auto target = gesture_.release(direction, last_time_pos_);
        if (!target) {
            redraw = true;
            show_osd_message(newpipe::tr("player/osd/seek_unavailable"), 2000);
        } else if (seek_relative(*target - last_time_pos_, redraw)) {
            preview_position_ = last_time_pos_;
            preview_until_ = Clock::now() + std::chrono::milliseconds(2200);
        }
    }

    std::string quality_name(PlaybackQualityMode value) const {
        switch (value) {
            case PlaybackQualityMode::HD_1080: return "1080p";
            case PlaybackQualityMode::HD_720: return "720p";
            case PlaybackQualityMode::LOW_320: return "360p";
            default: return ui("auto");
        }
    }

    void menu_input(Uint8 button, bool& running, bool paused) {
        int delta = button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT ? 1 :
                    button == SDL_CONTROLLER_BUTTON_DPAD_LEFT ? -1 : 0;
        if (button == SDL_CONTROLLER_BUTTON_A || button == SDL_CONTROLLER_BUTTON_Y) {
            menu_row_ = -1;
            return;
        }
        if (button == SDL_CONTROLLER_BUTTON_DPAD_UP) menu_row_ = (menu_row_ + 2) % 3;
        if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) menu_row_ = (menu_row_ + 1) % 3;
        if (delta && menu_row_ == 0 && qualities_.size() > 1) {
            int index = std::find(qualities_.begin(), qualities_.end(), draft_.quality) - qualities_.begin();
            int count = static_cast<int>(qualities_.size());
            draft_.quality = qualities_[(index + count + delta) % count];
        }
        if (delta && menu_row_ == 1) {
            int count = static_cast<int>(kSpeeds.size());
            draft_.speed = (draft_.speed + count + delta) % count;
        }
        if (delta && menu_row_ == 2) {
            int count = static_cast<int>(subtitles_.size()) + 1;
            int index = 0;
            for (int i = 1; i < count; ++i)
                if (subtitles_[i - 1].label == draft_.caption) index = i;
            index = (index + count + delta) % count;
            draft_.caption = index ? subtitles_[index - 1].label : "";
        }
        if (button != SDL_CONTROLLER_BUTTON_B) return;
        menu_row_ = -1;
        if (draft_.quality != options_.quality) {
            session_.change(draft_, last_time_pos_, last_volume_, paused);
            running = false;
            return;
        }
        double speed = kSpeeds[draft_.speed];
        if (mpv_set_property(mpv_, "speed", MPV_FORMAT_DOUBLE, &speed) >= 0)
            options_.speed = draft_.speed;
        if (draft_.caption != options_.caption) {
            options_.caption = draft_.caption;
            cancel_caption_.store(true);
            options_.cues.reset();
            start_captions();
        }
        show_osd_message(ui("applied"));
    }

    void draw_settings(PlayerOverlay& p) {
        p.box(0, 0, 1280, 720, 0, nvgRGBA(0, 0, 0, 128));
        p.box(604, 126, 626, 468, 22, p.dark);
        p.text(646, 180, 34, ui("settings"), p.white, 534);
        std::array<std::string, 3> names{ui("quality"), ui("speed"), ui("captions")};
        std::array<std::string, 3> values{
            qualities_.size() > 1 ? quality_name(draft_.quality) : active_quality_label_,
            kSpeedNames[draft_.speed],
            subtitles_.empty() ? ui("none") : draft_.caption.empty() ? ui("off") : draft_.caption};
        for (int i = 0; i < 3; i++) {
            bool selected = i == menu_row_;
            float y = 260 + 86 * i;
            auto color = selected ? p.dark : p.white;
            p.box(632, y - 38, 570, 76, 14, selected ? p.white : nvgRGB(42, 47, 60));
            p.text(654, y, 24, names[i], color, 164);
            bool adjustable = i == 1 || (i == 0 ? qualities_.size() > 1 : !subtitles_.empty());
            if (adjustable) {
                p.text(832, y, 27, "<", color, 26);
                p.text(1160, y, 27, ">", color, 26);
            }
            p.text(1005, y, 25, values[i], color, 280, NVG_ALIGN_CENTER);
        }
        p.text(646, 501, 19, draft_.quality != options_.quality ? ui("reload") : ui("menu_hint"), p.soft, 550);
        p.text(646, 550, 23, ui("apply"), p.white, 550);
    }

    void draw_caption(PlayerOverlay& p, bool raised) {
        if (!options_.cues) return;
        auto cue = options_.cues->text_at(last_time_pos_);
        if (cue.empty()) return;
        nvgFontSize(p.vg, 31);
        NVGtextRow rows[3]{};
        int count = nvgTextBreakLines(p.vg, cue.data(), cue.data() + cue.size(), 1020, rows, 3);
        for (int i = 0; i < count; ++i) {
            float y = (raised ? 496 : 644) - (count - i - 1) * 42;
            float w = rows[i].width + 34;
            p.box(640 - w / 2, y - 21, w, 42, 5, nvgRGBA(0, 0, 0, 210));
            p.text(640, y, 31, std::string(rows[i].start, rows[i].end), p.white, 1040, NVG_ALIGN_CENTER);
        }
    }

    void render_playback_osd(int width, int height) {
        const auto now = Clock::now();
        const bool preview = gesture_.scrubbing() || now < preview_until_;
        const bool visible = should_draw_osd() || preview;
        const bool waiting = buffering_ && !last_pause_state_ &&
            now - buffering_since_ >= std::chrono::milliseconds(350);
        if (!visible && !chapter_open_ && menu_row_ < 0 && !waiting && !next_.seconds && options_.caption.empty()) return;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, width, height);
        if (!tried_dialog_font_) init_dialog_font();
        if (!dialog_vg_) {
            if (visible || menu_row_ >= 0) {
                auto msg = menu_row_ >= 0 ? "B BACK" : format_playback_time(last_time_pos_);
                draw_text_line(48, height - 72, 3, height, msg, 1, 1, 1);
            }
            return;
        }
        PlayerOverlay p(dialog_vg_, height);
        if (chapter_open_) {
            draw_chapters(p);
            return;
        }
        if (menu_row_ >= 0) {
            draw_settings(p);
            return;
        }
        if (!preview) draw_caption(p, visible);
        if (visible) {
            p.shade(0, 170, false);
            p.shade(462, 258, true);
            p.text(52, 57, 35, osd_title_, p.white, 930);
            p.text(1228, 56, 23, active_quality_label_, p.white, 230, NVG_ALIGN_RIGHT);
            if (is_temporary_osd_visible() && !osd_message_.empty())
                p.text(53, 103, 23, osd_message_, p.soft, 840);
            double position = gesture_.scrubbing() ? gesture_.target() : last_time_pos_;
            p.playback_icon(last_pause_state_);
            std::string time = active_is_live_ ? newpipe::tr("player/status/live")
                : format_playback_time(position) + "  /  " + format_playback_time(last_duration_);
            p.text(116, 586, 26, time, p.white, 400);
            auto info = std::string(kSpeedNames[options_.speed]) + "     " + newpipe::tr("player/osd/volume",
                static_cast<int>(std::lround(last_volume_))) + "%";
            p.text(1228, 586, 23, info, p.white, 360, NVG_ALIGN_RIGHT);
            p.box(52, 628, 1176, 7, 3, nvgRGBA(230, 235, 244, 84));
            double duration = std::max(1.0, last_duration_);
            double buffered = buffered_ratio().value_or(cache_time_ / duration);
            p.box(52, 628, 1176 * clamp_double(buffered, 0, 1), 7, 3, nvgRGBA(255, 255, 255, 120));
            float x = 52 + 1176 * (active_is_live_ ? 1 : clamp_double(position / duration, 0, 1));
            p.box(52, 628, x - 52, 7, 3, p.accent);
            draw_segment_marks(p, duration, position);
            p.box(x - 9, 622, 18, 18, 9, p.white);
            p.text(52, 672, 21, newpipe::tr("player/osd_controls"), p.soft, 1176);
            if (preview) {
                float cx = std::clamp(x, 164.f, 1116.f);
                double target = gesture_.scrubbing() ? gesture_.target() : preview_position_;
                p.box(cx - 77, 499, 154, 45, 14, p.dark);
                p.text(cx, 521, 24, format_playback_time(target), p.white, 148, NVG_ALIGN_CENTER);
                preview_.draw(p.vg, target, last_duration_, cx - 120, 354, 240, 135);
            }
        }
        if (next_.seconds > 0 && !preview) {
            next_.presented = true;
            p.box(696, 146, 534, 156, 18, nvgRGBA(18, 23, 32, 241));
            p.text(722, 181, 22, newpipe::tr("player/ui/next", next_.seconds), p.soft, 480);
            p.text(722, 224, 26, request_.next_title, p.white, 480);
            p.text(722, 268, 20, ui("next_hint"), p.soft, 480);
        }
        if (waiting && !gesture_.scrubbing()) p.spinner(640, 360, SDL_GetTicks() * .006f);
    }

    bool prepare_stream(std::string& error) {
        use_stream_bridge_ = false;
        active_local_media_path_.clear();
        active_external_audio_local_path_.clear();
        audio_download_done_.store(false);
        audio_download_success_.store(false);
        audio_download_abort_.store(false);
        audio_downloaded_bytes_.store(0);
        audio_prefetch_min_bytes_ = 0;
        audio_attach_attempted_ = false;
        audio_wait_logged_ = false;
        audio_download_error_.clear();
        stream_total_bytes_ = 0;
        audio_total_bytes_ = 0;
        active_url_ = request_.url;
        active_referer_ = request_.referer;
        active_http_header_fields_ = request_.http_header_fields;
        active_quality_label_.clear();
        active_audio_language_.clear();
        active_hls_bitrate_ = 0;
        active_external_audio_url_.clear();
        fallback_url_.clear();
        fallback_referer_.clear();
        fallback_http_header_fields_.clear();
        fallback_quality_label_.clear();
        fallback_external_audio_url_.clear();
        fallback_attempted_ = false;
        active_use_ump_ = false;
        active_is_live_ = false;

        if (!YouTubeResolver::is_youtube_url(request_.url)) {
            set_loading_status(
                newpipe::tr("player/loading/opening_direct_media"),
                newpipe::tr("player/loading/non_youtube_url"));
            return true;
        }

        YouTubeResolver resolver;
        const auto resolved = resolver.resolve(
            request_.url,
            error,
            [this](const std::string& title, const std::string& detail) {
                set_loading_status(translate_loading_text(title), translate_loading_text(detail));
            }, options_.quality);
        if (!resolved.has_value()) {
            return false;
        }

        preview_.set_spec(resolved->storyboard_spec);
        // mpv 0.36 applies (volume / 100)^3 to amplitude. Keep the UI and
        // the value saved across quality switches in unadjusted volume units.
        if (SettingsStore::instance().settings().normalize_volume)
            volume_scale_ = std::pow(10.0, -resolved->loudness_excess_db.value_or(0.0) / 60.0);
        subtitles_ = resolved->subtitle_tracks;
        const auto preferred = SettingsStore::instance().settings().language == "ko" ? "ko" : "en";
        std::stable_partition(subtitles_.begin(), subtitles_.end(),
            [&](const auto& track) { return track.language == preferred; });
        for (int h : resolved->available_heights) {
            if (h == 1080) qualities_.push_back(PlaybackQualityMode::HD_1080);
            if (h == 720) qualities_.push_back(PlaybackQualityMode::HD_720);
            if (h == 360) qualities_.push_back(PlaybackQualityMode::LOW_320);
        }
        logf("player: heights=%zu captions=%zu preview=%d", qualities_.size() - 1,
            subtitles_.size(), int(!resolved->storyboard_spec.empty()));
        active_url_ = resolved->stream_url;
        active_referer_ = resolved->referer;
        active_http_header_fields_ = resolved->http_header_fields;
        active_quality_label_ = resolved->quality_label;
        active_audio_language_ = resolved->audio_language;
        active_hls_bitrate_ = resolved->hls_bitrate;
        hls_video_url_ = resolved->hls_video_url;
        hls_audio_url_ = resolved->hls_audio_url;
        active_external_audio_url_ = resolved->external_audio_url;
        fallback_url_ = resolved->fallback_stream_url;
        fallback_referer_ = resolved->fallback_referer;
        fallback_http_header_fields_ = resolved->fallback_http_header_fields;
        fallback_quality_label_ = resolved->fallback_quality_label;
        fallback_external_audio_url_ = resolved->fallback_external_audio_url;
        active_use_ump_ = resolved->use_ump;
        active_is_live_ = resolved->is_live;
        if (!resolved->playlist_body.empty()) {
#ifdef __SWITCH__
            active_local_media_path_ = "sdmc:/switch/switch_newpipe_selected.m3u8";
#else
            active_local_media_path_ = "/tmp/switch_newpipe_selected.m3u8";
#endif
            std::remove(active_local_media_path_.c_str());
            if (!write_text_file(active_local_media_path_, resolved->playlist_body)) {
                error = "local HLS playlist write failed";
                return false;
            }
            active_url_ = active_local_media_path_;
        }

        std::string detail = active_quality_label_.empty()
            ? newpipe::tr("player/loading/direct_stream_ready")
            : active_quality_label_;
        if (active_is_live_) {
            detail += " " + newpipe::tr("player/status/live");
        }
        set_loading_status(newpipe::tr("player/loading/opening_media_stream"), detail);
        logf("player: resolved youtube hls_bitrate=%d", active_hls_bitrate_);
        if (!start_stream_bridge_if_needed(error)) {
            return false;
        }
        start_audio_prefetch_if_needed();
        return true;
    }

    bool start_stream_bridge_if_needed(std::string& error) {
        if (active_is_live_) {
            set_loading_status(
                newpipe::tr("player/loading/opening_live_stream"),
                newpipe::tr("player/loading/direct_playback"));
            return true;
        }

        if (is_manifest_url(active_url_)) {
            set_loading_status(
                newpipe::tr("player/loading/opening_media_stream"),
                newpipe::tr("player/loading/direct_dash_playback"));
            return true;
        }

        if (active_url_.rfind("http://", 0) != 0 && active_url_.rfind("https://", 0) != 0) {
            return true;
        }

        return start_stream_bridge(error);
    }

    void stop_stream_bridge() {
        stream_abort_.store(true);
        stream_cv_.notify_all();

        if (stream_download_thread_.joinable()) {
            stream_download_thread_.join();
        }

        {
            std::lock_guard<std::mutex> lock(stream_mutex_);
            if (stream_cache_fd_ >= 0) {
                ::close(stream_cache_fd_);
                stream_cache_fd_ = -1;
            }
            streamed_bytes_ = 0;
            stream_download_done_ = false;
            stream_download_success_ = false;
            stream_download_error_.clear();
        }
        stream_total_bytes_ = 0;

        if (!stream_cache_path_.empty()) {
            std::remove(stream_cache_path_.c_str());
        }

        stream_abort_.store(false);
        use_stream_bridge_ = false;
    }

    void update_download_progress(curl_off_t dltotal, curl_off_t dlnow) {
        const auto now = std::chrono::steady_clock::now();
        if (dlnow > 0 && now - last_progress_update_ < std::chrono::milliseconds(200)
            && (dltotal <= 0 || dlnow < dltotal)) {
            return;
        }

        last_progress_update_ = now;
        std::string detail;
        if (dltotal > 0) {
            detail = format_megabytes(static_cast<double>(dlnow))
                + " / " + format_megabytes(static_cast<double>(dltotal));
        } else {
            detail = format_megabytes(static_cast<double>(dlnow))
                + " " + newpipe::tr("player/loading/received");
        }
        set_loading_status(newpipe::tr("player/loading/downloading_video_data"), detail);
    }

    static std::string build_ranged_url(const std::string& base_url, const std::string& range, int rn) {
        std::string url = base_url;
        url += (url.find('?') == std::string::npos) ? "?" : "&";
        // NB: no "alr=yes". With alr=yes YouTube may answer a range request with
        // an HTTP 200 whose body is a plaintext redirect URL instead of media;
        // curl writes that URL straight into the stream cache and corrupts
        // playback. A plain range request returns the bytes (or a normal HTTP
        // redirect that curl follows via CURLOPT_FOLLOWLOCATION).
        url += "range=" + range + "&rn=" + std::to_string(rn);
        return url;
    }

    static bool perform_ump_request(
        CURL* curl,
        const std::string& base_url,
        uint64_t range_start,
        uint64_t range_end,
        int request_number,
        std::vector<uint8_t>& media_data,
        long& status_code) {
        if (!curl) {
            return false;
        }

        constexpr std::array<uint8_t, 2> kUmpRequestBody = {120, 0};
        std::string request_url = build_ump_request_url(
            base_url, range_start, range_end, request_number);
        for (int redirect_count = 0; redirect_count < 5; ++redirect_count) {
            CurlByteBuffer response;
            curl_easy_setopt(curl, CURLOPT_URL, request_url.c_str());
            curl_easy_setopt(curl, CURLOPT_POST, 1L);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, kUmpRequestBody.data());
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(kUmpRequestBody.size()));
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &append_curl_bytes);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);

            const CURLcode result = curl_easy_perform(curl);
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status_code);
            if (result != CURLE_OK || status_code < 200 || status_code >= 300) {
                logf("player: UMP request failed curl=%d status=%ld",
                     static_cast<int>(result), status_code);
                return false;
            }

            const auto parsed = parse_ump_response(response.bytes.data(), response.bytes.size());
            if (!parsed.complete) {
                logf("player: incomplete UMP envelope bytes=%zu", response.bytes.size());
                return false;
            }
            for (int protection_status : parsed.stream_protection_statuses) {
                logf("player: UMP stream protection status=%d", protection_status);
                if (protection_status >= 3) {
                    return false;
                }
            }
            if (!parsed.redirect_url.empty()) {
                request_url = merge_ump_redirect_parameters(parsed.redirect_url, request_url);
                continue;
            }
            if (parsed.media_data.empty()) {
                log_line("player: UMP response contained no media data");
                return false;
            }
            media_data = parsed.media_data;
            return true;
        }

        log_line("player: too many UMP redirects");
        return false;
    }

    bool perform_chunked_ranged_download(CURL* parent_curl, long& status_code) {
        (void)parent_curl;
        // 1 MiB keeps every request comfortably inside YouTube's un-throttled
        // initial burst window while halving the request count vs 512 KiB.
        constexpr uint64_t kChunkBytes = 1024 * 1024;
        constexpr int kMaxRetries = 5;
        const auto total_size = find_query_u64(active_url_, "clen");
        if (!total_size.has_value() || *total_size == 0) {
            log_line("player: ranged download missing clen");
            return false;
        }

        // Reuse a single keep-alive connection for every range request. Forcing
        // a fresh TLS handshake per chunk was far too slow on real hardware and
        // let playback outrun the download; each ranged request already resets
        // YouTube's throttle counter, so one connection stays un-throttled.
        const auto extra_headers = split_header_fields(active_http_header_fields_);
        CURL* ch = curl_easy_init();
        if (!ch) {
            log_line("player: ranged download curl init failed");
            return false;
        }
        struct curl_slist* ch_headers = nullptr;
        for (const auto& h : extra_headers) {
            ch_headers = curl_slist_append(ch_headers, h.c_str());
        }
        curl_easy_setopt(ch, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(ch, CURLOPT_MAXREDIRS, 10L);
        curl_easy_setopt(
            ch,
            CURLOPT_USERAGENT,
            active_use_ump_ ? kUmpDownloadUserAgent : kDownloadUserAgent);
        curl_easy_setopt(ch, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(ch, CURLOPT_SSL_VERIFYHOST, 0L);
        curl_easy_setopt(ch, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(ch, CURLOPT_TIMEOUT, 30L);
        curl_easy_setopt(ch, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(ch, CURLOPT_HTTPHEADER, ch_headers);
        if (!active_use_ump_) {
            curl_easy_setopt(ch, CURLOPT_WRITEFUNCTION, &SwitchPlayer::on_stream_write);
            curl_easy_setopt(ch, CURLOPT_WRITEDATA, this);
        }
        if (!active_referer_.empty()) {
            curl_easy_setopt(ch, CURLOPT_REFERER, active_referer_.c_str());
        }

        bool completed = false;
        int rn = 0;
        while (!stream_abort_.load()) {
            size_t chunk_start = 0;
            {
                std::lock_guard<std::mutex> lock(stream_mutex_);
                chunk_start = streamed_bytes_;
            }

            if (chunk_start >= *total_size) {
                status_code = 206;
                completed = true;
                break;
            }

            const uint64_t chunk_end = std::min<uint64_t>(
                *total_size - 1, static_cast<uint64_t>(chunk_start) + kChunkBytes - 1);
            const std::string range = std::to_string(chunk_start) + "-" + std::to_string(chunk_end);
            const std::string chunk_url = build_ranged_url(active_url_, range, rn);
            update_download_progress(static_cast<curl_off_t>(*total_size), static_cast<curl_off_t>(chunk_start));

            bool chunk_ok = false;
            for (int retry = 0; retry < kMaxRetries && !stream_abort_.load(); ++retry) {
                if (retry > 0) {
                    logf("player: ranged chunk retry %d range=%s", retry, range.c_str());
                    std::this_thread::sleep_for(std::chrono::milliseconds(1000 * retry));
                }

                CURLcode result = CURLE_OK;
                if (active_use_ump_) {
                    std::vector<uint8_t> media_data;
                    if (perform_ump_request(
                            ch,
                            active_url_,
                            chunk_start,
                            chunk_end,
                            rn,
                            media_data,
                            status_code)
                        && on_stream_write(media_data.data(), 1, media_data.size(), this)
                            == media_data.size()) {
                        chunk_ok = true;
                        break;
                    }
                    result = CURLE_HTTP_RETURNED_ERROR;
                } else {
                    curl_easy_setopt(ch, CURLOPT_URL, chunk_url.c_str());
                    result = curl_easy_perform(ch);
                    curl_easy_getinfo(ch, CURLINFO_RESPONSE_CODE, &status_code);
                    if (result == CURLE_OK && (status_code == 206 || status_code == 200)) {
                        chunk_ok = true;
                        break;
                    }
                }
                logf("player: ranged chunk failed range=%s curl=%d status=%ld attempt=%d",
                     range.c_str(),
                     static_cast<int>(result),
                     status_code,
                     retry + 1);
            }

            if (!chunk_ok) {
                break;
            }

            size_t chunk_written = 0;
            {
                std::lock_guard<std::mutex> lock(stream_mutex_);
                chunk_written = streamed_bytes_ - chunk_start;
            }
            if (chunk_written == 0) {
                logf("player: ranged chunk empty range=%s", range.c_str());
                break;
            }
            ++rn;
        }

        curl_slist_free_all(ch_headers);
        curl_easy_cleanup(ch);
        return completed;
    }

    bool start_stream_bridge(std::string& error) {
        set_loading_status(
            newpipe::tr("player/loading/downloading_video_data"),
            newpipe::tr("player/loading/starting_transfer"));

#ifdef __SWITCH__
        stream_cache_path_ = "sdmc:/switch/switch_newpipe_stream.cache";
#else
        stream_cache_path_ = "/tmp/switch_newpipe_stream.cache";
#endif

        std::remove(stream_cache_path_.c_str());
        stream_cache_fd_ = ::open(stream_cache_path_.c_str(), O_CREAT | O_TRUNC | O_RDWR, 0666);
        if (stream_cache_fd_ < 0) {
            error = "stream cache file open failed";
            return false;
        }

        {
            std::lock_guard<std::mutex> lock(stream_mutex_);
            streamed_bytes_ = 0;
            stream_download_done_ = false;
            stream_download_success_ = false;
            stream_download_error_.clear();
        }

        stream_total_bytes_ = find_query_u64(active_url_, "clen").value_or(0);
        stream_abort_.store(false);
        last_progress_update_ = std::chrono::steady_clock::time_point{};
        stream_download_thread_ = std::thread([this]() {
            CURL* curl = curl_easy_init();
            if (!curl) {
                std::lock_guard<std::mutex> lock(stream_mutex_);
                stream_download_done_ = true;
                stream_download_success_ = false;
                stream_download_error_ = "curl init failed";
                stream_cv_.notify_all();
                return;
            }

            struct curl_slist* header_list = nullptr;
            const auto extra_headers = split_header_fields(active_http_header_fields_);
            for (const auto& header : extra_headers) {
                header_list = curl_slist_append(header_list, header.c_str());
            }

            const bool is_googlevideo = contains_case_insensitive(active_url_, "googlevideo.com/videoplayback");
            const char* ua = is_googlevideo
                ? (active_use_ump_ ? kUmpDownloadUserAgent : kDownloadUserAgent)
                : kUserAgent;

            curl_easy_setopt(curl, CURLOPT_URL, active_url_.c_str());
            curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
            curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
            curl_easy_setopt(curl, CURLOPT_USERAGENT, ua);
            curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
            curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
            curl_easy_setopt(curl, CURLOPT_TIMEOUT, 0L);
            curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(curl, CURLOPT_HTTPHEADER, header_list);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &SwitchPlayer::on_stream_write);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, this);
            curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, &SwitchPlayer::on_curl_progress);
            curl_easy_setopt(curl, CURLOPT_XFERINFODATA, this);
            curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
            if (!active_referer_.empty()) {
                curl_easy_setopt(curl, CURLOPT_REFERER, active_referer_.c_str());
            }
            long status_code = 0;
            CURLcode result = CURLE_OK;
            const bool has_ratebypass = contains_case_insensitive(active_url_, "ratebypass=yes");
            if (is_googlevideo && !has_ratebypass) {
                log_line(active_use_ump_
                    ? "player: using tokenless Android VR UMP ranged download"
                    : "player: using chunked ranged download");
                const bool ok = perform_chunked_ranged_download(curl, status_code);
                result = ok ? CURLE_OK : CURLE_HTTP_RETURNED_ERROR;
            } else {
                if (has_ratebypass) {
                    log_line("player: using direct download (ratebypass)");
                }
                result = curl_easy_perform(curl);
                curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status_code);
            }
            curl_slist_free_all(header_list);
            curl_easy_cleanup(curl);

            {
                std::lock_guard<std::mutex> lock(stream_mutex_);
                stream_download_done_ = true;
                stream_download_success_ =
                    !stream_abort_.load() && result == CURLE_OK
                    && ((status_code >= 200 && status_code < 300) || status_code == 206);
                if (!stream_download_success_) {
                    logf("player: stream download failed url=%s curl=%d status=%ld",
                         active_url_.c_str(),
                         static_cast<int>(result),
                         status_code);
                    stream_download_error_ = stream_abort_.load()
                        ? "stream aborted"
                        : "video stream download failed";
                } else {
                    logf("player: stream download complete bytes=%zu", streamed_bytes_);
                }
                stream_cv_.notify_all();
            }
        });

        std::unique_lock<std::mutex> lock(stream_mutex_);
        while (streamed_bytes_ < kInitialStreamBufferBytes && !stream_download_done_) {
            stream_cv_.wait_for(lock, std::chrono::milliseconds(50));
        }

        if (streamed_bytes_ == 0 && stream_download_done_ && !stream_download_success_) {
            error = stream_download_error_.empty() ? "video stream download failed" : stream_download_error_;
            return false;
        }

        use_stream_bridge_ = true;
        set_loading_status(
            newpipe::tr("player/loading/opening_media_stream"),
            streamed_bytes_ >= kInitialStreamBufferBytes
                ? newpipe::tr("player/loading/initial_buffer_ready")
                : newpipe::tr("player/loading/download_complete"));
        return true;
    }

    bool download_url_to_file(
        const std::string& url,
        const std::string& path,
        const std::string& referer,
        const std::string& header_fields,
        std::atomic<bool>& abort_flag,
        std::atomic<size_t>& downloaded_bytes,
        std::string& error) {
        std::remove(path.c_str());
        const int fd = ::open(path.c_str(), O_CREAT | O_TRUNC | O_RDWR, 0666);
        if (fd < 0) {
            error = "audio cache file open failed";
            return false;
        }

        FileDownloadContext download_context;
        download_context.fd = fd;
        download_context.progress = &downloaded_bytes;

        CURL* curl = curl_easy_init();
        if (!curl) {
            ::close(fd);
            std::remove(path.c_str());
            error = "audio curl init failed";
            return false;
        }

        struct curl_slist* header_list = nullptr;
        const auto extra_headers = split_header_fields(header_fields);
        for (const auto& header : extra_headers) {
            header_list = curl_slist_append(header_list, header.c_str());
        }

        const bool is_gv = contains_case_insensitive(url, "googlevideo.com/videoplayback");
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, is_gv ? kDownloadUserAgent : kUserAgent);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 0L);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, header_list);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &write_download_chunk);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &download_context);
        if (!referer.empty()) {
            curl_easy_setopt(curl, CURLOPT_REFERER, referer.c_str());
        }

        long status_code = 0;
        CURLcode result = CURLE_OK;
        if (contains_case_insensitive(url, "googlevideo.com/videoplayback")) {
            const auto total_size = find_query_u64(url, "clen");
            if (!total_size.has_value() || *total_size == 0) {
                result = CURLE_HTTP_RETURNED_ERROR;
                error = "audio ranged download missing clen";
            } else {
                constexpr uint64_t kChunkBytes = 1024 * 1024;
                constexpr int kMaxRetries = 3;
                int rn = 0;
                while (!abort_flag.load()) {
                    if (download_context.offset >= *total_size) {
                        status_code = 206;
                        break;
                    }

                    const uint64_t chunk_start = download_context.offset;
                    const uint64_t chunk_end = std::min<uint64_t>(
                        *total_size - 1, chunk_start + kChunkBytes - 1);
                    const std::string range = std::to_string(chunk_start) + "-" + std::to_string(chunk_end);
                    const std::string chunk_url = build_ranged_url(url, range, rn);
                    curl_easy_setopt(curl, CURLOPT_URL, chunk_url.c_str());
                    curl_easy_setopt(curl, CURLOPT_RANGE, nullptr);

                    bool chunk_ok = false;
                    for (int retry = 0; retry < kMaxRetries && !abort_flag.load(); ++retry) {
                        if (retry > 0) {
                            std::this_thread::sleep_for(std::chrono::milliseconds(500 * retry));
                            curl_easy_setopt(curl, CURLOPT_URL, chunk_url.c_str());
                        }
                        result = curl_easy_perform(curl);
                        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status_code);
                        if (result == CURLE_OK && (status_code == 206 || status_code == 200)) {
                            chunk_ok = true;
                            break;
                        }
                        logf("player: audio ranged chunk failed range=%s curl=%d status=%ld attempt=%d",
                             range.c_str(),
                             static_cast<int>(result),
                             status_code,
                             retry + 1);
                    }

                    if (!chunk_ok) {
                        error = "audio ranged chunk failed";
                        break;
                    }
                    if (download_context.offset <= chunk_start) {
                        result = CURLE_WRITE_ERROR;
                        error = "audio ranged chunk empty";
                        break;
                    }
                    ++rn;
                }
            }
        } else {
            result = curl_easy_perform(curl);
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status_code);
        }

        curl_slist_free_all(header_list);
        curl_easy_cleanup(curl);
        ::close(fd);

        const bool ok = !abort_flag.load()
            && result == CURLE_OK
            && status_code >= 200
            && status_code < 300;
        if (!ok) {
            if (error.empty()) {
                error = abort_flag.load() ? "audio download aborted" : "audio download failed";
            }
            std::remove(path.c_str());
            return false;
        }

        return true;
    }

    void start_audio_prefetch_if_needed() {
        const std::string source_url = active_external_audio_url_;
        const std::string source_referer = active_referer_;
        const std::string source_headers = active_http_header_fields_;
        const bool source_use_ump = active_use_ump_;
        if (source_url.empty()) {
            pending_external_audio_attach_ = false;
            return;
        }

#ifdef __SWITCH__
        audio_cache_path_ = "sdmc:/switch/switch_newpipe_audio.cache";
#else
        audio_cache_path_ = "/tmp/switch_newpipe_audio.cache";
#endif

        std::remove(audio_cache_path_.c_str());
        {
            std::lock_guard<std::mutex> lock(audio_mutex_);
            audio_cache_fd_ = ::open(audio_cache_path_.c_str(), O_CREAT | O_TRUNC | O_RDWR, 0666);
        }
        if (audio_cache_fd_ < 0) {
            pending_external_audio_attach_ = false;
            audio_download_done_.store(true);
            audio_download_success_.store(false);
            audio_download_error_ = "audio cache file open failed";
            return;
        }

        audio_total_bytes_ = find_query_u64(source_url, "clen").value_or(0);
        audio_prefetch_min_bytes_ = contains_case_insensitive(source_url, "googlevideo.com/videoplayback")
            ? 1024 * 1024
            : 0;
        pending_external_audio_attach_ = true;
        logf("player: start audio prefetch kind=split-audio url=%s", source_url.c_str());
        audio_download_thread_ = std::thread([this, source_url, source_referer, source_headers, source_use_ump]() {
            CURL* curl = curl_easy_init();
            if (!curl) {
                audio_download_success_.store(false);
                audio_download_error_ = "audio curl init failed";
                audio_download_done_.store(true);
                audio_cv_.notify_all();
                return;
            }

            struct curl_slist* header_list = nullptr;
            const auto extra_headers = split_header_fields(source_headers);
            for (const auto& header : extra_headers) {
                header_list = curl_slist_append(header_list, header.c_str());
            }

            const bool is_googlevideo_audio = contains_case_insensitive(source_url, "googlevideo.com/videoplayback");
            const char* audio_ua = is_googlevideo_audio
                ? (source_use_ump ? kUmpDownloadUserAgent : kDownloadUserAgent)
                : kUserAgent;

            curl_easy_setopt(curl, CURLOPT_URL, source_url.c_str());
            curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
            curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
            curl_easy_setopt(curl, CURLOPT_USERAGENT, audio_ua);
            curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
            curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
            curl_easy_setopt(curl, CURLOPT_TIMEOUT, 0L);
            curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(curl, CURLOPT_HTTPHEADER, header_list);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &SwitchPlayer::on_audio_stream_write);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, this);
            curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, &SwitchPlayer::on_audio_curl_progress);
            curl_easy_setopt(curl, CURLOPT_XFERINFODATA, this);
            curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
            if (!source_referer.empty()) {
                curl_easy_setopt(curl, CURLOPT_REFERER, source_referer.c_str());
            }

            long status_code = 0;
            CURLcode result = CURLE_OK;
            if (contains_case_insensitive(source_url, "googlevideo.com/videoplayback") && source_use_ump) {
                const auto total_size = find_query_u64(source_url, "clen");
                if (!total_size.has_value() || *total_size == 0) {
                    result = CURLE_HTTP_RETURNED_ERROR;
                    audio_download_error_ = "audio UMP download missing clen";
                } else {
                    constexpr uint64_t kChunkBytes = 1024 * 1024;
                    constexpr int kMaxRetries = 5;
                    int rn = 0;
                    while (!audio_download_abort_.load()) {
                        const size_t chunk_start = audio_downloaded_bytes_.load();
                        if (chunk_start >= *total_size) {
                            status_code = 200;
                            break;
                        }
                        const uint64_t chunk_end = std::min<uint64_t>(
                            *total_size - 1,
                            static_cast<uint64_t>(chunk_start) + kChunkBytes - 1);
                        bool chunk_ok = false;
                        for (int retry = 0; retry < kMaxRetries && !audio_download_abort_.load(); ++retry) {
                            if (retry > 0) {
                                std::this_thread::sleep_for(std::chrono::milliseconds(750 * retry));
                            }
                            std::vector<uint8_t> media_data;
                            if (perform_ump_request(
                                    curl,
                                    source_url,
                                    chunk_start,
                                    chunk_end,
                                    rn,
                                    media_data,
                                    status_code)
                                && on_audio_stream_write(media_data.data(), 1, media_data.size(), this)
                                    == media_data.size()) {
                                chunk_ok = true;
                                result = CURLE_OK;
                                break;
                            }
                            result = CURLE_HTTP_RETURNED_ERROR;
                        }
                        if (!chunk_ok) {
                            audio_download_error_ = "audio UMP ranged chunk failed";
                            break;
                        }
                        ++rn;
                    }
                }
                curl_slist_free_all(header_list);
                curl_easy_cleanup(curl);
                curl = nullptr;
                header_list = nullptr;
            } else if (contains_case_insensitive(source_url, "googlevideo.com/videoplayback")) {
                // Use fresh curl handle per chunk to avoid connection reuse issues
                // with YouTube CDN concurrent download limits.
                curl_slist_free_all(header_list);
                curl_easy_cleanup(curl);
                curl = nullptr;
                header_list = nullptr;

                const auto total_size = find_query_u64(source_url, "clen");
                if (!total_size.has_value() || *total_size == 0) {
                    result = CURLE_HTTP_RETURNED_ERROR;
                    audio_download_error_ = "audio ranged download missing clen";
                } else {
                    constexpr uint64_t kChunkBytes = 512 * 1024;
                    constexpr int kMaxRetries = 5;
                    int rn = 0;
                    while (!audio_download_abort_.load()) {
                        const size_t chunk_start = audio_downloaded_bytes_.load();
                        if (chunk_start >= *total_size) {
                            status_code = 206;
                            break;
                        }

                        const uint64_t chunk_end = std::min<uint64_t>(
                            *total_size - 1, static_cast<uint64_t>(chunk_start) + kChunkBytes - 1);
                        const std::string range = std::to_string(chunk_start) + "-" + std::to_string(chunk_end);
                        const std::string chunk_url = build_ranged_url(source_url, range, rn);

                        bool chunk_ok = false;
                        for (int retry = 0; retry < kMaxRetries && !audio_download_abort_.load(); ++retry) {
                            if (retry > 0) {
                                std::this_thread::sleep_for(std::chrono::milliseconds(1000 * retry));
                            }

                            CURL* ch = curl_easy_init();
                            if (!ch) break;
                            struct curl_slist* ch_headers = nullptr;
                            for (const auto& h : extra_headers) {
                                ch_headers = curl_slist_append(ch_headers, h.c_str());
                            }
                            curl_easy_setopt(ch, CURLOPT_URL, chunk_url.c_str());
                            curl_easy_setopt(ch, CURLOPT_FOLLOWLOCATION, 1L);
                            curl_easy_setopt(ch, CURLOPT_MAXREDIRS, 10L);
                            curl_easy_setopt(ch, CURLOPT_USERAGENT, audio_ua);
                            curl_easy_setopt(ch, CURLOPT_SSL_VERIFYPEER, 0L);
                            curl_easy_setopt(ch, CURLOPT_SSL_VERIFYHOST, 0L);
                            curl_easy_setopt(ch, CURLOPT_CONNECTTIMEOUT, 15L);
                            curl_easy_setopt(ch, CURLOPT_TIMEOUT, 30L);
                            curl_easy_setopt(ch, CURLOPT_NOSIGNAL, 1L);
                            curl_easy_setopt(ch, CURLOPT_HTTPHEADER, ch_headers);
                            curl_easy_setopt(ch, CURLOPT_WRITEFUNCTION, &SwitchPlayer::on_audio_stream_write);
                            curl_easy_setopt(ch, CURLOPT_WRITEDATA, this);
                            curl_easy_setopt(ch, CURLOPT_FRESH_CONNECT, 1L);
                            curl_easy_setopt(ch, CURLOPT_FORBID_REUSE, 1L);
                            if (!source_referer.empty()) {
                                curl_easy_setopt(ch, CURLOPT_REFERER, source_referer.c_str());
                            }

                            result = curl_easy_perform(ch);
                            curl_easy_getinfo(ch, CURLINFO_RESPONSE_CODE, &status_code);
                            curl_slist_free_all(ch_headers);
                            curl_easy_cleanup(ch);

                            if (result == CURLE_OK && (status_code == 206 || status_code == 200)) {
                                chunk_ok = true;
                                break;
                            }
                            logf("player: audio ranged chunk failed range=%s curl=%d status=%ld attempt=%d",
                                 range.c_str(),
                                 static_cast<int>(result),
                                 status_code,
                                 retry + 1);
                        }

                        if (!chunk_ok) {
                            audio_download_error_ = "audio ranged chunk failed";
                            break;
                        }
                        if (audio_downloaded_bytes_.load() <= chunk_start) {
                            result = CURLE_WRITE_ERROR;
                            audio_download_error_ = "audio ranged chunk empty";
                            break;
                        }
                        ++rn;
                    }
                }
            } else {
                result = curl_easy_perform(curl);
                curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status_code);
                curl_slist_free_all(header_list);
                curl_easy_cleanup(curl);
            }
            // curl and header_list already cleaned up above

            const bool ok = !audio_download_abort_.load()
                && result == CURLE_OK
                && ((status_code >= 200 && status_code < 300) || status_code == 206);
            audio_download_success_.store(ok);
            audio_download_error_ = ok
                ? std::string()
                : (!audio_download_error_.empty()
                    ? audio_download_error_
                    : (audio_download_abort_.load() ? "audio download aborted" : "audio stream download failed"));
            audio_download_done_.store(true);
            audio_cv_.notify_all();
            if (ok) {
                logf("player: audio prefetch complete bytes=%zu", audio_downloaded_bytes_.load());
            } else {
                logf("player: audio prefetch failed error=%s curl=%d status=%ld",
                     audio_download_error_.c_str(),
                     static_cast<int>(result),
                     status_code);
            }
        });
    }

    void stop_audio_prefetch() {
        audio_download_abort_.store(true);
        if (audio_download_thread_.joinable()) {
            audio_download_thread_.join();
        }
        {
            std::lock_guard<std::mutex> lock(audio_mutex_);
            if (audio_cache_fd_ >= 0) {
                ::close(audio_cache_fd_);
                audio_cache_fd_ = -1;
            }
        }
        audio_download_abort_.store(false);
        audio_download_done_.store(false);
        audio_download_success_.store(false);
        audio_downloaded_bytes_.store(0);
        audio_total_bytes_ = 0;
        audio_prefetch_min_bytes_ = 0;
        audio_attach_attempted_ = false;
        audio_wait_logged_ = false;
        audio_download_error_.clear();
        if (!audio_cache_path_.empty()) {
            std::remove(audio_cache_path_.c_str());
            audio_cache_path_.clear();
        }
    }

    void start_prepare() {
        prepare_error_.clear();
        prepare_done_.store(false);
        prepare_success_.store(false);

        prepare_thread_ = std::thread([this]() {
            std::string error;
            const bool ok = prepare_stream(error);
            if (!ok) {
                prepare_error_ = std::move(error);
            }

            prepare_success_.store(ok);
            prepare_done_.store(true);
        });
    }

    bool wait_for_prepare(std::string& error) {
        int phase = 0;

        while (!prepare_done_.load()) {
            render_loading_screen(phase);
            phase = (phase + 1) % 12;
            SDL_PumpEvents();
            SDL_Delay(16);
        }

        if (prepare_thread_.joinable()) {
            prepare_thread_.join();
        }

        if (!prepare_success_.load()) {
            error = prepare_error_.empty() ? "stream preparation failed" : prepare_error_;
            return false;
        }

        return true;
    }

    bool init_sdl(std::string& error) {
        log_line("player: SDL_Init");
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER) != 0) {
            error = std::string("SDL_Init failed: ") + SDL_GetError();
            return false;
        }

        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

        const AppletOperationMode mode = appletGetOperationMode();
        int width = mode == AppletOperationMode_Console ? 1920 : 1280;
        int height = mode == AppletOperationMode_Console ? 1080 : 720;

        window_ = SDL_CreateWindow("Switch-NewPipe Player", 0, 0, width, height, SDL_WINDOW_SHOWN);
        if (!window_) {
            error = std::string("SDL_CreateWindow failed: ") + SDL_GetError();
            return false;
        }
        SDL_ShowWindow(window_);

        gl_context_ = SDL_GL_CreateContext(window_);
        if (!gl_context_) {
            error = std::string("SDL_GL_CreateContext failed: ") + SDL_GetError();
            return false;
        }

        SDL_GL_MakeCurrent(window_, gl_context_);
        SDL_GL_SetSwapInterval(1);
        SDL_GameControllerEventState(SDL_ENABLE);

        for (int i = 0; i < SDL_NumJoysticks(); i++) {
            if (SDL_IsGameController(i)) {
                auto* controller = SDL_GameControllerOpen(i);
                if (controller) {
                    game_controllers_.push_back(controller);
                    has_game_controller_ = true;
                }
            } else {
                auto* joystick = SDL_JoystickOpen(i);
                if (joystick) {
                    joysticks_.push_back(joystick);
                }
            }
        }

        return true;
    }

    bool init_mpv(std::string& error) {
        std::setlocale(LC_NUMERIC, "C");
        mpv_ = mpv_create();
        if (!mpv_) {
            error = "mpv_create failed";
            return false;
        }

        double speed = kSpeeds[options_.speed];
        mpv_set_option(mpv_, "speed", MPV_FORMAT_DOUBLE, &speed);
        double output_volume = options_.volume * volume_scale_;
        mpv_set_option(mpv_, "volume", MPV_FORMAT_DOUBLE, &output_volume);
        mpv_set_option_string(mpv_, "vo", "libmpv");
        mpv_set_option_string(mpv_, "hwdec", "auto-safe");
        mpv_set_option_string(mpv_, "profile", "sw-fast");
        mpv_set_option_string(mpv_, "osc", "no");
        mpv_set_option_string(mpv_, "terminal", "no");
        mpv_set_option_string(mpv_, "config", "no");
        mpv_set_option_string(mpv_, "keep-open", "yes");
        mpv_set_option_string(mpv_, "force-seekable", "no");
        mpv_set_option_string(mpv_, "ytdl", "no");
        mpv_set_option_string(mpv_, "tls-verify", "no");
        mpv_set_option_string(mpv_, "access-references", "yes");
        if (!active_local_media_path_.empty()) {
            mpv_set_option_string(mpv_, "load-unsafe-playlists", "yes");
            mpv_set_option_string(
                mpv_, "demuxer-lavf-o", "protocol_whitelist=file,http,https,tcp,tls,crypto,data,subfile");
        }
        const bool is_hls = contains_case_insensitive(active_quality_label_, "hls");
        if (is_hls) {
            if (!hls_audio_url_.empty()) {
                // libmpv takes a path list, not the CLI append action. A node
                // array preserves the colon in https:// as part of one URL.
                mpv_node audio{};
                audio.format = MPV_FORMAT_STRING;
                audio.u.string = hls_audio_url_.data();
                mpv_node_list tracks{1, &audio, nullptr};
                mpv_node files{};
                files.format = MPV_FORMAT_NODE_ARRAY;
                files.u.list = &tracks;
                int rc = mpv_set_option(mpv_, "audio-files", MPV_FORMAT_NODE, &files);
                if (rc < 0) {
                    hls_video_url_.clear();
                    hls_audio_url_.clear();
                    logf("player: using HLS master for external audio error=%s", mpv_error_string(rc));
                }
            }
            const std::string hls_bitrate = active_hls_bitrate_ > 0
                ? std::to_string(active_hls_bitrate_)
                : std::string("max");
            mpv_set_option_string(mpv_, "hls-bitrate", hls_bitrate.c_str());
            mpv_set_option_string(mpv_, "load-unsafe-playlists", "yes");
            mpv_set_option_string(
                mpv_, "demuxer-lavf-o",
                "protocol_whitelist=file,http,https,tcp,tls,crypto,data,subfile");
            // The visionOS HLS master offers original + AI-dubbed audio with no
            // DEFAULT; prefer the original language so mpv doesn't pick the dub.
            if (!active_audio_language_.empty()) {
                mpv_set_option_string(mpv_, "alang", active_audio_language_.c_str());
                logf("player: prefer audio language=%s", active_audio_language_.c_str());
            }
        }
        if (use_stream_bridge_) {
            mpv_set_option_string(
                mpv_, "demuxer-lavf-o", "protocol_whitelist=file,http,https,tcp,tls,crypto,data,switchcache");
        }
        // Use Android UA for YouTube CDN to avoid rejection
        const bool is_youtube_stream = contains_case_insensitive(active_url_, "googlevideo.com")
            || contains_case_insensitive(active_url_, "youtube.com");
        mpv_set_option_string(mpv_, "user-agent",
            is_youtube_stream ? kDownloadUserAgent : kUserAgent);
        if (!active_referer_.empty()) {
            mpv_set_option_string(mpv_, "referrer", active_referer_.c_str());
        }
        if (!active_http_header_fields_.empty()) {
            mpv_set_option_string(mpv_, "http-header-fields", active_http_header_fields_.c_str());
        }

        if (use_stream_bridge_ && mpv_stream_cb_add_ro(mpv_, "switchcache", this, &SwitchPlayer::stream_open) < 0) {
            error = "mpv stream callback setup failed";
            return false;
        }

        if (mpv_initialize(mpv_) < 0) {
            error = "mpv_initialize failed";
            return false;
        }

        mpv_request_log_messages(mpv_, "warn");
        mpv_set_wakeup_callback(mpv_, &SwitchPlayer::on_mpv_wakeup, this);

        mpv_opengl_init_params gl_init{};
        gl_init.get_proc_address = &SwitchPlayer::get_proc_address;
        gl_init.get_proc_address_ctx = nullptr;

        int advanced_control = 1;
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_OPENGL)},
            {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init},
            {MPV_RENDER_PARAM_ADVANCED_CONTROL, &advanced_control},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };

        if (mpv_render_context_create(&render_context_, mpv_, params) < 0) {
            error = "mpv_render_context_create failed";
            return false;
        }

        mpv_render_context_set_update_callback(render_context_, &SwitchPlayer::on_render_update, this);
        render_update_pending_.store(true);
        return true;
    }

    void destroy_mpv() {
        if (render_context_) {
            mpv_render_context_set_update_callback(render_context_, nullptr, nullptr);
            mpv_render_context_free(render_context_);
            render_context_ = nullptr;
        }

        if (mpv_) {
            mpv_set_wakeup_callback(mpv_, nullptr, nullptr);
            mpv_destroy(mpv_);
            mpv_ = nullptr;
        }
    }

    bool load_file(std::string& error) {
        const std::string playback_url = use_stream_bridge_ ? std::string(kProtocolPrefix) + "playback"
            : hls_video_url_.empty() ? active_url_ : hls_video_url_;
        if (!hls_video_url_.empty())
            logf("player: HLS selected rendition external_audio=%d", int(!hls_audio_url_.empty()));
        log_startup("loadfile");
        const char* command[] = {"loadfile", playback_url.c_str(), nullptr};
        if (mpv_command(mpv_, command) < 0) {
            error = "mpv loadfile failed";
            return false;
        }

        load_started_at_ = std::chrono::steady_clock::now();
        file_loaded_ = false;
        pending_external_audio_attach_ = !active_external_audio_url_.empty();
        return true;
    }

    void attach_external_audio_if_needed() {
        if (!pending_external_audio_attach_ || audio_attach_attempted_ || audio_cache_fd_ < 0 || !mpv_) {
            return;
        }

        if (!audio_download_done_.load() && audio_downloaded_bytes_.load() < audio_prefetch_min_bytes_) {
            if (!audio_wait_logged_) {
                audio_wait_logged_ = true;
                logf("player: waiting for audio prefetch bytes=%zu need=%zu",
                     audio_downloaded_bytes_.load(),
                     audio_prefetch_min_bytes_);
            }
            return;
        }

        if (audio_download_done_.load() && !audio_download_success_.load()) {
            pending_external_audio_attach_ = false;
            audio_attach_attempted_ = true;
            logf("player: audio prefetch unavailable error=%s", audio_download_error_.c_str());
            show_osd_message(newpipe::tr("player/osd/audio_download_failed"), 2500);
            return;
        }

        pending_external_audio_attach_ = false;
        audio_attach_attempted_ = true;
        if (!first_frame_rendered_) {
            set_loading_status(
                newpipe::tr("player/loading/opening_media_stream"),
                newpipe::tr("player/loading/attaching_audio_track"));
        }
        const char* audio_url = "switchcache://audio";
        logf("player: add external audio url=%s", audio_url);
        const char* audio_command[] = {"audio-add", audio_url, "select", nullptr};
        if (mpv_command_async(mpv_, 0, audio_command) < 0) {
            log_line("player: mpv audio-add failed, continuing video-only");
            show_osd_message(newpipe::tr("player/osd/audio_attach_failed"), 2500);
            return;
        }

        log_line("player: external audio attach queued");
    }

    void maybe_attach_external_audio() {
        if (!pending_external_audio_attach_ || audio_attach_attempted_) {
            return;
        }
        attach_external_audio_if_needed();
    }

    // True when the active video stream (progressive / tokenless UMP direct URL)
    // finished downloading unsuccessfully after already delivering some bytes.
    // A tokenless UMP URL 403s mid-stream once the initial CDN burst is spent
    // (no PoToken on-device); mpv then stalls forever instead of ending, so we
    // watch this to trigger a graceful fallback to the reliable progressive
    // stream (e.g. 360p) even after playback has started.
    bool video_stream_failed_midstream() {
        if (!use_stream_bridge_ || stream_abort_.load()) {
            return false;
        }
        std::lock_guard<std::mutex> lock(stream_mutex_);
        return stream_download_done_ && !stream_download_success_ && streamed_bytes_ > 0;
    }

    bool retry_with_fallback(std::string& error) {
        if (session_.previous) {
            error = "Selected quality failed to load";
            return false;
        }
        if (fallback_attempted_ || fallback_url_.empty()) {
            return false;
        }

        fallback_attempted_ = true;
        logf("player: retry with fallback quality=%s", fallback_quality_label_.c_str());
        if (first_frame_rendered_ && !active_is_live_) {
            request_.resume_seconds = last_time_pos_;
            resume_pending_ = true;
            options_.volume = last_volume_;
            gesture_.cancel();
            next_.hide();
        }
        set_loading_status(
            newpipe::tr("player/loading/stream_720_failed"),
            newpipe::tr("player/loading/fallback_safe_stream"));

        destroy_mpv();
        stop_stream_bridge();
        stop_audio_prefetch();
        if (!active_local_media_path_.empty()) {
            std::remove(active_local_media_path_.c_str());
            active_local_media_path_.clear();
        }
        if (!active_external_audio_local_path_.empty()) {
            std::remove(active_external_audio_local_path_.c_str());
            active_external_audio_local_path_.clear();
        }

        active_url_ = fallback_url_;
        hls_video_url_.clear();
        hls_audio_url_.clear();
        active_referer_ = fallback_referer_;
        active_http_header_fields_ = fallback_http_header_fields_;
        active_quality_label_ = fallback_quality_label_;
        active_hls_bitrate_ = 0;
        active_external_audio_url_ = fallback_external_audio_url_;
        active_use_ump_ = false;
        pending_external_audio_attach_ = false;
        active_is_live_ = false;

        if (!start_stream_bridge_if_needed(error)) {
            return false;
        }
        start_audio_prefetch_if_needed();
        if (!init_mpv(error)) {
            return false;
        }
        if (!load_file(error)) {
            return false;
        }

        first_frame_rendered_ = false;
        file_loaded_ = false;
        terminal_error_.clear();
        mpv_events_pending_.store(true);
        render_update_pending_.store(true);
        return true;
    }

    void loop() {
        bool running = true;
        bool paused = false;
        bool force_redraw = true;
        int loading_phase = 0;

        while (running) {
            SDL_Event event;
            while (running && SDL_PollEvent(&event)) {
                if (chapter_event(event, force_redraw)) continue;
                if (event.type == SDL_QUIT) {
                    running = false;
                } else if (event.type == SDL_CONTROLLERBUTTONUP) {
                    if (event.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_LEFT) release_seek(-1, force_redraw);
                    if (event.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) release_seek(1, force_redraw);
                } else if (!has_game_controller_ && event.type == SDL_JOYBUTTONUP) {
                    if (event.jbutton.button == 12) release_seek(-1, force_redraw);
                    if (event.jbutton.button == 14) release_seek(1, force_redraw);
                } else if (event.type == SDL_CONTROLLERBUTTONDOWN) {
                    handle_controller_button(event.cbutton.button, running, paused, force_redraw);
                } else if (!has_game_controller_ && event.type == SDL_JOYBUTTONDOWN) {
                    handle_joy_button(event.jbutton.button, running, paused, force_redraw);
                } else if (!has_game_controller_ && event.type == SDL_JOYHATMOTION) {
                    if (!(event.jhat.value & (SDL_HAT_LEFT | SDL_HAT_RIGHT)))
                        release_seek(gesture_.direction(), force_redraw);
                    handle_hat(event.jhat.value, running, paused, force_redraw);
                }
            }

            if (!running) break;
            if (mpv_events_pending_.exchange(false) && !drain_mpv_events()) break;

            maybe_attach_external_audio();

            // Once the first frame is up, mpv no longer triggers the initial
            // fallback path. If the video stream then dies mid-download (e.g. a
            // tokenless UMP URL 403ing after the burst), switch to the reliable
            // progressive fallback and restart instead of freezing forever.
            if (first_frame_rendered_ && !fallback_attempted_ && !fallback_url_.empty()
                && video_stream_failed_midstream()) {
                std::string fallback_error;
                log_line("player: mid-stream download failure, falling back to safe stream");
                if (retry_with_fallback(fallback_error)) {
                    loading_phase = 0;
                    force_redraw = true;
                    continue;
                }
                if (!fallback_error.empty()) {
                    terminal_error_ = fallback_error;
                    logf("player: mid-stream fallback failed error=%s", fallback_error.c_str());
                    running = false;
                    continue;
                }
            }

            bool frame_ready = false;
            if (render_context_ && render_update_pending_.exchange(false)) {
                frame_ready = (mpv_render_context_update(render_context_) & MPV_RENDER_UPDATE_FRAME) != 0;
            }

            if (!first_frame_rendered_) {
                if (!file_loaded_ && !fallback_attempted_ && !fallback_url_.empty()
                    && std::chrono::steady_clock::now() - load_started_at_
                        > std::chrono::seconds(!active_is_live_ && active_hls_bitrate_ > 0 ? 12 : 30)) {
                    std::string fallback_error;
                    log_line("player: load timeout before file-loaded, attempting fallback");
                    if (retry_with_fallback(fallback_error)) {
                        loading_phase = 0;
                        continue;
                    }
                    if (!fallback_error.empty()) {
                        terminal_error_ = fallback_error;
                        logf("player: fallback after timeout failed error=%s", fallback_error.c_str());
                        running = false;
                        continue;
                    }
                }

                if (!frame_ready && (session_.previous || session_.restoring)
                    && Clock::now() - load_started_at_ > std::chrono::seconds(30)) {
                    terminal_error_ = "Quality reload timed out";
                    break;
                }
                if (frame_ready) {
                    render_frame();
                    first_frame_rendered_ = true;
                    start_segments(SettingsStore::instance().settings().sponsorblock);
                    if (options_.paused && !flag("pause")) toggle_pause(paused, force_redraw);
                    if (exit_choice_ != ExitChoice::Hidden) pause_for_dialog();
                    if (!options_.caption.empty()) start_captions();
                    log_startup("first-frame");
                    if (!hls_video_url_.empty()) {
                        logf("player: HLS video=%sx%s audio=%s", get_mpv_property_text("width").c_str(),
                             get_mpv_property_text("height").c_str(), get_mpv_property_text("audio-codec-name").c_str());
                    }
                    refresh_osd_snapshot(true);
                    notify_restored_ = session_.restoring;
                    show_osd_message(newpipe::tr("player/osd/playback_ready"), 3500);
                    session_.started();
                    force_redraw = paused;
                    set_loading_status(
                        newpipe::tr("player/loading/playback_started"),
                        active_quality_label_.empty()
                            ? newpipe::tr("player/loading/video_frame_ready")
                            : clamp_text(uppercase_ascii(active_quality_label_), 40));
                    continue;
                }

                render_loading_screen(loading_phase);
                loading_phase = (loading_phase + 1) % 12;
                SDL_Delay(50);
                continue;
            }

            update_playback(running, paused, force_redraw);
            if (!running) break;
            bool should_render = chapter_open_ || (next_.seconds && !next_.presented) || buffering_ || gesture_.scrubbing() || Clock::now() < preview_until_ || force_redraw || frame_ready || paused || osd_pinned_ || is_temporary_osd_visible();
            if (should_render) {
                render_frame();
                force_redraw = paused;
                if (!frame_ready) {
                    SDL_Delay(16);
                }
            } else {
                SDL_Delay(10);
            }
        }
    }

    enum class ExitChoice { Hidden, Continue, Exit };
    ExitChoice exit_choice_ = ExitChoice::Hidden;
    bool resume_on_cancel_ = false;
    NVGcontext* dialog_vg_ = nullptr;
    bool tried_dialog_font_ = false;

    void pause_for_dialog() {
        if (active_is_live_ || !first_frame_rendered_) return;
        int paused = 0;
        if (mpv_get_property(mpv_, "pause", MPV_FORMAT_FLAG, &paused) < 0 || paused) return;
        int pause = 1;
        resume_on_cancel_ = mpv_set_property(mpv_, "pause", MPV_FORMAT_FLAG, &pause) >= 0;
    }

    void handle_controller_button(Uint8 button, bool& running, bool& paused, bool& force_redraw) {
        if (std::chrono::steady_clock::now() < player_input_ready_at_) return;
        // SDL names buttons by position. South is B and east is A on Switch.
        constexpr auto back = SDL_CONTROLLER_BUTTON_A;
        constexpr auto accept = SDL_CONTROLLER_BUTTON_B;
        if (exit_choice_ != ExitChoice::Hidden) {
            force_redraw = true;
            if (button == SDL_CONTROLLER_BUTTON_DPAD_LEFT) exit_choice_ = ExitChoice::Continue;
            if (button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) exit_choice_ = ExitChoice::Exit;
            if (button == accept && exit_choice_ == ExitChoice::Exit) {
                log_line("player: exit confirmed");
                running = false;
            } else if (button == back || button == accept) {
                exit_choice_ = ExitChoice::Hidden;
                if (resume_on_cancel_) {
                    int resume = 0;
                    mpv_set_property(mpv_, "pause", MPV_FORMAT_FLAG, &resume);
                    resume_on_cancel_ = false;
                }
                refresh_osd_snapshot(true);
                log_line("player: exit cancelled");
            }
            return;
        }
        if (chapter_open_) {
            chapter_input(button, force_redraw);
            return;
        }
        if (menu_row_ >= 0) {
            menu_input(button, running, paused);
            force_redraw = true;
            return;
        }
        if (next_.presented && !gesture_.direction() && (button == back || button == accept)) {
            if (button == accept) choose_next(running);
            else {
                next_.cancel();
                session_.next_cancelled = true;
                force_redraw = true;
                show_osd_message(ui("cancelled"));
            }
            return;
        }
        if (button != SDL_CONTROLLER_BUTTON_DPAD_LEFT && button != SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {
            gesture_.cancel();
            preview_until_ = {};
        }
        if (button == back) {
            next_.hide();
            exit_choice_ = ExitChoice::Continue;
            pause_for_dialog();
            force_redraw = true;
            log_line("player: exit dialog opened");
            return;
        }
        if (!first_frame_rendered_) return;
        switch (button) {
            case accept:
                toggle_pause(paused, force_redraw);
                break;
            case SDL_CONTROLLER_BUTTON_Y: // Switch X
                if (!dialog_vg_) return;
                next_.hide();
                draft_ = options_;
                menu_row_ = 0;
                force_redraw = true;
                break;
            case SDL_CONTROLLER_BUTTON_X: // Switch Y
                toggle_osd(force_redraw);
                break;
            case SDL_CONTROLLER_BUTTON_DPAD_UP:
                change_volume(5, force_redraw);
                break;
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
                change_volume(-5, force_redraw);
                break;
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
            case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
                if (active_is_live_ || !is_media_seekable() || last_duration_ <= 1) {
                    show_osd_message(newpipe::tr(active_is_live_ ? "player/osd/seek_live" : "player/osd/seek_unavailable"));
                } else {
                    next_.hide();
                    gesture_.begin(button == SDL_CONTROLLER_BUTTON_DPAD_LEFT ? -1 : 1, last_time_pos_, Clock::now());
                }
                break;
            case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
                seek_relative(-kLongSeekSeconds, force_redraw);
                break;
            case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
                seek_relative(kLongSeekSeconds, force_redraw);
                break;
            default:
                break;
        }
    }

    void handle_joy_button(Uint8 button, bool& running, bool& paused, bool& force_redraw) {
        // Preserve the existing SDL joystick layout and route all input through the modal.
        static constexpr SDL_GameControllerButton buttons[] = {
            SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B,
            SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_Y,
            SDL_CONTROLLER_BUTTON_INVALID, SDL_CONTROLLER_BUTTON_INVALID,
            SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,
            SDL_CONTROLLER_BUTTON_INVALID, SDL_CONTROLLER_BUTTON_INVALID,
            SDL_CONTROLLER_BUTTON_INVALID, SDL_CONTROLLER_BUTTON_INVALID,
            SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_UP,
            SDL_CONTROLLER_BUTTON_DPAD_RIGHT, SDL_CONTROLLER_BUTTON_DPAD_DOWN,
        };
        if (button < std::size(buttons) && buttons[button] != SDL_CONTROLLER_BUTTON_INVALID)
            handle_controller_button(buttons[button], running, paused, force_redraw);
    }

    void handle_hat(Uint8 value, bool& running, bool& paused, bool& force_redraw) {
        if (value & SDL_HAT_LEFT) handle_joy_button(12, running, paused, force_redraw);
        else if (value & SDL_HAT_RIGHT) handle_joy_button(14, running, paused, force_redraw);
        else if (value & SDL_HAT_UP) handle_joy_button(13, running, paused, force_redraw);
        else if (value & SDL_HAT_DOWN) handle_joy_button(15, running, paused, force_redraw);
    }

    void toggle_pause(bool& paused, bool& force_redraw) {
        if (!mpv_) {
            return;
        }

        const char* command[] = {"cycle", "pause", nullptr};
        mpv_command(mpv_, command);
        paused = flag("pause");
        options_.paused = paused;
        last_pause_state_ = paused;
        show_osd_message(
            paused ? newpipe::tr("player/status/paused")
                   : newpipe::tr("player/status/playing"),
            3000);
        refresh_osd_snapshot(true);
        logf("player: pause toggled paused=%d", paused ? 1 : 0);
        force_redraw = true;
    }

    void change_volume(int delta, bool& force_redraw) {
        if (!mpv_) {
            return;
        }

        const double requested = clamp_double(last_volume_ + delta, 0.0, 130.0);
        double adjusted = requested * volume_scale_;
        if (mpv_set_property(mpv_, "volume", MPV_FORMAT_DOUBLE, &adjusted) < 0) return;
        last_volume_ = requested;
        show_osd_message(
            newpipe::tr("player/osd/volume", static_cast<int>(std::lround(last_volume_))),
            2200);
        refresh_osd_snapshot(true);
        logf("player: volume delta=%d", delta);
        force_redraw = true;
    }

    // Fraction of the stream sitting in the cache files. Returns nothing when the
    // amount cannot be established, which keeps callers from guessing.
    std::optional<double> buffered_ratio() const {
        if (!use_stream_bridge_) {
            return std::nullopt;
        }

        size_t downloaded = 0;
        bool done = false;
        bool success = false;
        {
            std::lock_guard<std::mutex> lock(stream_mutex_);
            downloaded = streamed_bytes_;
            done = stream_download_done_;
            success = stream_download_success_;
        }

        double ratio = 1.0;
        if (!(done && success)) {
            if (stream_total_bytes_ == 0) {
                return std::nullopt;
            }
            ratio = static_cast<double>(downloaded) / static_cast<double>(stream_total_bytes_);
        }

        // A split audio track is downloaded on its own thread and can lag behind the
        // video, and a seek has to land inside both caches.
        if (!active_external_audio_url_.empty()) {
            if (audio_download_done_.load() && audio_download_success_.load()) {
                // fully cached, video ratio decides
            } else if (audio_total_bytes_ == 0) {
                return std::nullopt;
            } else {
                ratio = std::min(
                    ratio,
                    static_cast<double>(audio_downloaded_bytes_.load())
                        / static_cast<double>(audio_total_bytes_));
            }
        }

        return clamp_double(ratio, 0.0, 1.0);
    }

    // Last position a seek can currently reach, in seconds. Bytes are mapped onto
    // time linearly, which is only an approximation for a variable bitrate track but
    // errs on the conservative side often enough to be a useful guard. Returns
    // nothing when the whole stream is cached or the limit cannot be computed, in
    // which case seeking is left entirely to mpv.
    std::optional<double> buffered_seek_limit_seconds() const {
        if (last_duration_ <= 1.0) {
            return std::nullopt;
        }

        const auto ratio = buffered_ratio();
        if (!ratio.has_value() || *ratio >= 0.999) {
            return std::nullopt;
        }

        return last_duration_ * *ratio;
    }

    bool is_media_seekable() const {
        if (!mpv_) {
            return false;
        }

        int flag = 0;
        if (mpv_get_property(mpv_, "seekable", MPV_FORMAT_FLAG, &flag) < 0) {
            // Property not readable yet: let mpv reject the command itself instead of
            // refusing the input here.
            return true;
        }
        return flag != 0;
    }

    bool seek_relative(double delta_seconds, bool& force_redraw) {
        if (!mpv_ || !first_frame_rendered_.load()) {
            return false;
        }

        force_redraw = true;
        if (active_is_live_) {
            show_osd_message(newpipe::tr("player/osd/seek_live"), 2000);
            return false;
        }

        refresh_osd_snapshot(true);
        if (last_duration_ <= 1.0 || !is_media_seekable()) {
            show_osd_message(newpipe::tr("player/osd/seek_unavailable"), 2000);
            return false;
        }

        // Stop just short of the end so a forward seek cannot run into EOF.
        double target = clamp_double(
            last_time_pos_ + delta_seconds, 0.0, std::max(0.0, last_duration_ - 1.0));

        bool limited = false;
        if (const auto limit = buffered_seek_limit_seconds()) {
            // Stay a couple of seconds inside the buffered edge: the demuxer reads
            // ahead of the position it seeks to.
            const double safe_limit = std::max(0.0, *limit - 2.0);
            if (target > safe_limit) {
                target = safe_limit;
                limited = true;
            }

            if (delta_seconds > 0.0 && target <= last_time_pos_ + 0.5) {
                show_osd_message(
                    newpipe::tr("player/osd/seek_buffer_limit", format_playback_time(*limit)), 2500);
                logf("player: seek refused, buffered up to %.1fs pos=%.1fs", *limit, last_time_pos_);
                return false;
            }
        }

        if (delta_seconds > 0 && target <= last_time_pos_) {
            show_osd_message(newpipe::tr("player/osd/seek_unavailable"), 2000);
            return false;
        }
        char target_text[32];
        std::snprintf(target_text, sizeof(target_text), "%.3f", target);
        const char* command[] = {"seek", target_text, "absolute", nullptr};
        // Async: a seek on the cache bridge can block on file IO, and this runs on
        // the render thread.
        if (mpv_command_async(mpv_, 0, command) < 0) {
            show_osd_message(newpipe::tr("player/osd/seek_unavailable"), 2000);
            return false;
        }

        next_.hide();
        completed_ = false;
        defer_save_ = false;
        last_time_pos_ = target;
        osd_time_hold_until_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(600);
        show_osd_message(
            newpipe::tr(
                "player/osd/seek",
                format_playback_time(target),
                format_playback_time(last_duration_)),
            2500);
        logf("player: seek delta=%.1f target=%.3f limited=%d",
             delta_seconds,
             target,
             limited ? 1 : 0);
        return true;
    }

    void init_dialog_font() {
        tried_dialog_font_ = true;
        dialog_vg_ = nvgCreateGLES2(NVG_ANTIALIAS);
        if (!dialog_vg_) return;
        auto font = [&](const char* name, PlSharedFontType type) {
            PlFontData data{};
            if (R_FAILED(plGetSharedFontByType(&data, type))) return -1;
            return nvgCreateFontMem(dialog_vg_, name, static_cast<unsigned char*>(data.address), data.size, 0);
        };
        int base = font("dialog", PlSharedFontType_Standard);
        int ko = font("ko", PlSharedFontType_KO);
        logf("player: dialog fonts standard=%d ko=%d", base, ko);
        const auto title = newpipe::tr("player/exit/title");
        if (base < 0 || (ko < 0 && title.size() != SDL_utf8strlen(title.c_str()))) {
            nvgDeleteGLES2(dialog_vg_);
            dialog_vg_ = nullptr;
        } else if (ko >= 0) {
            nvgAddFallbackFontId(dialog_vg_, base, ko);
        }
    }

    void render_exit_dialog(int width, int height) {
        // mpv may leave an intermediate framebuffer or a different viewport bound.
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, width, height);
        if (!tried_dialog_font_) init_dialog_font();
        bool exiting = exit_choice_ == ExitChoice::Exit;
        auto* vg = dialog_vg_;
        if (!vg) {
            // Still allow a safe choice when system fonts are unavailable.
            auto line = [&](int y, const std::string& text) {
                draw_text_line((width - measure_text_width(text, 4)) / 2, y, 4, height, text, 1, 1, 1);
            };
            fill_rect(width/2-300, height/2-100, 600, 200, height, 0.08f, 0.09f, 0.11f);
            line(height/2-60, "EXIT PLAYER?");
            line(height/2+20, exiting ? "CONTINUE    (EXIT)" : "(CONTINUE)    EXIT");
            return;
        }
        nvgBeginFrame(vg, 1280, 720, height / 720.f);
        auto box = [&](float x, float y, float w, float h, float radius, NVGcolor color) {
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x, y, w, h, radius);
            nvgFillColor(vg, color);
            nvgFill(vg);
        };
        auto label = [&](float x, float y, float size, const std::string& text, NVGcolor color) {
            nvgFontFace(vg, "dialog");
            nvgFontSize(vg, size);
            nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
            nvgFillColor(vg, color);
            nvgText(vg, x, y, text.c_str(), nullptr);
        };
        box(0, 0, 1280, 720, 0, nvgRGBA(0, 0, 0, 155));
        box(340, 224, 600, 272, 24, nvgRGB(28, 32, 40));
        const auto white = nvgRGB(250, 251, 255);
        label(640, 296, 36, newpipe::tr("player/exit/title"), white);
        auto button = [&](int x, bool focused, const std::string& text) {
            box(x, 354, 250, 74, 14, focused ? white : nvgRGB(51, 56, 67));
            label(x + 125, 390, 28, text, focused ? nvgRGB(18, 22, 29) : white);
        };
        button(380, !exiting, newpipe::tr("player/exit/continue"));
        button(650, exiting, newpipe::tr("player/exit/confirm"));
        label(640, 461, 20, newpipe::tr("player/exit/hint"), nvgRGB(192, 199, 211));
        nvgEndFrame(vg);
    }

    void render_loading_screen(int phase) {
        int width = 1280;
        int height = 720;
        SDL_GL_GetDrawableSize(window_, &width, &height);

        glViewport(0, 0, width, height);
        glClearColor(0.02f, 0.02f, 0.02f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        if (!tried_dialog_font_) init_dialog_font();
        if (dialog_vg_) {
            if (exit_choice_ == ExitChoice::Hidden) {
                auto [title, detail] = get_loading_status();
                PlayerOverlay p(dialog_vg_, height);
                p.spinner(640, 304, SDL_GetTicks() * .006f);
                p.text(640, 397, 32, title, p.white, 1050, NVG_ALIGN_CENTER);
                p.text(640, 446, 22, detail, p.soft, 1060, NVG_ALIGN_CENTER);
            } else render_exit_dialog(width, height);
            SDL_GL_SwapWindow(window_);
            return;
        }
        const int panel_w = width * 2 / 3;
        const int panel_h = height / 3;
        const int panel_x = (width - panel_w) / 2;
        const int panel_y = (height - panel_h) / 2;
        fill_rect(panel_x, panel_y, panel_w, panel_h, height, 0.10f, 0.10f, 0.10f);

        const int cx = width / 2;
        const int cy = height / 2 - height / 20;
        const int radius = std::min(width, height) / 12;
        const int dot_size = std::max(14, std::min(width, height) / 32);

        for (int i = 0; i < 12; i++) {
            const float angle = (static_cast<float>(i) / 12.0f) * 2.0f * kPi;
            const int x = static_cast<int>(std::round(cx + std::cos(angle) * radius)) - dot_size / 2;
            const int y = static_cast<int>(std::round(cy + std::sin(angle) * radius)) - dot_size / 2;
            const int active = (phase + 12 - i) % 12;
            const float shade = active == 0 ? 1.0f : std::max(0.25f, 0.88f - static_cast<float>(active) * 0.08f);
            fill_rect(x, y, dot_size, dot_size, height, shade, shade, shade);
        }

        const auto [title, detail] = get_loading_status();
        const int title_scale = std::max(3, height / 240);
        const int detail_scale = std::max(2, height / 320);
        const int title_y = cy + radius + dot_size + height / 30;
        const int detail_y = title_y + title_scale * 9;

        if (!title.empty()) {
            draw_text_line(
                (width - measure_text_width(title, title_scale)) / 2,
                title_y,
                title_scale,
                height,
                title,
                0.92f,
                0.92f,
                0.92f);
        }

        if (!detail.empty()) {
            draw_text_line(
                (width - measure_text_width(detail, detail_scale)) / 2,
                detail_y,
                detail_scale,
                height,
                detail,
                0.65f,
                0.65f,
                0.65f);
        }

        if (exit_choice_ != ExitChoice::Hidden) render_exit_dialog(width, height);
        SDL_GL_SwapWindow(window_);
        glFinish();
    }

    bool drain_mpv_events() {
        while (true) {
            mpv_event* event = mpv_wait_event(mpv_, 0);
            if (!event || event->event_id == MPV_EVENT_NONE) {
                return true;
            }

            if (event->event_id == MPV_EVENT_LOG_MESSAGE) {
                const auto* message = static_cast<mpv_event_log_message*>(event->data);
                if (message && message->prefix && message->level && message->text) {
                    // Cache probes outside the downloaded range can produce
                    // thousands of identical errors. Avoid flushing each to SD.
                    if (std::string_view(message->prefix) == "stream_callback"
                        && std::string_view(message->text).find("Seek failed") != std::string_view::npos
                        && ++seek_errors_ > 1) continue;
                    if (std::string_view(message->prefix) == "overflow"
                        && ++log_overflows_ > 1) continue;
                    std::string text = message->text;
                    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
                        text.pop_back();
                    }
                    logf("player: mpv [%s] %s: %s",
                         message->level,
                         message->prefix,
                         text.c_str());
                }
                continue;
            }

            if (event->event_id == MPV_EVENT_START_FILE) {
                set_loading_status(
                    newpipe::tr("player/loading/opening_media_stream"),
                    use_stream_bridge_ ? newpipe::tr("player/loading/reading_stream_buffer")
                                       : newpipe::tr("player/loading/contacting_video_cdn"));
                continue;
            }

            if (event->event_id == MPV_EVENT_FILE_LOADED) {
                file_loaded_ = true;
                log_startup("file-loaded");
                maybe_attach_external_audio();
                log_line("player: mpv file-loaded event");
                std::string detail = active_quality_label_.empty()
                    ? newpipe::tr("player/loading/buffering_first_frame")
                    : active_is_live_ ? active_quality_label_ + " " + newpipe::tr("player/status/live")
                                      : active_quality_label_;
                set_loading_status(newpipe::tr("player/loading/buffering_first_frame"), detail);
                continue;
            }

            if (event->event_id == MPV_EVENT_AUDIO_RECONFIG) {
                log_line("player: mpv audio-reconfig event");
                continue;
            }

            if (event->event_id == MPV_EVENT_END_FILE) {
                const auto* end_file = static_cast<mpv_event_end_file*>(event->data);
                std::string reason = end_file ? end_reason_to_string(end_file->reason) : "unknown";
                logf("player: mpv end-file reason=%s", reason.c_str());
                if (end_file && end_file->reason == MPV_END_FILE_REASON_REDIRECT) {
                    set_loading_status(
                        newpipe::tr("player/loading/opening_media_stream"),
                        newpipe::tr("player/loading/following_playlist_redirect"));
                    continue;
                }
                if (end_file && end_file->reason == MPV_END_FILE_REASON_EOF && !active_is_live_) {
                    if (!first_frame_rendered_ && (session_.previous || session_.restoring)) {
                        terminal_error_ = "Quality reload ended before first frame";
                        return false;
                    }
                    completed_ = true;
                    if (!chapter_open_ && !gesture_.direction() && Clock::now() >= preview_until_
                        && !seeking_ && !last_pause_state_ && !next_.cancelled && request_.play_next && exit_choice_ == ExitChoice::Hidden && menu_row_ < 0)
                        request_.play_next();
                }
                if (end_file && end_file->reason == MPV_END_FILE_REASON_ERROR) {
                    if (!first_frame_rendered_) {
                        std::string fallback_error;
                        if (retry_with_fallback(fallback_error)) {
                            continue;
                        }
                        if (!fallback_error.empty()) {
                            logf("player: fallback failed error=%s", fallback_error.c_str());
                        }
                    }
                    terminal_error_ = end_file->error != 0
                        ? std::string("mpv load failed: ") + mpv_error_string(end_file->error)
                        : "mpv load failed";
                }
                return false;
            }

            if (event->event_id == MPV_EVENT_SHUTDOWN) {
                if (terminal_error_.empty()) {
                    terminal_error_ = "mpv shutdown";
                }
                log_line("player: mpv shutdown");
                return false;
            }
        }
    }

    void render_frame() {
        int width = 1280;
        int height = 720;
        SDL_GL_GetDrawableSize(window_, &width, &height);

        glViewport(0, 0, width, height);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        mpv_opengl_fbo fbo{};
        fbo.fbo = 0;
        fbo.w = width;
        fbo.h = height;
        fbo.internal_format = 0;

        int flip_y = 1;
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
            {MPV_RENDER_PARAM_FLIP_Y, &flip_y},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };

        mpv_render_context_render(render_context_, params);
        if (exit_choice_ == ExitChoice::Hidden) render_playback_osd(width, height);
        else render_exit_dialog(width, height);
        SDL_GL_SwapWindow(window_);
        mpv_render_context_report_swap(render_context_);
    }

    void cleanup() {
        stop_segments();
        cancel_caption_.store(true);
        stop_stream_bridge();
        stop_audio_prefetch();
        destroy_mpv();

        if (caption_thread_.joinable()) caption_thread_.join();
        if (gl_context_) {
            preview_.shutdown(dialog_vg_);
            if (dialog_vg_) nvgDeleteGLES2(dialog_vg_);
            SDL_GL_MakeCurrent(window_, nullptr);
            SDL_GL_DeleteContext(gl_context_);
            gl_context_ = nullptr;
        }

        if (window_) {
            SDL_DestroyWindow(window_);
            window_ = nullptr;
        }

        if (prepare_thread_.joinable()) {
            prepare_thread_.join();
        }
        if (!active_local_media_path_.empty()) {
            std::remove(active_local_media_path_.c_str());
            active_local_media_path_.clear();
        }
        if (!active_external_audio_local_path_.empty()) {
            std::remove(active_external_audio_local_path_.c_str());
            active_external_audio_local_path_.clear();
        }

        for (auto* controller : game_controllers_) {
            SDL_GameControllerClose(controller);
        }
        game_controllers_.clear();

        for (auto* joystick : joysticks_) {
            SDL_JoystickClose(joystick);
        }
        joysticks_.clear();

        SDL_Quit();
        appletSetMediaPlaybackState(false);
    }

    PlaybackRequest request_;
    QualitySwitch& session_;
    PlayerOptions& options_;
    SDL_Window* window_ = nullptr;
    SDL_GLContext gl_context_ = nullptr;
    mpv_handle* mpv_ = nullptr;
    mpv_render_context* render_context_ = nullptr;
    std::atomic<bool> mpv_events_pending_{false};
    std::atomic<bool> render_update_pending_{false};
    std::string terminal_error_;
    std::thread prepare_thread_;
    std::atomic<bool> prepare_done_{false};
    std::atomic<bool> prepare_success_{false};
    std::string prepare_error_;
    std::string active_url_;
    std::string active_referer_;
    std::string active_http_header_fields_;
    std::string active_quality_label_;
    std::string active_audio_language_;
    int active_hls_bitrate_ = 0;
    std::string hls_video_url_;
    std::string hls_audio_url_;
    std::string active_external_audio_url_;
    std::string active_external_audio_local_path_;
    bool pending_external_audio_attach_ = false;
    std::thread audio_download_thread_;
    std::atomic<bool> audio_download_done_{false};
    std::atomic<bool> audio_download_success_{false};
    std::atomic<bool> audio_download_abort_{false};
    std::atomic<size_t> audio_downloaded_bytes_{0};
    std::string audio_download_error_;
    size_t audio_prefetch_min_bytes_ = 0;
    bool audio_attach_attempted_ = false;
    bool audio_wait_logged_ = false;
    std::string fallback_url_;
    std::string fallback_referer_;
    std::string fallback_http_header_fields_;
    std::string fallback_quality_label_;
    std::string fallback_external_audio_url_;
    bool active_use_ump_ = false;
    bool active_is_live_ = false;
    bool fallback_attempted_ = false;
    bool use_stream_bridge_ = false;
    bool file_loaded_ = false;
    // Read from the mpv render/event thread and the SDL input path, so keep it atomic.
    std::atomic<bool> first_frame_rendered_{false};
    bool osd_pinned_ = false;
    std::thread stream_download_thread_;
    std::string stream_cache_path_;
    std::string audio_cache_path_;
    std::string active_local_media_path_;
    int stream_cache_fd_ = -1;
    int audio_cache_fd_ = -1;
    mutable std::mutex stream_mutex_;
    mutable std::mutex audio_mutex_;
    std::condition_variable stream_cv_;
    std::condition_variable audio_cv_;
    size_t streamed_bytes_ = 0;
    // Total byte size of each cached track when the URL advertises it, used to map
    // downloaded bytes onto playable seconds for the seek guard and the OSD buffer
    // bar. Never handed to mpv, see stream_open.
    uint64_t stream_total_bytes_ = 0;
    uint64_t audio_total_bytes_ = 0;
    bool stream_download_done_ = false;
    bool stream_download_success_ = false;
    std::string stream_download_error_;
    std::atomic<bool> stream_abort_{false};
    std::vector<SDL_GameController*> game_controllers_;
    std::vector<SDL_Joystick*> joysticks_;
    bool has_game_controller_ = false;
    mutable std::mutex status_mutex_;
    std::string loading_title_;
    std::string loading_detail_;
    std::chrono::steady_clock::time_point last_progress_update_{};
    const std::chrono::steady_clock::time_point startup_begin_ = std::chrono::steady_clock::now();
    size_t seek_errors_ = 0;
    size_t log_overflows_ = 0;
    std::chrono::steady_clock::time_point load_started_at_{};
    std::chrono::steady_clock::time_point osd_visible_until_{};
    std::chrono::steady_clock::time_point last_osd_refresh_{};
    // While a seek is in flight mpv keeps reporting the old time-pos for a moment,
    // so hold the OSD on the requested position instead of letting it snap back.
    std::chrono::steady_clock::time_point osd_time_hold_until_{};
    std::chrono::steady_clock::time_point player_input_ready_at_{};
    std::string osd_title_ = request_.title;
    std::string osd_message_;
    double last_time_pos_ = 0.0;
    double last_duration_ = 0.0;
    double volume_scale_ = 1.0;
    double last_volume_ = 100.0;
    bool last_pause_state_ = false;
};

}  // namespace

bool run_switch_player(const PlaybackRequest& request, std::string& error) {
    QualitySwitch session;
    auto& options = session.options;
    options.quality = SettingsStore::instance().settings().playback_quality;
    PlaybackRequest current = request;
    for (;;) {
        options.restart = false;
        SwitchPlayer player(current, session);
        if (!player.run(error)) {
            if (!session.rollback()) return false;
            log_line("player: quality change failed, restoring previous settings");
            error.clear();
        } else if (!options.restart) {
            return true;
        }
        current.resume_seconds = options.position;
    }
}

}  // namespace newpipe
