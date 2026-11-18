#include "omc/ui/layout_paint.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace omc::ui {

namespace {

struct Region {
    float u0, v0, u1, v1;
};

inline void put(const PaintTarget& t, int x, int y, float r, float g, float b, float a, bool additive) {
    if (a <= 0.0f) return;
    std::vector<std::uint8_t>& o = *t.rgba;
    const std::size_t i = (std::size_t(y) * t.w + std::size_t(x)) * 4;
    if (additive) {
        o[i] = std::uint8_t(std::min(255.0f, o[i] + r * a));
        o[i + 1] = std::uint8_t(std::min(255.0f, o[i + 1] + g * a));
        o[i + 2] = std::uint8_t(std::min(255.0f, o[i + 2] + b * a));
        o[i + 3] = std::uint8_t(std::max(float(o[i + 3]), a * 255.0f));
        return;
    }
    const float da = o[i + 3] / 255.0f;
    const float oa = a + da * (1.0f - a);
    if (oa <= 0.0f) return;
    const float k = da * (1.0f - a);
    o[i] = std::uint8_t((r * a + o[i] * k) / oa + 0.5f);
    o[i + 1] = std::uint8_t((g * a + o[i + 1] * k) / oa + 0.5f);
    o[i + 2] = std::uint8_t((b * a + o[i + 2] * k) / oa + 0.5f);
    o[i + 3] = std::uint8_t(oa * 255.0f + 0.5f);
}

inline void sample(const PaintImage& img, float u, float v, float out[4]) {
    const float fx = std::clamp(u - 0.5f, 0.0f, float(img.w - 1));
    const float fy = std::clamp(v - 0.5f, 0.0f, float(img.h - 1));
    const int x0 = int(fx), y0 = int(fy);
    const int x1 = std::min(x0 + 1, int(img.w) - 1), y1 = std::min(y0 + 1, int(img.h) - 1);
    const float ax = fx - float(x0), ay = fy - float(y0);
    const std::vector<std::uint8_t>& s = *img.rgba;
    const std::size_t i00 = (std::size_t(y0) * img.w + std::size_t(x0)) * 4;
    const std::size_t i10 = (std::size_t(y0) * img.w + std::size_t(x1)) * 4;
    const std::size_t i01 = (std::size_t(y1) * img.w + std::size_t(x0)) * 4;
    const std::size_t i11 = (std::size_t(y1) * img.w + std::size_t(x1)) * 4;
    const float w00 = (1 - ax) * (1 - ay), w10 = ax * (1 - ay), w01 = (1 - ax) * ay, w11 = ax * ay;
    float a = 0.0f;
    float c[3] = {0.0f, 0.0f, 0.0f};
    const std::size_t idx[4] = {i00, i10, i01, i11};
    const float wt[4] = {w00, w10, w01, w11};
    for (int k = 0; k < 4; ++k) {
        const float sa = s[idx[k] + 3] / 255.0f * wt[k];
        a += sa;
        for (int ch = 0; ch < 3; ++ch) c[ch] += s[idx[k] + ch] * sa;
    }
    out[3] = a;
    for (int ch = 0; ch < 3; ++ch) out[ch] = a > 0.0f ? c[ch] / a : 0.0f;
}

void draw_region(const PaintTarget& t, float dx0, float dy0, float dx1, float dy1, const PaintImage& img, const Region& src,
                 float tile_w, float tile_h, const float tint[3], float alpha, bool additive) {
    if (dx1 <= dx0 || dy1 <= dy0 || src.u1 <= src.u0 || src.v1 <= src.v0) return;
    const int x0 = std::max({int(std::floor(dx0 + 0.5f)), 0, t.clip_x0});
    const int y0 = std::max({int(std::floor(dy0 + 0.5f)), 0, t.clip_y0});
    const int x1 = std::min({int(std::floor(dx1 + 0.5f)), int(t.w), t.clip_x1});
    const int y1 = std::min({int(std::floor(dy1 + 0.5f)), int(t.h), t.clip_y1});
    const float sw = src.u1 - src.u0, sh = src.v1 - src.v0;
    const float span_x = tile_w > 0.0f ? tile_w : dx1 - dx0;
    const float span_y = tile_h > 0.0f ? tile_h : dy1 - dy0;
    float px[4];
    for (int y = y0; y < y1; ++y) {
        float fy = (float(y) + 0.5f - dy0) / span_y;
        if (tile_h > 0.0f) fy -= std::floor(fy);
        const float v = src.v0 + std::clamp(fy, 0.0f, 1.0f) * sh;
        for (int x = x0; x < x1; ++x) {
            float fx = (float(x) + 0.5f - dx0) / span_x;
            if (tile_w > 0.0f) fx -= std::floor(fx);
            const float u = src.u0 + std::clamp(fx, 0.0f, 1.0f) * sw;
            sample(img, std::clamp(u, src.u0 + 0.5f, src.u1 - 0.5f), std::clamp(v, src.v0 + 0.5f, src.v1 - 0.5f), px);
            put(t, x, y, px[0] * tint[0], px[1] * tint[1], px[2] * tint[2], px[3] * alpha, additive);
        }
    }
}

}

