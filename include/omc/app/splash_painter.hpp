#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace omc::app {

struct SplashInsets {
    int left = 0, top = 0, right = 0, bottom = 0;
};

struct SplashImage {
    const std::uint8_t* rgba = nullptr;
    int w = 0, h = 0;
};

struct SplashLayer {
    int x = 0, y = 0, w = 0, h = 0;
    std::vector<std::uint8_t> rgba;
    bool changed = false;
};

class SplashPainter {
public:
    static constexpr int kMaxHeight = 1600;
    static constexpr int kFrameMs = 50;

    SplashPainter(int w, int h, const SplashInsets& safe, const std::string& name, const SplashImage& emblem);

    int width() const { return base_.w; }
    int height() const { return base_.h; }
    const SplashLayer& base() const { return base_; }
    const std::array<SplashLayer, 3>& overlays() const { return overlays_; }

    void update(double seconds, float frac, const std::string& stage);
    void compose(std::vector<std::uint8_t>& rgba) const;

private:
    struct Box {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    };

    void paint_sky();
    void paint_shell(const std::string& name, const SplashImage& emblem);
    void take(SplashLayer& layer, const Box& box) const;
    void restore(SplashLayer& layer) const;
    void paint_text(float shown, const std::string& stage);
    void paint_bar(double seconds, float shown);
    void paint_ring(double seconds);

    float u_ = 1.0f;
    Box safe_, panel_, bar_, mark_, text_;
    SplashLayer base_;
    std::array<SplashLayer, 3> overlays_;
    std::string stage_;
    int percent_ = -1;
    float shown_ = 0.0f;
    double last_ = -1.0;
};

}
