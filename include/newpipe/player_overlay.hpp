#pragma once

#include <algorithm>
#include <cmath>
#include <string>
#include <nanovg.h>

namespace newpipe {

// Design coordinates stay the same in handheld and docked mode.
struct PlayerOverlay {
    NVGcontext* vg;
    const NVGcolor white = nvgRGB(250, 251, 255);
    const NVGcolor soft = nvgRGB(204, 213, 226);
    const NVGcolor accent = nvgRGB(255, 81, 98);
    const NVGcolor dark = nvgRGB(22, 26, 34);

    PlayerOverlay(NVGcontext* context, int height) : vg(context) {
        nvgBeginFrame(vg, 1280, 720, height / 720.f);
        nvgFontFace(vg, "dialog");
    }
    ~PlayerOverlay() { nvgEndFrame(vg); }

    void box(float x, float y, float w, float h, float r, NVGcolor color) {
        if (w <= 0 || h <= 0) return;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, w, h, r);
        nvgFillColor(vg, color);
        nvgFill(vg);
    }

    void shade(float y, float height, bool reverse) {
        auto a = nvgRGBA(4, 7, 14, 235), b = nvgRGBA(4, 7, 14, 0);
        if (reverse) std::swap(a, b);
        nvgBeginPath(vg);
        nvgRect(vg, 0, y, 1280, height);
        nvgFillPaint(vg, nvgLinearGradient(vg, 0, y, 0, y + height, a, b));
        nvgFill(vg);
    }

    void text(float x, float y, float size, std::string value, NVGcolor color,
              float max_width, int align = NVG_ALIGN_LEFT) {
        nvgFontSize(vg, size);
        nvgTextAlign(vg, align | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, color);
        if (nvgTextBounds(vg, 0, 0, value.c_str(), nullptr, nullptr) > max_width) {
            NVGtextRow row{};
            if (nvgTextBreakLines(vg, value.c_str(), nullptr, max_width - size, &row, 1))
                value = std::string(row.start, row.end) + "…";
        }
        nvgText(vg, x, y, value.c_str(), nullptr);
    }

    void spinner(float x, float y, float angle) {
        box(x - 42, y - 42, 84, 84, 42, nvgRGBA(8, 12, 19, 205));
        nvgBeginPath(vg);
        nvgArc(vg, x, y, 25, angle, angle + 4.9f, NVG_CW);
        nvgStrokeWidth(vg, 5);
        nvgStrokeColor(vg, white);
        nvgLineCap(vg, NVG_ROUND);
        nvgStroke(vg);
    }

    void playback_icon(bool paused) {
        box(50, 562, 48, 48, 24, white);
        if (paused) {
            box(66, 576, 6, 20, 2, dark);
            box(76, 576, 6, 20, 2, dark);
        } else {
            nvgBeginPath(vg);
            nvgMoveTo(vg, 68, 575);
            nvgLineTo(vg, 85, 586);
            nvgLineTo(vg, 68, 597);
            nvgClosePath(vg);
            nvgFillColor(vg, dark);
            nvgFill(vg);
        }
    }
};

}  // namespace newpipe