static void blit_border(const PaintTarget& t, int x0, int y0, int x1, int y1, const PaintImage& img, bool rotated_edges, float tex_scale,
                 std::uint8_t tr, std::uint8_t tg, std::uint8_t tb, float alpha, bool additive) {
    if (!img.ok() || !t.rgba || x1 <= x0 || y1 <= y0 || alpha <= 0.0f) return;
    const int s = int(img.h), tiles = int(img.w) / std::max(1, s);
    const float tint[3] = {tr / 255.0f, tg / 255.0f, tb / 255.0f};
    if (s < 1 || tiles < 8) {
        draw_region(t, float(x0), float(y0), float(x1), float(y1), img, Region{0.0f, 0.0f, float(img.w), float(img.h)}, 0.0f, 0.0f,
                    tint, alpha, additive);
        return;
    }
    const float ts = tex_scale > 0.0f ? tex_scale : 1.0f;
    const int d = std::max(1, std::min(int(std::lround(float(s) * ts)), std::min(x1 - x0, y1 - y0) / 2));
    auto part = [&](int i, int dx0, int dy0, int dx1, int dy1) {
        draw_region(t, float(dx0), float(dy0), float(dx1), float(dy1), img, Region{float(i * s), 0.0f, float((i + 1) * s), float(s)}, 0.0f,
                    0.0f, tint, alpha, additive);
    };
    std::vector<std::uint8_t> turned;
    auto part_turned = [&](int i, int dx0, int dy0, int dx1, int dy1) {
        turned.assign(std::size_t(s) * std::size_t(s) * 4, 0);
        for (int y = 0; y < s; ++y)
            for (int x = 0; x < s; ++x)
                std::copy_n(&(*img.rgba)[(std::size_t(x) * img.w + std::size_t(i * s + y)) * 4], 4, &turned[(std::size_t(y) * std::size_t(s) + std::size_t(x)) * 4]);
        PaintImage ti;
        ti.w = ti.h = std::uint32_t(s);
        ti.rgba = &turned;
        draw_region(t, float(dx0), float(dy0), float(dx1), float(dy1), ti, Region{0.0f, 0.0f, float(s), float(s)}, 0.0f, 0.0f, tint, alpha,
                    additive);
    };
    if (tiles > 8) part(8, x0 + d, y0 + d, x1 - d, y1 - d);
    part(4, x0, y0 + d, x0 + d, y1 - d);
    part(5, x1 - d, y0 + d, x1, y1 - d);
    if (rotated_edges) {
        part_turned(6, x0 + d, y0, x1 - d, y0 + d);
        part_turned(7, x0 + d, y1 - d, x1 - d, y1);
    } else {
        part(6, x0 + d, y0, x1 - d, y0 + d);
        part(7, x0 + d, y1 - d, x1 - d, y1);
    }
    part(0, x0, y0, x0 + d, y0 + d);
    part(1, x1 - d, y0, x1, y0 + d);
    part(2, x0, y1 - d, x0 + d, y1);
    part(3, x1 - d, y1 - d, x1, y1);
}

