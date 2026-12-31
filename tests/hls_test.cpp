#include "newpipe/youtube_resolver.hpp"
#include "newpipe/webvtt.hpp"
#include <cassert>
#include <iostream>

using namespace newpipe;

struct Fixture : HttpClient {
    std::string manifest;
    std::string android;
    std::string vision;
    bool live = false;

    std::optional<std::string> get(const std::string& url, const std::vector<HttpHeader>&) override {
        if (url == "https://example.org/master/index.m3u8") return manifest;
        return R"([[0,0,[[[0,0,0,0,0,0,0,0,0,0,0,0,0,"fixture"]]]]])";
    }
    std::optional<std::string> post(const std::string& url, const std::string& payload,
                                    const std::vector<HttpHeader>&) override {
        assert(url.find("videoDetails(isLive)") != std::string::npos);
        assert(url.find("captionTracks") != std::string::npos);
        assert(url.find("playerStoryboardSpecRenderer") != std::string::npos);
        auto& response = payload.find("VISIONOS") == std::string::npos ? android : vision;
        if (!response.empty()) return response;
        return std::string(R"({"streamingData":{"hlsManifestUrl":"https://example.org/master/index.m3u8"},"videoDetails":{"isLive":)")
            + (live ? "true" : "false") + "}}";
    }
};

void test_playback_options() {
    Fixture fixture;
    fixture.android = R"({
        "streamingData":{"formats":[{"itag":18,"height":360,"mimeType":"video/mp4",
            "qualityLabel":"360p","url":"https://example.org/360.mp4"}]},
        "playerConfig":{"audioConfig":{"loudnessDb":3.0}},
        "storyboards":{"playerStoryboardSpecRenderer":{"spec":"fixture-spec"}},
        "captions":{"playerCaptionsTracklistRenderer":{"captionTracks":[
            {"baseUrl":"https://www.youtube.com/api/timedtext?v=abc&fmt=srv3&lang=ko",
             "languageCode":"ko","name":{"runs":[{"text":"Korean"}]}},
            {"baseUrl":"https://www.youtube.com/api/timedtext?v=abc&lang=en",
             "languageCode":"en","name":{"simpleText":"English"},"kind":"asr"},
            {"baseUrl":"file:///unexpected","languageCode":"en"},
            {"baseUrl":"https://www.youtube.com.evil.invalid/api/timedtext?v=abc","languageCode":"en"},
            null
        ]}}
    })";
    fixture.manifest = "#EXTM3U\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=3000,YT-EXT-ABSOLUTE-LOUDNESS=-18,RESOLUTION=1280x720\nhd.m3u8\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=5000,YT-EXT-ABSOLUTE-LOUDNESS=-8.5,RESOLUTION=1920x1080\nfull.m3u8\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=6000,RESOLUTION=1920x1080\nother.m3u8\n";
    YouTubeResolver resolver(&fixture);
    auto play = [&](PlaybackQualityMode mode) {
        std::string error;
        auto result = resolver.resolve("https://youtu.be/abcdefghijk", error, {}, mode);
        assert(result && result->storyboard_spec == "fixture-spec");
        assert(result->subtitle_tracks.size() == 2);
        const auto& ko = result->subtitle_tracks[0];
        assert(ko.label == "Korean" && ko.language == "ko" && !ko.auto_generated);
        assert(ko.url == "https://www.youtube.com/api/timedtext?v=abc&fmt=vtt&lang=ko");
        const auto& en = result->subtitle_tracks[1];
        assert(en.label == "English" && en.auto_generated);
        assert(en.url == "https://www.youtube.com/api/timedtext?v=abc&lang=en&fmt=vtt");
        return *result;
    };
    auto full = play(PlaybackQualityMode::HD_1080);
    assert(full.loudness_excess_db == 5.5);
    assert(play(PlaybackQualityMode::HD_720).loudness_excess_db == 0.0);
    assert(play(PlaybackQualityMode::LOW_320).loudness_excess_db == 3.0);
    assert((full.available_heights == std::vector<int>{1080,720,360}));
    assert(full.hls_video_url == "https://example.org/master/full.m3u8");
    assert(play(PlaybackQualityMode::HD_720).hls_video_url == "https://example.org/master/hd.m3u8");
    assert(play(PlaybackQualityMode::LOW_320).quality_label == "360p");
    fixture.vision = R"({"streamingData":{}})";
    assert(play(PlaybackQualityMode::HD_1080).quality_label == "360p");

    // The second response may supply missing metadata even without an HLS URL.
    fixture.vision = fixture.android;
    fixture.android = R"({"streamingData":{"formats":[{"height":360,"mimeType":"video/mp4",
        "qualityLabel":"360p","url":"https://example.org/360.mp4"}]}})";
    assert(play(PlaybackQualityMode::HD_720).quality_label == "360p");
}

