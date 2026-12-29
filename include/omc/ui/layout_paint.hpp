#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "omc/ui/layout.hpp"

namespace omc::ui {

struct PaintImage {
    std::uint32_t w = 0, h = 0;
    const std::vector<std::uint8_t>* rgba = nullptr;
    bool ok() const { return w && h && rgba && rgba->size() >= std::size_t(w) * h * 4; }
};

struct PaintRegion {
    int x0 = 0, y0 = 0, x1 = 1 << 30, y1 = 1 << 30;
};

inline PaintRegion& paint_region() {
    static PaintRegion r;
    return r;
}

struct PaintSpan {
    bool on = false;
    int page_w = 0, x0 = 1 << 30, x1 = 0;
    void note(int a, int b, bool always = false) {
        if (!on || b <= a || (!always && b - a >= page_w / 10 * 9)) return;
        x0 = a < x0 ? a : x0;
        x1 = b > x1 ? b : x1;
    }
};

inline PaintSpan& paint_span() {
    static PaintSpan s;
    return s;
}

struct PaintTarget {
    std::vector<std::uint8_t>* rgba = nullptr;
    std::uint32_t w = 0, h = 0;
    int clip_x0 = paint_region().x0, clip_y0 = paint_region().y0, clip_x1 = paint_region().x1, clip_y1 = paint_region().y1;
};

struct FrameLook {
    float hover = 0.0f;
    float toggled = 0.0f;
    bool pressed = false;
    bool disabled = false;
    bool hide = false;
};

struct PaintEnv {
    std::function<PaintImage(const std::string& ref)> image;
    std::function<void(const SolvedFrame& f, const PaintProps& p, int x0, int y0, int x1, int y1, const FrameLook& look,
                       float alpha)>
        label;
    std::function<FrameLook(const std::string& owner)> look;
    std::function<bool(const SolvedFrame& f)> skip;
    float sx = 1.0f, sy = 1.0f, ox = 0.0f, oy = 0.0f;
    float tex_scale = 1.0f;
};

enum class SliceKind { Stretch, NineSlice, EndCap, Border };

SliceKind slice_kind(const std::string& texture_type);

void blit_frame(const PaintTarget& t, int x0, int y0, int x1, int y1, const PaintImage& img, SliceKind kind, bool tiled,
                float tex_scale, std::uint8_t tr, std::uint8_t tg, std::uint8_t tb, float alpha, bool additive, int state = 0,
                int state_count = 1);

void blit_border(const PaintTarget& t, int x0, int y0, int x1, int y1, const PaintImage& img, bool rotated_edges, float tex_scale,
                 std::uint8_t tr, std::uint8_t tg, std::uint8_t tb, float alpha, bool additive, int state = 0, int state_count = 1);

void fill_frame(const PaintTarget& t, int x0, int y0, int x1, int y1, std::uint8_t r, std::uint8_t g, std::uint8_t b,
                float alpha, bool additive);

int paint_layout(const PaintTarget& t, const std::vector<SolvedFrame>& frames, const std::vector<PaintProps>& props,
                 const PaintEnv& env);

bool& paint_fast_force_old();
bool paint_fast_on();

struct PaintStats {
    std::atomic<long long> px_serial{0}, px_par{0}, calls_serial{0}, calls_par{0};
};
PaintStats& paint_stats();

}