SliceKind slice_kind(const std::string& type) {
    if (type == "NineSlice" || type == "Nineslice") return SliceKind::NineSlice;
    if (type == "EndCap") return SliceKind::EndCap;
    if (type == "Border" || type == "HorizontalBorder" || type == "VerticalBorder") return SliceKind::Border;
    return SliceKind::Stretch;
}

void fill_frame(const PaintTarget& t, int x0, int y0, int x1, int y1, std::uint8_t r, std::uint8_t g, std::uint8_t b,
                float alpha, bool additive) {
    if (!t.rgba || t.rgba->size() < std::size_t(t.w) * t.h * 4) return;
    x0 = std::max({x0, 0, t.clip_x0});
    y0 = std::max({y0, 0, t.clip_y0});
    x1 = std::min({x1, int(t.w), t.clip_x1});
    y1 = std::min({y1, int(t.h), t.clip_y1});
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) put(t, x, y, float(r), float(g), float(b), alpha, additive);
}

void blit_frame(const PaintTarget& t, int x0, int y0, int x1, int y1, const PaintImage& img, SliceKind kind, bool tiled,
                float tex_scale, std::uint8_t tr, std::uint8_t tg, std::uint8_t tb, float alpha, bool additive, int state,
                int state_count) {
    if (!img.ok() || !t.rgba || t.rgba->size() < std::size_t(t.w) * t.h * 4 || x1 <= x0 || y1 <= y0 || alpha <= 0.0f)
        return;
    const float tint[3] = {tr / 255.0f, tg / 255.0f, tb / 255.0f};
    const float tw = float(img.w), th = float(img.h);
    const float dw = float(x1 - x0), dh = float(y1 - y0);
    const float ts = tex_scale > 0.0f ? tex_scale : 1.0f;
    if (kind == SliceKind::Border) return;
    if (kind == SliceKind::NineSlice) {
        const float cw = tw / 3.0f, ch = th / 3.0f;
        const float ew = std::min(cw * ts, dw * 0.5f), eh = std::min(ch * ts, dh * 0.5f);
        const float xs[4] = {float(x0), x0 + ew, x1 - ew, float(x1)};
        const float ys[4] = {float(y0), y0 + eh, y1 - eh, float(y1)};
        const float us[4] = {0.0f, cw, tw - cw, tw};
        const float vs[4] = {0.0f, ch, th - ch, th};
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i) {
                const float tile_w = tiled && i == 1 ? (us[2] - us[1]) * ts : 0.0f;
                const float tile_h = tiled && j == 1 ? (vs[2] - vs[1]) * ts : 0.0f;
                draw_region(t, xs[i], ys[j], xs[i + 1], ys[j + 1], img, Region{us[i], vs[j], us[i + 1], vs[j + 1]}, tile_w,
                            tile_h, tint, alpha, additive);
            }
        return;
    }
    if (kind == SliceKind::EndCap) {
        static const bool endcap_old = [] {
            const char* e = std::getenv("OMC_LAYOUT_ENDCAP_OLD");
            return e && *e && *e != '0';
        }();
        const int bands = endcap_old ? 1 : std::max(1, state_count);
        const int band = std::clamp(state, 0, bands - 1);
        const float bh = th / float(bands), v0 = bh * float(band);
        const float half = bh * 0.5f;
        const float k = dh / half;
        const float cap = std::min(tw * 0.5f * k, dw * 0.5f);
        draw_region(t, float(x0), float(y0), x0 + cap, float(y1), img, Region{0.0f, v0, tw * 0.5f, v0 + half}, 0.0f, 0.0f, tint,
                    alpha, additive);
        draw_region(t, x1 - cap, float(y0), float(x1), float(y1), img, Region{tw * 0.5f, v0, tw, v0 + half}, 0.0f, 0.0f, tint,
                    alpha, additive);
        draw_region(t, x0 + cap, float(y0), x1 - cap, float(y1), img, Region{0.0f, v0 + half, tw, v0 + bh}, tiled ? tw * k : 0.0f,
                    0.0f, tint, alpha, additive);
        return;
    }
    draw_region(t, float(x0), float(y0), float(x1), float(y1), img, Region{0.0f, 0.0f, tw, th}, tiled ? tw * ts : 0.0f,
                tiled ? th * ts : 0.0f, tint, alpha, additive);
}

