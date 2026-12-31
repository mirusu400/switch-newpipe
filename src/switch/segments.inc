// Included in SwitchPlayer. Only the render thread touches the active lists.
// Pending lists are published exactly once by the cancellable metadata worker.
std::thread segment_worker_;
std::atomic<bool> stop_segment_worker_{false}, sponsors_ready_{false}, chapters_ready_{false};
std::vector<Chapter> chapters_, pending_chapters_;
std::vector<SponsorRange> sponsors_, pending_sponsors_;
bool chapter_open_ = false, chapter_loading_ = false, zr_down_ = false;
int chapter_index_ = 0;
static constexpr int chapter_rows_ = 7;

void start_segments(bool sponsorblock) {
    if (active_is_live_ || segment_worker_.joinable()) return;
    auto video = YouTubeResolver::extract_video_id(request_.url);
    if (!video) video = YouTubeResolver::extract_video_id(request_.referer);
    if (!video || video->size() != 11 ||
        video->find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")
            != std::string::npos) return;
    chapter_loading_ = true;
    segment_worker_ = std::thread([this, id = *video, sponsorblock] {
        auto* curl = curl_easy_init();
        if (curl && sponsorblock) {
            PlayerAsset asset{512 * 1024, {}};
            if (asset.fetch(curl, sponsor_lookup_url(id), stop_segment_worker_)) {
                pending_sponsors_ = parse_sponsors(std::string(asset.bytes.begin(), asset.bytes.end()), id);
                sponsors_ready_ = true;
            }
        }
        if (curl && !stop_segment_worker_) {
            PlayerAsset asset{2 * 1024 * 1024, {}};
            const std::string body = R"({"context":{"client":{"clientName":"WEB","clientVersion":"2.20250403.01.00","platform":"DESKTOP"}},"videoId":")" + id + "\"}";
            if (asset.fetch(curl, "https://www.youtube.com/youtubei/v1/next?prettyPrint=false&fields=playerOverlays",
                            stop_segment_worker_, body)) {
                pending_chapters_ = parse_chapters(std::string(asset.bytes.begin(), asset.bytes.end()));
            }
        }
        if (curl) curl_easy_cleanup(curl);
        chapters_ready_ = true;
    });
}

void stop_segments() {
    stop_segment_worker_ = true;
    if (segment_worker_.joinable()) segment_worker_.join();
}

void update_segments(bool paused, bool& redraw) {
    if (chapters_ready_.exchange(false)) {
        chapter_loading_ = false;
        chapters_ = std::move(pending_chapters_);
        chapter_index_ = std::max(0, current_chapter(chapters_, last_time_pos_));
        redraw = true;
    }
    if (sponsors_ready_.exchange(false)) {
        sponsors_ = std::move(pending_sponsors_);
        redraw = true;
    }
    if (paused || active_is_live_ || chapter_open_ || menu_row_ >= 0 ||
        exit_choice_ != ExitChoice::Hidden || resume_pending_ || seeking_ || buffering_ ||
        gesture_.direction() || Clock::now() < osd_time_hold_until_ || Clock::now() < preview_until_) return;
    for (auto& range : sponsors_) {
        if (range.start > last_time_pos_) break;
        if (last_time_pos_ >= range.end - 0.5) continue;
        const auto limit = buffered_seek_limit_seconds();
        if (!segment_reachable(range.end, last_duration_, limit.value_or(-1)) || !is_media_seekable()) break;
        // Attempt a range once. A keyframe seek may land back inside it.
        const double end = range.end;
        range.end = range.start;
        if (seek_relative(end - last_time_pos_, redraw)) show_osd_message(ui("sponsor_skipped"));
        break;
    }
}

