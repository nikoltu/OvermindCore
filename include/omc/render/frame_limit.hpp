#pragma once

#include <algorithm>
#include <atomic>

namespace omc::render {

inline constexpr int kHotHeat = 3, kCoolHeat = 1, kHotFps = 30;

struct FrameLimit {
    std::atomic<int> fps{0};
};

inline FrameLimit& frame_limit() {
    static FrameLimit l;
    return l;
}

class FramePacer {
public:
    void feel(int heat, bool mobile) {
        if (!mobile || heat < 0) hot_ = false;
        else if (heat >= kHotHeat) hot_ = true;
        else if (heat <= kCoolHeat) hot_ = false;
    }
    bool hot() const { return hot_; }

    int limit(int wanted, bool vsync, double screen_hz) const {
        const int fps = !hot_ ? wanted : wanted > 0 ? std::min(wanted, kHotFps) : kHotFps;
        return vsync && screen_hz > 0.0 && double(fps) >= screen_hz - 1.0 ? 0 : fps;
    }

    double wait_ms(double now_ms, int fps) {
        if (fps <= 0) {
            running_ = false;
            return 0.0;
        }
        const double step = 1000.0 / double(fps);
        if (!running_ || now_ms - due_ > step || due_ - now_ms > step) due_ = now_ms;
        running_ = true;
        const double wait = std::max(0.0, due_ - now_ms);
        due_ += step;
        return wait;
    }

private:
    double due_ = 0.0;
    bool running_ = false, hot_ = false;
};

}