void test_webvtt() {
    WebVtt track;
    assert(track.parse("\xef\xbb\xbfWEBVTT\r\nKind: captions\r\nLanguage: ko\r\n\r\n"
        "NOTE comment\r\n00:00.000 --> 00:00.999\r\nignored\r\n\r\n"
        "1\r\n00:00:01.100 --> 00:00:02.000 align:start position:10%\r\n"
        "<c>안녕</c> &amp; &lt;world&gt;<00:00:01.800>\r\nline 2\r\n\r\n"
        "00:02.000 --> 00:03.001\nnext\n\n"
        "00:61.000 --> 00:62.000\ninvalid\n\n"
        "01:03:04.000 --> 01:03:05.000\nend"));
    assert(track.text_at(0.5).empty());
    assert(track.text_at(1.1) == "안녕 & <world>\nline 2");
    assert(track.text_at(2.0) == "next");
    assert(track.text_at(3.001).empty());
    assert(track.text_at(61.5).empty());
    assert(track.text_at(3784) == "end");
    assert(track.text_at(2.5) == "next");
    assert(!track.parse("<html>Not available</html>"));
    assert(track.text_at(2.5).empty());
    assert(!track.parse("WEBVTT\n\n00:02.000 --> 00:01.000\nreversed"));
}

int main() {
    test_webvtt();
    test_playback_options();
    Fixture fixture;
    YouTubeResolver resolver(&fixture);
    auto resolve = [&]() {
        std::string error;
        auto result = resolver.resolve("https://www.youtube.com/watch?v=abcdefghijk", error);
        assert(result && result->hls_bitrate == 5000);
        assert(result->stream_url == "https://example.org/master/index.m3u8");
        return *result;
    };
    fixture.manifest = "#EXTM3U\r\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=700,RESOLUTION=640x360\r\nlow.m3u8\r\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=5000,RESOLUTION=1920x1080,AUDIO=\"a\"\r\nhigh.m3u8\r\n"
        "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"a\",NAME=\"English\",URI=\"dub.m3u8\"\r\n"
        "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"a\",NAME=\"Original\",URI=\"/original.m3u8\"\r\n";
    auto split = resolve();
    assert(split.hls_video_url == "https://example.org/master/high.m3u8");
    assert(split.hls_audio_url == "https://example.org/original.m3u8");
    fixture.live = true;
    assert(resolve().hls_video_url.empty());
    fixture.live = false;
    fixture.manifest = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=5000,RESOLUTION=1920x1080\nvideo.m3u8\n";
    assert(resolve().hls_video_url == "https://example.org/master/video.m3u8");
    fixture.manifest += "#EXT-X-SESSION-KEY:METHOD=AES-128\n";
    assert(resolve().hls_video_url.empty());
    fixture.manifest = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=5000,RESOLUTION=1280x720,AUDIO=\"missing\"\n"
                       "https://example.org/video.m3u8\n";
    assert(resolve().hls_video_url.empty());
    fixture.manifest += "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"missing\",NAME=\"Original\",URI=\"file:///invalid\"\n";
    assert(resolve().hls_video_url.empty());
    fixture.manifest = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=5000,RESOLUTION=1280x720\n"
                       "https://example.org/video.m3u8?part=2&index=0\n";
    auto hd = resolve();
    assert(hd.hls_video_url == "https://example.org/video.m3u8?part=2&index=0");
    assert(hd.quality_label == "720p HLS");
    std::cout << "HLS selection tests passed\n";
}