bool chapter_event(const SDL_Event& event, bool& redraw) {
    if (event.type == SDL_CONTROLLERAXISMOTION && event.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
        if (event.caxis.value < 8000) zr_down_ = false;
        if (event.caxis.value < 16000 || zr_down_) return true;
        zr_down_ = true;
    } else if (has_game_controller_ || event.type != SDL_JOYBUTTONDOWN || event.jbutton.button != 9) {
        return false;
    }
    if (!first_frame_rendered_ || Clock::now() < player_input_ready_at_ ||
        exit_choice_ != ExitChoice::Hidden || menu_row_ >= 0) return true;
    redraw = true;
    if (active_is_live_ || !dialog_vg_) {
        show_osd_message(ui("chapters_empty"));
        return true;
    }
    next_.hide();
    gesture_.cancel();
    preview_until_ = {};
    chapter_index_ = std::max(0, current_chapter(chapters_, last_time_pos_));
    chapter_open_ = !chapter_open_;
    return true;
}

void chapter_input(Uint8 button, bool& redraw) {
    redraw = true;
    if (button == SDL_CONTROLLER_BUTTON_A) {
        chapter_open_ = false;
        return;
    }
    if (chapters_.empty()) return;
    int step = 0;
    if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) step = 1;
    if (button == SDL_CONTROLLER_BUTTON_DPAD_UP) step = -1;
    if (button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) step = chapter_rows_;
    if (button == SDL_CONTROLLER_BUTTON_DPAD_LEFT) step = -chapter_rows_;
    chapter_index_ = std::clamp(chapter_index_ + step, 0, static_cast<int>(chapters_.size()) - 1);
    if (button != SDL_CONTROLLER_BUTTON_B) return;
    chapter_open_ = false;
    const double target = chapters_[chapter_index_].start;
    const auto limit = buffered_seek_limit_seconds();
    if (!segment_reachable(target, last_duration_, limit.value_or(-1))) {
        if (limit) show_osd_message(newpipe::tr("player/osd/seek_buffer_limit", format_playback_time(*limit)));
        else show_osd_message(newpipe::tr("player/osd/seek_unavailable"));
        return;
    }
    refresh_osd_snapshot(true);
    seek_relative(target - last_time_pos_, redraw);
}

void draw_chapters(PlayerOverlay& p) {
    p.box(0, 0, 1280, 720, 0, nvgRGBA(0, 0, 0, 80));
    p.box(624, 52, 620, 616, 22, p.dark);
    p.text(658, 107, 34, ui("chapters"), p.white, 400);
    if (chapters_.empty()) {
        p.text(658, 337, 24, ui(chapter_loading_ ? "chapters_loading" : "chapters_empty"), p.soft, 550);
        return;
    }
    p.text(1208, 107, 22, std::to_string(chapter_index_ + 1) + " / " + std::to_string(chapters_.size()),
           p.soft, 145, NVG_ALIGN_RIGHT);
    const int count = static_cast<int>(chapters_.size());
    const int first = std::clamp(chapter_index_ - chapter_rows_ / 2, 0, std::max(0, count - chapter_rows_));
    for (int i = first; i < std::min(count, first + chapter_rows_); ++i) {
        const auto& chapter = chapters_[i];
        const float y = 180 + 63 * (i - first);
        if (i == chapter_index_) p.box(642, y - 28, 584, 56, 12, nvgRGBA(71, 80, 99, 255));
        p.text(658, y, 22, format_playback_time(chapter.start), p.soft, 108);
        p.text(776, y, 23, chapter.title, p.white, 430);
    }
    p.text(658, 620, 20, ui("chapters_hint"), p.soft, 550);
}

void draw_segment_marks(PlayerOverlay& p, double duration, double position) {
    if (active_is_live_ || duration <= 1) return;
    for (const auto& range : sponsors_) {
        if (range.end <= range.start || range.end > duration) continue;
        p.box(52 + 1176 * range.start / duration, 628, 1176 * (range.end - range.start) / duration,
              7, 1, nvgRGB(78, 218, 131));
    }
    for (const auto& chapter : chapters_) {
        if (chapter.start <= 0 || chapter.start >= duration) continue;
        p.box(50 + 1176 * chapter.start / duration, 625, 4, 13, 1, p.dark);
    }
    const int index = current_chapter(chapters_, position);
    if (index >= 0 && !gesture_.scrubbing() && Clock::now() >= preview_until_)
        p.text(640, 586, 22, chapters_[index].title, p.white, 362, NVG_ALIGN_CENTER);
}