int paint_layout(const PaintTarget& t, const std::vector<SolvedFrame>& frames, const std::vector<PaintProps>& props,
                 const PaintEnv& env) {
    if (!t.rgba || t.rgba->size() < std::size_t(t.w) * t.h * 4 || props.size() != frames.size()) return 0;
    struct Level {
        int depth;
        bool hidden;
        std::string owner;
        int priority;
    };
    struct Item {
        std::size_t index;
        int priority;
        std::string owner;
    };
    std::vector<Level> stack;
    std::vector<Item> items;
    items.reserve(frames.size());
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const SolvedFrame& f = frames[i];
        const PaintProps& p = props[i];
        while (!stack.empty() && stack.back().depth >= f.depth) stack.pop_back();
        const bool parent_hidden = !stack.empty() && stack.back().hidden;
        const bool hidden = parent_hidden || p.hidden || (env.skip && env.skip(f));
        std::string owner = stack.empty() ? std::string() : stack.back().owner;
        if (f.type == "Button" || f.type == "CheckBox") owner = f.name;
        const int prio = p.priority >= 0 ? p.priority : (stack.empty() ? 512 : stack.back().priority);
        stack.push_back({f.depth, hidden, owner, prio});
        if (!hidden) items.push_back({i, prio, owner});
    }
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.priority < b.priority; });
    int drawn = 0;
    for (const Item& it : items) {
        const SolvedFrame& f = frames[it.index];
        const PaintProps& p = props[it.index];
        const FrameLook look = env.look && !it.owner.empty() ? env.look(it.owner) : FrameLook{};
        if (look.hide || p.masked) continue;
        float alpha = p.alpha;
        if (p.hover_alpha >= 0.0f) alpha += (p.hover_alpha - alpha) * look.hover;
        if (p.toggle_alpha >= 0.0f) alpha += (p.toggle_alpha - alpha) * look.toggled;
        if (p.hover_alpha < 0.0f && f.name == "HoverImage") alpha *= look.hover;
        if (look.disabled && p.disabled_alpha >= 0.0f) alpha = p.disabled_alpha;
        if (alpha <= 0.0f) continue;
        const int x0 = int(std::lround(env.ox + f.rect.x * env.sx));
        const int y0 = int(std::lround(env.oy + f.rect.y * env.sy));
        const int x1 = int(std::lround(env.ox + (f.rect.x + f.rect.w) * env.sx));
        const int y1 = int(std::lround(env.oy + (f.rect.y + f.rect.h) * env.sy));
        if (f.type == "Label") {
            if (env.label && p.has_text) {
                env.label(f, p, x0, y0, x1, y1, look, alpha);
                ++drawn;
            }
            continue;
        }
        int layer = look.disabled ? 3 : (look.pressed ? 1 : 0);
        if (p.layer[layer].texture.empty()) layer = 0;
        const PaintLayer& L = p.layer[layer];
        if (!L.texture.empty() && env.image) {
            const PaintImage img = env.image(L.texture);
            if (img.ok()) {
                const std::uint8_t r = p.has_color ? p.r : 255, g = p.has_color ? p.g : 255, b = p.has_color ? p.b : 255;
                static const bool border_old = [] {
                    const char* e = std::getenv("OMC_LAYOUT_BORDER_OLD");
                    return e && *e && *e != '0';
                }();
                if (slice_kind(L.type) == SliceKind::Border && !border_old)
                    blit_border(t, x0, y0, x1, y1, img, L.type == "HorizontalBorder", env.tex_scale, r, g, b, alpha, p.additive);
                else
                    blit_frame(t, x0, y0, x1, y1, img, slice_kind(L.type), p.tiled, env.tex_scale, r, g, b, alpha, p.additive,
                               look.pressed && p.state_count > 1 ? 1 : 0, p.state_count);
                ++drawn;
            }
            continue;
        }
        if (L.texture.empty() && p.has_color && f.type == "Image") {
            fill_frame(t, x0, y0, x1, y1, p.r, p.g, p.b, alpha, p.additive);
            ++drawn;
        }
    }
    return drawn;
}

}
