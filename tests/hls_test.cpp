#include "newpipe/youtube_resolver.hpp"
#include <cassert>
#include <iostream>

using namespace newpipe;

struct Fixture : HttpClient {
    std::string manifest;
    bool live = false;

    std::optional<std::string> get(const std::string& url, const std::vector<HttpHeader>&) override {
        if (url == "https://example.org/master/index.m3u8") return manifest;
        return R"([[0,0,[[[0,0,0,0,0,0,0,0,0,0,0,0,0,"fixture"]]]]])";
    }
    std::optional<std::string> post(const std::string&, const std::string&,
                                    const std::vector<HttpHeader>&) override {
        return std::string(R"({"streamingData":{"hlsManifestUrl":"https://example.org/master/index.m3u8"},"videoDetails":{"isLive":)")
            + (live ? "true" : "false") + "}}";
    }
};

int main() {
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
