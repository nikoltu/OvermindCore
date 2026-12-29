#include "match_internal.hpp"

namespace omc::app {

namespace {

bool nearest_icons() {
    static const bool on = std::getenv("OMC_HUD_ICON_NEAREST") != nullptr;
    return on;
}

bool uncached_icons() {
    static const bool on = std::getenv("OMC_HUD_ICON_UNCACHED") != nullptr;
    return on;
}

}

void HudPen::text(int x, int y, const std::string& text, int s, std::uint8_t r, std::uint8_t g, std::uint8_t b) const {
    draw::text(out, view_w, view_h, x, y, text, s, r, g, b);
}

void HudPen::box(int x0, int y0, int x1, int y1, std::uint8_t r, std::uint8_t g, std::uint8_t b) const {
    if (x1 < x0) std::swap(x0, x1);
    if (y1 < y0) std::swap(y0, y1);
    auto put = [&](int px, int py) {
        if (px < 0 || py < 0 || px >= int(view_w) || py >= int(view_h)) return;
        std::size_t i = (std::size_t(py) * view_w + px) * 4;
        out[i] = r; out[i + 1] = g; out[i + 2] = b; out[i + 3] = 255;
    };
    for (int x = x0; x <= x1; ++x) { put(x, y0); put(x, y1); }
    for (int y = y0; y <= y1; ++y) { put(x0, y); put(x1, y); }
}

void HudPen::wash(const HudRect& at, int r, int g, int b) const {
    for (int y = at.y0; y < at.y1 && y < int(view_h); ++y)
        for (int x = at.x0; x < at.x1 && x < int(view_w); ++x) {
            if (x < 0 || y < 0) continue;
            const std::size_t di = (std::size_t(y) * view_w + x) * 4;
            out[di] = std::uint8_t(r * 0.55f + out[di] * 0.45f);
            out[di + 1] = std::uint8_t(g * 0.55f + out[di + 1] * 0.45f);
            out[di + 2] = std::uint8_t(b * 0.55f + out[di + 2] * 0.45f);
            out[di + 3] = 255;
        }
}

void HudPen::solid(int x0, int y0, int x1, int y1, const int rgb[3]) const {
    for (int y = y0; y < y1 && y < int(view_h); ++y)
        for (int x = x0; x < x1 && x < int(view_w); ++x) {
            if (x < 0 || y < 0) continue;
            const std::size_t i = (std::size_t(y) * view_w + x) * 4;
            out[i] = std::uint8_t(rgb[0]);
            out[i + 1] = std::uint8_t(rgb[1]);
            out[i + 2] = std::uint8_t(rgb[2]);
            out[i + 3] = 255;
        }
}

void HudPen::bar(const HudRect& slot, float fill, std::uint8_t r, std::uint8_t g, std::uint8_t b) const {
    const int x0 = slot.x0 + 3, x1 = slot.x1 - 3, y1 = slot.y1 - 3, y0 = y1 - 9;
    const float part = fill < 0.0f ? 0.0f : (fill > 1.0f ? 1.0f : fill);
    const int split = x0 + int(float(x1 - x0) * part + 0.5f);
    const int full[3] = {r, g, b}, empty[3] = {12, 14, 18};
    solid(x0, y0, std::min(split, x1), y1, full);
    solid(std::max(split, x0), y0, x1, y1, empty);
}

void HudPen::upper_half(const IconAtlas::Icon& ic, const HudRect& at, const int tint[3]) const {
    if (!blit_old) return hud_blit::frame(canvas(), ic, {at.x0, at.y0, at.x1, at.y1}, tint);
    const int half = int(ic.h) / 2;
    for (int y = at.y0; y < at.y1 && y < int(view_h); ++y)
        for (int x = at.x0; x < at.x1 && x < int(view_w); ++x) {
            if (x < 0 || y < 0) continue;
            const int sx = (x - at.x0) * int(ic.w) / at.w(), sy = (y - at.y0) * half / at.h();
            const std::size_t si = (std::size_t(sy) * ic.w + std::size_t(sx)) * 4;
            const float a = ic.rgba[si + 3] / 255.0f;
            if (a <= 0.0f) continue;
            const std::size_t di = (std::size_t(y) * view_w + std::size_t(x)) * 4;
            for (int k = 0; k < 3; ++k)
                out[di + k] = std::uint8_t(float(ic.rgba[si + k]) / 255.0f * float(tint[k]) * a + out[di + k] * (1.0f - a) + 0.5f);
            out[di + 3] = 255;
        }
}

void HudPen::mix(int x, int y, const float rgb[3], float a) const {
    const std::size_t di = (std::size_t(y) * view_w + std::size_t(x)) * 4;
    for (int c = 0; c < 3; ++c) out[di + c] = std::uint8_t(rgb[c] * a + out[di + c] * (1 - a));
    const float da = out[di + 3] / 255.0f;
    out[di + 3] = std::uint8_t((a + da * (1.0f - a)) * 255.0f + 0.5f);
}

void HudPen::tinted_layer(const std::vector<float>& layer, const hud_blit::Box& at, const float tint[3]) const {
    const int dw = at.x1 - at.x0, dh = at.y1 - at.y0;
    for (int y = 0; y < dh; ++y)
        for (int x = 0; x < dw; ++x) {
            const float* p = &layer[(std::size_t(y) * std::size_t(dw) + std::size_t(x)) * 4];
            const float a = p[3];
            if (a <= 0.0f) continue;
            const int px = at.x0 + x, py = at.y0 + y;
            if (px < 0 || py < 0 || px >= int(view_w) || py >= int(view_h)) continue;
            const float rgb[3] = {p[0] * tint[0], p[1] * tint[1], p[2] * tint[2]};
            mix(px, py, rgb, a);
        }
}

void HudPen::tinted_direct(const IconAtlas::Icon& ic, const hud_blit::Box& at, const float tint[3], bool nearest) const {
    const int dw = at.x1 - at.x0, dh = at.y1 - at.y0;
    for (int y = 0; y < dh; ++y)
        for (int x = 0; x < dw; ++x) {
            float a = 0.0f, rgb[3] = {0.0f, 0.0f, 0.0f};
            if (nearest || (int(ic.w) <= dw && int(ic.h) <= dh)) {
                const int sx = x * int(ic.w) / dw, sy = y * int(ic.h) / dh;
                const std::size_t si = (std::size_t(sy) * ic.w + sx) * 4;
                a = ic.rgba[si + 3] / 255.0f;
                for (int c = 0; c < 3; ++c) rgb[c] = float(ic.rgba[si + c]);
            } else {
                float wa = 0.0f;
                for (int j = 0; j < 4; ++j)
                    for (int k = 0; k < 4; ++k) {
                        const int sx = std::min(int(ic.w) - 1, int((float(x) + (float(k) + 0.5f) * 0.25f) * float(ic.w) / float(dw)));
                        const int sy = std::min(int(ic.h) - 1, int((float(y) + (float(j) + 0.5f) * 0.25f) * float(ic.h) / float(dh)));
                        const std::size_t si = (std::size_t(sy) * ic.w + std::size_t(sx)) * 4;
                        const float sa = ic.rgba[si + 3] / 255.0f;
                        wa += sa;
                        for (int c = 0; c < 3; ++c) rgb[c] += float(ic.rgba[si + c]) * sa;
                    }
                a = wa / 16.0f;
                if (wa > 0.0f) for (float& v : rgb) v /= wa;
            }
            if (a <= 0.0f) continue;
            const int px = at.x0 + x, py = at.y0 + y;
            if (px < 0 || py < 0 || px >= int(view_w) || py >= int(view_h)) continue;
            for (int c = 0; c < 3; ++c) rgb[c] *= tint[c];
            mix(px, py, rgb, a);
        }
}

void HudPen::tinted(const IconAtlas::Icon& ic, int x0, int y0, int x1, int y1, float r, float g, float b) const {
    if (!ic.ok() || x1 <= x0 || y1 <= y0) return;
    const float tint[3] = {r, g, b};
    const hud_blit::Box at{x0, y0, x1, y1};
    if (uncached_icons()) return tinted_direct(ic, at, tint, nearest_icons());
    const std::vector<float>& layer = resample.box4(ic, x1 - x0, y1 - y0, nearest_icons());
    if (blit_old) tinted_layer(layer, at, tint);
    else hud_blit::tinted(canvas(), layer, at, tint);
}

void HudPen::glow_old(const IconAtlas::Icon& ic, const hud_blit::Box& at, float strength, const float tint[3]) const {
    const int dw = at.x1 - at.x0, dh = at.y1 - at.y0;
    for (int y = 0; y < dh; ++y)
        for (int x = 0; x < dw; ++x) {
            const int px = at.x0 + x, py = at.y0 + y;
            if (px < 0 || py < 0 || px >= int(view_w) || py >= int(view_h)) continue;
            const std::size_t si = (std::size_t(y * int(ic.h) / dh) * ic.w + std::size_t(x * int(ic.w) / dw)) * 4;
            const float a = ic.rgba[si + 3] / 255.0f * strength;
            if (a <= 0.0f) continue;
            const std::size_t di = (std::size_t(py) * view_w + px) * 4;
            for (int c = 0; c < 3; ++c) out[di + c] = std::uint8_t(std::min(255.0f, float(out[di + c]) + float(ic.rgba[si + c]) * tint[c] * a));
        }
}

void HudPen::glow(const IconAtlas::Icon& ic, int x0, int y0, int x1, int y1, float strength, float r, float g, float b) const {
    if (!ic.ok() || x1 <= x0 || y1 <= y0 || strength <= 0.0f) return;
    const float tint[3] = {r, g, b};
    if (blit_old) glow_old(ic, {x0, y0, x1, y1}, strength, tint);
    else hud_blit::glow(canvas(), ic, {x0, y0, x1, y1}, strength, tint);
}

void HudPen::shrunk_layer(const std::vector<double>& layer, const hud_blit::Box& at) const {
    const int dw = at.x1 - at.x0, dh = at.y1 - at.y0;
    for (int y = 0; y < dh; ++y)
        for (int x = 0; x < dw; ++x) {
            const int px = at.x0 + x, py = at.y0 + y;
            if (px < 0 || py < 0 || px >= int(view_w) || py >= int(view_h)) continue;
            const double* p = &layer[(std::size_t(y) * std::size_t(dw) + std::size_t(x)) * 4];
            if (p[3] < 0.0) continue;
            const float a = float(p[3]);
            const std::size_t di = (std::size_t(py) * view_w + px) * 4;
            for (int c = 0; c < 3; ++c) out[di + c] = std::uint8_t(std::min(255.0, p[c] * a + out[di + c] * (1.0 - a) + 0.5));
            const float da = out[di + 3] / 255.0f;
            out[di + 3] = std::uint8_t((a + da * (1.0f - a)) * 255.0f + 0.5f);
        }
}

void HudPen::shrunk_direct(const IconAtlas::Icon& ic, const hud_blit::Box& at) const {
    const int dw = at.x1 - at.x0, dh = at.y1 - at.y0;
    for (int y = 0; y < dh; ++y)
        for (int x = 0; x < dw; ++x) {
            const int px = at.x0 + x, py = at.y0 + y;
            if (px < 0 || py < 0 || px >= int(view_w) || py >= int(view_h)) continue;
            const double fx0 = double(x) * ic.w / dw, fx1 = double(x + 1) * ic.w / dw;
            const double fy0 = double(y) * ic.h / dh, fy1 = double(y + 1) * ic.h / dh;
            double acc[3] = {0, 0, 0}, wa = 0.0, wsum = 0.0;
            for (int sy = int(fy0); sy < int(ic.h) && double(sy) < fy1; ++sy) {
                const double wy = std::min(fy1, double(sy + 1)) - std::max(fy0, double(sy));
                for (int sx = int(fx0); sx < int(ic.w) && double(sx) < fx1; ++sx) {
                    const double w = wy * (std::min(fx1, double(sx + 1)) - std::max(fx0, double(sx)));
                    if (w <= 0.0) continue;
                    const std::size_t si = (std::size_t(sy) * ic.w + std::size_t(sx)) * 4;
                    const double ta = ic.rgba[si + 3] / 255.0;
                    for (int c = 0; c < 3; ++c) acc[c] += ic.rgba[si + c] * ta * w;
                    wa += ta * w;
                    wsum += w;
                }
            }
            if (wsum <= 0.0 || wa <= 0.0) continue;
            const float a = float(wa / wsum);
            const std::size_t di = (std::size_t(py) * view_w + px) * 4;
            for (int c = 0; c < 3; ++c) out[di + c] = std::uint8_t(std::min(255.0, acc[c] / wa * a + out[di + c] * (1.0 - a) + 0.5));
            const float da = out[di + 3] / 255.0f;
            out[di + 3] = std::uint8_t((a + da * (1.0f - a)) * 255.0f + 0.5f);
        }
}

void HudPen::nearest_old(const IconAtlas::Icon& ic, const hud_blit::Box& at) const {
    const int dw = at.x1 - at.x0, dh = at.y1 - at.y0;
    for (int y = 0; y < dh; ++y)
        for (int x = 0; x < dw; ++x) {
            const int sx = x * int(ic.w) / dw, sy = y * int(ic.h) / dh;
            const std::size_t si = (std::size_t(sy) * ic.w + sx) * 4;
            const float a = ic.rgba[si + 3] / 255.0f;
            if (a <= 0.0f) continue;
            const int px = at.x0 + x, py = at.y0 + y;
            if (px < 0 || py < 0 || px >= int(view_w) || py >= int(view_h)) continue;
            const std::size_t di = (std::size_t(py) * view_w + px) * 4;
            for (int c = 0; c < 3; ++c)
                out[di + c] = std::uint8_t(ic.rgba[si + c] * a + out[di + c] * (1 - a));
            const float da = out[di + 3] / 255.0f;
            out[di + 3] = std::uint8_t((a + da * (1.0f - a)) * 255.0f + 0.5f);
        }
}

void HudPen::icon(const IconAtlas::Icon& ic, int x0, int y0, int x1, int y1) const {
    if (!ic.ok() || x1 <= x0 || y1 <= y0) return;
    const int dw = x1 - x0, dh = y1 - y0;
    const hud_blit::Box at{x0, y0, x1, y1};
    if (nearest_icons() || (int(ic.w) <= dw && int(ic.h) <= dh)) {
        if (blit_old) nearest_old(ic, at);
        else hud_blit::nearest(canvas(), ic, at);
        return;
    }
    if (uncached_icons()) return shrunk_direct(ic, at);
    const std::vector<double>& layer = resample.area(ic, dw, dh);
    if (blit_old) shrunk_layer(layer, at);
    else hud_blit::shrunk(canvas(), layer, at);
}

void HudPen::nine_old(const IconAtlas::Icon& ic, double fx0, double fy0, double fx1, double fy1, double corner, const float mul[3],
                      float add) const {
    const int x0 = int(std::floor(fx0)), y0 = int(std::floor(fy0)), x1 = int(std::ceil(fx1)), y1 = int(std::ceil(fy1));
    const double w = fx1 - fx0, h = fy1 - fy0, hw = double(ic.w) * 0.5, hh = double(ic.h) * 0.5;
    const double cw = std::min(corner, w * 0.5), ch = std::min(corner, h * 0.5);
    auto src = [](double d, double len, double c, double half) {
        if (d < c) return d * half / c;
        if (d >= len - c) return 2.0 * half - (len - d) * half / c;
        return half;
    };
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            if (x < 0 || y < 0 || x >= int(view_w) || y >= int(view_h)) continue;
            float rgb[3] = {0.0f, 0.0f, 0.0f}, a = 0.0f;
            for (int sy = 0; sy < 6; ++sy)
                for (int sx = 0; sx < 6; ++sx) {
                    const double dx = double(x) + (sx + 0.5) / 6.0 - fx0, dy = double(y) + (sy + 0.5) / 6.0 - fy0;
                    if (dx < 0.0 || dy < 0.0 || dx >= w || dy >= h) continue;
                    const int u = std::max(0, std::min(int(ic.w) - 1, int(src(dx, w, cw, hw))));
                    const int v = std::max(0, std::min(int(ic.h) - 1, int(src(dy, h, ch, hh))));
                    const std::size_t si = (std::size_t(v) * ic.w + std::size_t(u)) * 4;
                    const float ta = ic.rgba[si + 3] / 255.0f;
                    for (int c = 0; c < 3; ++c) rgb[c] += float(ic.rgba[si + c]) * ta;
                    a += ta;
                }
            if (a <= 0.0f) continue;
            for (int c = 0; c < 3; ++c) rgb[c] /= a;
            a /= 36.0f;
            const std::size_t di = (std::size_t(y) * view_w + std::size_t(x)) * 4;
            for (int c = 0; c < 3; ++c) out[di + c] = std::uint8_t(std::min(255.0f, (rgb[c] * mul[c] + add) * a + out[di + c] * (1.0f - a)));
            const float da = out[di + 3] / 255.0f;
            out[di + 3] = std::uint8_t((a + da * (1.0f - a)) * 255.0f + 0.5f);
        }
}

void HudPen::nine(const IconAtlas::Icon& ic, double x0, double y0, double x1, double y1, double corner, float r, float g, float b,
                  float add) const {
    if (!ic.ok() || x1 <= x0 || y1 <= y0 || corner <= 0.0) return;
    const float mul[3] = {r, g, b};
    if (blit_old) return nine_old(ic, x0, y0, x1, y1, corner, mul, add);
    const hud_blit::Box at{int(std::floor(x0)), int(std::floor(y0)), int(std::ceil(x1)), int(std::ceil(y1))};
    hud_blit::nine(canvas(), resample.nine(ic, x0, y0, x1, y1, corner), at, mul, add);
}

}
