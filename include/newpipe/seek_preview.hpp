#pragma once

#include <memory>
#include <string>

struct NVGcontext;

namespace newpipe {

class SeekPreview {
public:
    SeekPreview();
    ~SeekPreview();
    // Configure before starting to render. No network traffic until draw().
    void set_spec(const std::string& spec);
    // Called once per visible preview frame on the GL thread. Returns false
    // when unavailable or still loading, so the OSD can just show the time.
    bool draw(NVGcontext* vg, double seconds, double duration, float x, float y, float w, float h);
    // Must precede destruction of the NanoVG context.
    void shutdown(NVGcontext* vg);

private:
    struct State;
    std::unique_ptr<State> state_;
    int image_ = 0;
};

}  // namespace newpipe
