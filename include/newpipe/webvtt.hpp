#pragma once

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace newpipe {

// YouTube WebVTT cues for the plain-text overlay. Ignore positioning and
// styling. No network, filesystem or renderer dependencies.
class WebVtt {
public:
    bool parse(std::string_view body) {
        cues_.clear();
        if (body.size() > 4 * 1024 * 1024 || body.find('\0') != body.npos) return false;
        if (body.substr(0, 3) == "\xef\xbb\xbf") body.remove_prefix(3);
        const auto header = next_line(body);
        if (header.substr(0, header.find_first_of(" \t")) != "WEBVTT") return false;
        while (!body.empty()) {
            auto line = next_line(body);
            if (line.empty()) continue;
            if (line.substr(0, line.find_first_of(" \t")) == "NOTE" ||
                line == "STYLE" || line == "REGION") {
                while (!body.empty() && !next_line(body).empty()) {}
                continue;
            }
            const auto arrow = line.find("-->");
            if (arrow == line.npos) continue; // optional cue ID or header metadata
            Cue cue;
            cue.start = timestamp(line.substr(0, arrow));
            cue.end = timestamp(line.substr(arrow + 3));
            while (!body.empty()) {
                auto part = next_line(body);
                if (part.empty()) break;
                if (cue.text.size() + part.size() > 4096) continue;
                auto text = plain_text(part);
                if (text.empty()) continue;
                if (!cue.text.empty())
                    cue.text += cue.text.find('\n') == std::string::npos ? '\n' : ' ';
                cue.text += text;
            }
            if (cue.start >= 0 && cue.end > cue.start && !cue.text.empty())
                cues_.push_back(std::move(cue));
        }
        std::stable_sort(cues_.begin(), cues_.end(), [](const Cue& a, const Cue& b) {
            return a.start < b.start;
        });
        return !cues_.empty();
    }

    // A binary search also works immediately after a backwards seek.
    std::string_view text_at(double seconds) const {
        auto after = std::upper_bound(cues_.begin(), cues_.end(), seconds,
            [](double t, const Cue& cue) { return t < cue.start; });
        if (after == cues_.begin()) return {};
        const Cue& cue = *--after;
        return seconds < cue.end ? std::string_view(cue.text) : std::string_view{};
    }

private:
    struct Cue {
        double start;
        double end;
        std::string text;
    };
    std::vector<Cue> cues_;

    static std::string_view next_line(std::string_view& body) {
        auto line = body.substr(0, body.find_first_of("\r\n"));
        body.remove_prefix(line.size());
        if (!body.empty() && body.front() == '\r') body.remove_prefix(1);
        if (!body.empty() && body.front() == '\n') body.remove_prefix(1);
        return line;
    }

    static double timestamp(std::string_view s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
        s = s.substr(0, s.find_first_of(" \t")); // ignore WebVTT cue settings
        auto number = [](std::string_view digits) {
            int value = 0;
            for (char c : digits) {
                if (c < '0' || c > '9') return -1;
                value = value * 10 + (c - '0');
            }
            return value;
        };
        int hours = 0;
        if (s.size() >= 12 && s.size() <= 16 && s[s.size() - 10] == ':') {
            hours = number(s.substr(0, s.size() - 10));
            s.remove_prefix(s.size() - 9);
        }
        if (hours < 0 || s.size() != 9 || s[2] != ':' || s[5] != '.') return -1;
        const int minutes = number(s.substr(0, 2)), seconds = number(s.substr(3, 2));
        const int ms = number(s.substr(6));
        if (minutes < 0 || minutes > 59 || seconds < 0 || seconds > 59 || ms < 0) return -1;
        return hours * 3600.0 + minutes * 60 + seconds + ms / 1000.0;
    }

    static std::string plain_text(std::string_view s) {
        std::string result;
        while (!s.empty()) {
            if (s.front() == '<') {
                const auto close = s.find('>');
                if (close != s.npos) {
                    s.remove_prefix(close + 1);
                    continue;
                }
            }
            if (s.front() == '&') {
                const auto entity = s.substr(0, s.substr(0, 6).find(';') + 1);
                if (entity == "&amp;") result += '&';
                else if (entity == "&lt;") result += '<';
                else if (entity == "&gt;") result += '>';
                else if (entity == "&nbsp;") result += ' ';
                else if (entity == "&quot;") result += '"';
                else if (entity == "&#39;" || entity == "&apos;") result += '\'';
                else { result += '&'; s.remove_prefix(1); continue; }
                s.remove_prefix(entity.size());
                continue;
            }
            result += s.front();
            s.remove_prefix(1);
        }
        return result;
    }
};

} // namespace newpipe
