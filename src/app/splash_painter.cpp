#include "omc/app/splash_painter.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace omc::app {

namespace {

struct Color {
    float r, g, b;
};

constexpr Color kInk{3, 6, 14};
constexpr Color kDeep{7, 17, 38};
constexpr Color kPanelTop{17, 39, 68};
constexpr Color kPanelLow{6, 14, 29};
constexpr Color kSteel{58, 104, 146};
constexpr Color kCyan{74, 206, 255};
constexpr Color kBlue{26, 112, 230};
constexpr Color kIce{226, 249, 255};
constexpr Color kText{176, 212, 236};
constexpr float kSlant = 0.45f;
constexpr int kSegments = 50;

float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
float smooth(float a, float b, float v) {
    const float t = clamp01((v - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}
float lerp(float a, float b, float t) { return a + (b - a) * t; }
Color mix(const Color& a, const Color& b, float t) { return {lerp(a.r, b.r, t), lerp(a.g, b.g, t), lerp(a.b, b.b, t)}; }

float hash(int x, int y, int z) {
    std::uint32_t h = std::uint32_t(x) * 374761393u + std::uint32_t(y) * 668265263u + std::uint32_t(z) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xffffu) / 65535.0f;
}

float noise(float x, float y, float z) {
    const float fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
    const int ix = int(fx), iy = int(fy), iz = int(fz);
    float tx = x - fx, ty = y - fy, tz = z - fz;
    tx = tx * tx * (3 - 2 * tx);
    ty = ty * ty * (3 - 2 * ty);
    tz = tz * tz * (3 - 2 * tz);
    auto plane = [&](int k) {
        return lerp(lerp(hash(ix, iy, k), hash(ix + 1, iy, k), tx), lerp(hash(ix, iy + 1, k), hash(ix + 1, iy + 1, k), tx), ty);
    };
    return lerp(plane(iz), plane(iz + 1), tz);
}

float cloud(float x, float y, float z, int octaves) {
    float sum = 0, amp = 0.5f, all = 0;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * noise(x, y, z);
        all += amp;
        amp *= 0.5f;
        x = x * 2.03f + 11.7f;
        y = y * 2.03f + 5.3f;
        z = z * 2.03f + 7.9f;
    }
    return sum / all;
}

struct Grid {
    int w = 0, h = 0, step = 1;
    std::vector<Color> v;
    Color at(int x, int y) const {
        const int gx = x / step, gy = y / step;
        const float tx = float(x - gx * step) / float(step), ty = float(y - gy * step) / float(step);
        const Color* p = &v[std::size_t(gy) * std::size_t(w) + std::size_t(gx)];
        return mix(mix(p[0], p[1], tx), mix(p[w], p[w + 1], tx), ty);
    }
};

template <class F>
Grid make_grid(int w, int h, int step, F&& f) {
    Grid g;
    g.step = step;
    g.w = w / step + 2;
    g.h = h / step + 2;
    g.v.resize(std::size_t(g.w) * std::size_t(g.h));
    for (int y = 0; y < g.h; ++y)
        for (int x = 0; x < g.w; ++x) g.v[std::size_t(y) * std::size_t(g.w) + std::size_t(x)] = f(float(x * step), float(y * step));
    return g;
}

struct Pen {
    std::uint8_t* px;
    int x0, y0, w, h;

    explicit Pen(SplashLayer& l) : px(l.rgba.data()), x0(l.x), y0(l.y), w(l.w), h(l.h) {}

    std::uint8_t* at(int x, int y) const { return px + (std::size_t(y - y0) * std::size_t(w) + std::size_t(x - x0)) * 4; }

    static void over(std::uint8_t* p, const Color& c, float a) {
        if (a <= 0.0f) return;
        a = std::min(a, 1.0f);
        p[0] = std::uint8_t(float(p[0]) + (c.r - float(p[0])) * a + 0.5f);
        p[1] = std::uint8_t(float(p[1]) + (c.g - float(p[1])) * a + 0.5f);
        p[2] = std::uint8_t(float(p[2]) + (c.b - float(p[2])) * a + 0.5f);
    }

    static void add(std::uint8_t* p, const Color& c, float a) {
        if (a <= 0.0f) return;
        p[0] = std::uint8_t(std::min(255.0f, float(p[0]) + c.r * a + 0.5f));
        p[1] = std::uint8_t(std::min(255.0f, float(p[1]) + c.g * a + 0.5f));
        p[2] = std::uint8_t(std::min(255.0f, float(p[2]) + c.b * a + 0.5f));
    }

    template <class F>
    void each(float ax, float ay, float bx, float by, F&& f) const {
        const int xa = std::max(x0, int(std::floor(ax))), xb = std::min(x0 + w, int(std::ceil(bx)));
        const int ya = std::max(y0, int(std::floor(ay))), yb = std::min(y0 + h, int(std::ceil(by)));
        for (int y = ya; y < yb; ++y) {
            std::uint8_t* p = xa < xb ? at(xa, y) : nullptr;
            for (int x = xa; x < xb; ++x, p += 4) f(p, float(x) + 0.5f, float(y) + 0.5f);
        }
    }
};

struct Pt {
    float x, y;
};

float seg_dist2(const Pt& a, const Pt& b, float x, float y) {
    const float dx = b.x - a.x, dy = b.y - a.y, px = x - a.x, py = y - a.y;
    const float len = dx * dx + dy * dy;
    const float t = len > 0.0f ? clamp01((px * dx + py * dy) / len) : 0.0f;
    const float ex = px - dx * t, ey = py - dy * t;
    return ex * ex + ey * ey;
}

void line(const Pen& pen, const Pt& a, const Pt& b, float width, const Color& c, float alpha, float glow = 0.0f, float reach = 0.0f) {
    const float pad = std::max(width * 0.5f + 1.0f, reach);
    pen.each(std::min(a.x, b.x) - pad, std::min(a.y, b.y) - pad, std::max(a.x, b.x) + pad, std::max(a.y, b.y) + pad,
             [&](std::uint8_t* p, float x, float y) {
                 const float d = std::sqrt(seg_dist2(a, b, x, y));
                 if (glow > 0.0f && d < reach) {
                     const float t = 1.0f - d / reach;
                     Pen::add(p, c, glow * t * t * t);
                 }
                 Pen::over(p, c, alpha * clamp01(width * 0.5f - d + 0.5f));
             });
}

float inside(const std::vector<Pt>& poly, float x, float y) {
    float d = 1e9f;
    for (std::size_t i = 0; i < poly.size(); ++i) {
        const Pt &a = poly[i], &b = poly[(i + 1) % poly.size()];
        const float ex = b.x - a.x, ey = b.y - a.y;
        d = std::min(d, (ex * (y - a.y) - ey * (x - a.x)) / std::sqrt(ex * ex + ey * ey));
    }
    return d;
}

struct Glyph {
    char c;
    int width;
    const char* strokes;
};

constexpr Glyph kGlyphs[] = {
    {'A', 4, "06 01 10 30 41 46,04 44"},
    {'B', 4, "00 30 41 42 33 44 45 36 06 00,03 33"},
    {'C', 4, "41 30 10 01 05 16 36 45"},
    {'D', 4, "00 30 41 45 36 06 00"},
    {'E', 4, "40 00 06 46,03 33"},
    {'F', 4, "40 00 06,03 33"},
    {'G', 4, "41 30 10 01 05 16 36 45 43 23"},
    {'H', 4, "00 06,40 46,03 43"},
    {'I', 0, "00 06"},
    {'J', 4, "40 45 36 16 05 04"},
    {'K', 4, "00 06,40 13 46,03 13"},
    {'L', 4, "00 06 46"},
    {'M', 4, "06 00 23 40 46"},
    {'N', 4, "06 00 46 40"},
    {'O', 4, "10 30 41 45 36 16 05 01 10"},
    {'P', 4, "06 00 30 41 42 33 03"},
    {'Q', 4, "10 30 41 45 36 16 05 01 10,34 46"},
    {'R', 4, "06 00 30 41 42 33 03,23 46"},
    {'S', 4, "41 30 10 01 02 13 33 44 45 36 16 05"},
    {'T', 4, "00 40,20 26"},
    {'U', 4, "00 05 16 36 45 40"},
    {'V', 4, "00 26 40"},
    {'W', 4, "00 16 22 36 40"},
    {'X', 4, "00 46,40 06"},
    {'Y', 4, "00 23 40,23 26"},
    {'Z', 4, "00 40 06 46"},
    {'0', 4, "10 30 41 45 36 16 05 01 10"},
    {'1', 2, "01 10 16"},
    {'2', 4, "01 10 30 41 42 06 46"},
    {'3', 4, "01 10 30 41 42 33 44 45 36 16 05,13 33"},
    {'4', 4, "36 30 04 44"},
    {'5', 4, "40 00 03 33 44 45 36 06"},
    {'6', 4, "41 30 10 01 05 16 36 45 44 33 03"},
    {'7', 4, "00 40 16"},
    {'8', 4, "10 30 41 42 33 44 45 36 16 05 04 13 02 01 10,13 33"},
    {'9', 4, "43 13 02 01 10 30 41 45 36 16 05"},
    {'.', 0, "06 06"},
    {',', 1, "15 07"},
    {'-', 3, "03 33"},
    {'_', 4, "06 46"},
    {'/', 3, "06 30"},
    {'\\', 3, "00 36"},
    {':', 0, "02 02,05 05"},
    {'(', 1, "10 01 05 16"},
    {')', 1, "00 11 15 06"},
    {'\'', 0, "00 01"},
    {'+', 4, "03 43,21 25"},
    {'%', 5, "00 20 22 02 00,34 54 56 36 34,16 40"},
};

const Glyph* glyph(char c) {
    if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    for (const Glyph& g : kGlyphs)
        if (g.c == c) return &g;
    return nullptr;
}

constexpr float kTrack = 1.8f;
constexpr float kSpace = 2.4f;

float text_width(const std::string& s, float height) {
    float w = 0;
    for (char c : s) {
        const Glyph* g = glyph(c);
        w += (g ? float(g->width) + kTrack : kSpace + kTrack);
    }
    return s.empty() ? 0.0f : (w - kTrack) * height / 6.0f;
}

struct TextLook {
    Color top, low;
    float stroke;
    float glow = 0.0f;
    float reach = 0.0f;
    Color halo{0, 0, 0};
};

void text(const Pen& pen, const std::string& s, float x, float y, float height, const TextLook& look) {
    const float k = height / 6.0f;
    std::vector<std::pair<Pt, Pt>> segs;
    std::vector<std::array<float, 4>> boxes;
    std::vector<std::size_t> ends;
    for (char c : s) {
        const Glyph* g = glyph(c);
        if (!g) {
            x += (kSpace + kTrack) * k;
            continue;
        }
        Pt prev{0, 0};
        bool open = false;
        for (const char* p = g->strokes; *p;) {
            if (*p == ',' || *p == ' ') {
                if (*p == ',') open = false;
                ++p;
                continue;
            }
            const Pt at{x + float(p[0] - '0') * k, y + float(p[1] - '0') * k};
            if (open) segs.push_back({prev, at});
            prev = at;
            open = true;
            p += 2;
        }
        boxes.push_back({x, y, x + float(g->width) * k, y + height});
        ends.push_back(segs.size());
        x += (float(g->width) + kTrack) * k;
    }
    for (int pass = look.glow > 0.0f ? 0 : 1; pass < 2; ++pass) {
        const float pad = pass == 0 ? look.reach : look.stroke * 0.5f + 1.0f;
        std::size_t from = 0;
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            const auto& b = boxes[i];
            const std::size_t to = ends[i];
            pen.each(b[0] - pad, b[1] - pad, b[2] + pad, b[3] + k + pad, [&](std::uint8_t* p, float px, float py) {
                float d2 = 1e9f;
                for (std::size_t j = from; j < to; ++j) d2 = std::min(d2, seg_dist2(segs[j].first, segs[j].second, px, py));
                if (d2 >= pad * pad) return;
                const float d = std::sqrt(d2);
                if (pass == 0) {
                    const float t = 1.0f - d / pad;
                    Pen::add(p, look.halo, look.glow * t * t);
                } else {
                    Pen::over(p, mix(look.top, look.low, clamp01((py - y) / height)), clamp01(look.stroke * 0.5f - d + 0.5f));
                }
            });
            from = to;
        }
    }
}

float hex_edge(float x, float y, float& id) {
    constexpr float kRow = 1.7320508f;
    auto wrap = [](float v, float m) { return v - m * std::floor(v / m); };
    const float ax = wrap(x, 1.0f) - 0.5f, ay = wrap(y, kRow) - kRow * 0.5f;
    const float bx = wrap(x - 0.5f, 1.0f) - 0.5f, by = wrap(y - kRow * 0.5f, kRow) - kRow * 0.5f;
    const bool first = ax * ax + ay * ay < bx * bx + by * by;
    const float gx = first ? ax : bx, gy = first ? ay : by;
    id = hash(int(std::lround((x - gx) * 2.0f)), int(std::lround((y - gy) * 2.0f)), 3);
    const float qx = std::fabs(gx), qy = std::fabs(gy);
    return 0.5f - std::max(qx, qx * 0.5f + qy * kRow * 0.5f);
}

}

SplashPainter::SplashPainter(int w, int h, const SplashInsets& safe, const std::string& name, const SplashImage& emblem) {
    w = std::max(w, 320);
    h = std::max(h, 180);
    float k = 1.0f;
    if (h > kMaxHeight) {
        k = float(kMaxHeight) / float(h);
        w = std::max(320, int(float(w) * k + 0.5f));
        h = kMaxHeight;
    }
    base_.w = w;
    base_.h = h;
    base_.rgba.assign(std::size_t(w) * std::size_t(h) * 4, 255);
    base_.changed = true;
    u_ = std::min(float(h) / 1080.0f, float(w) / 1920.0f);
    const float mx = 64.0f * u_, my = 48.0f * u_;
    auto inset = [&](int v, int limit) { return std::min(float(std::max(v, 0)) * k, float(limit) * 0.2f); };
    safe_ = Box{mx + inset(safe.left, w), my + inset(safe.top, h), float(w) - mx - inset(safe.right, w), float(h) - my - inset(safe.bottom, h)};
    panel_ = Box{safe_.x0, safe_.y1 - 158.0f * u_, safe_.x1, safe_.y1};
    const float pad = 40.0f * u_;
    text_ = Box{panel_.x0 + pad, panel_.y0 + 26.0f * u_, panel_.x1 - pad, panel_.y0 + 76.0f * u_};
    bar_ = Box{panel_.x0 + pad, panel_.y0 + 96.0f * u_, panel_.x1 - pad, panel_.y0 + 124.0f * u_};
    const float size = 236.0f * u_;
    const float block = size + 170.0f * u_;
    const float top = safe_.y0 + std::max(0.0f, (panel_.y0 - safe_.y0 - block) * 0.5f);
    const float left = safe_.x0 + 24.0f * u_;
    mark_ = Box{left, top, left + size, top + size};
    paint_sky();
    paint_shell(name, emblem);
    const float g = 22.0f * u_;
    take(overlays_[0], Box{text_.x0 - 8.0f * u_, text_.y0 - 6.0f * u_, text_.x1 + 8.0f * u_, text_.y1 + 8.0f * u_});
    take(overlays_[1], Box{bar_.x0 - g, bar_.y0 - 12.0f * u_, bar_.x1 + g, bar_.y1 + g});
    const float ring = 26.0f * u_;
    take(overlays_[2], Box{mark_.x0 - ring, mark_.y0 - ring, mark_.x1 + ring, mark_.y1 + ring});
    update(0.0, 0.0f, std::string());
}

void SplashPainter::paint_sky() {
    const int w = base_.w, h = base_.h;
    const float fh = float(h), fw = float(w);
    const float rs = 0.80f * fh, rp = 0.545f * fh;
    const float cx = fw - 0.02f * fh, cy = 0.47f * fh;
    const Grid haze = make_grid(w, h, 16, [&](float x, float y) {
        const float nx = x / fh, ny = y / fh;
        const float qx = nx * 0.82f - ny * 0.57f, qy = nx * 0.57f + ny * 0.82f;
        const float bx = 1.5f * (cloud(qx * 1.4f, qy * 1.4f, 2.5f, 3) - 0.5f), by = 1.5f * (cloud(qx * 1.4f + 4.0f, qy * 1.4f, 6.5f, 3) - 0.5f);
        const float n = cloud(qx * 1.9f + bx + 3.0f, qy * 1.9f + by, 0.5f, 5), m = cloud(qx * 2.3f + by, qy * 2.3f + bx + 9.0f, 4.5f, 5);
        Color c = mix(kInk, kDeep, clamp01(0.25f + 0.55f * ny));
        const float a = smooth(0.44f, 0.80f, n), b = smooth(0.50f, 0.85f, m);
        c.r += 6.0f * a + 13.0f * b;
        c.g += 40.0f * a + 14.0f * b;
        c.b += 76.0f * a + 40.0f * b;
        return c;
    });
    const float lx = -0.62f, ly = -0.50f, lz = 0.605f;
    const int px0 = std::max(0, int(cx - rp) - 2);
    const Grid globe = make_grid(w - px0, h, 2, [&](float gx, float gy) {
        const float x = (gx + float(px0) - cx) / rp, y = (gy - cy) / rp;
        const float r2 = std::min(x * x + y * y, 0.9999f);
        if (x * x + y * y > 1.03f) return Color{0, 0, 0};
        const float z = std::sqrt(1.0f - r2);
        const float sx = x * 0.92f + z * 0.39f, sz = z * 0.92f - x * 0.39f;
        const float land = smooth(0.505f, 0.565f, cloud(sx * 1.9f + 2.2f, y * 1.9f + 6.1f, sz * 1.9f + 1.4f, 6));
        const float relief = cloud(sx * 9.0f, y * 9.0f, sz * 9.0f, 3);
        const float air = smooth(0.52f, 0.80f, cloud(sx * 2.6f + 8.0f, y * 5.2f, sz * 2.6f + 3.0f, 5));
        Color c = mix(Color{9, 46, 92}, Color{52, 92, 96}, land);
        c = mix(c, Color{116, 132, 118}, land * smooth(0.45f, 0.75f, relief) * 0.7f);
        c = mix(c, Color{196, 222, 238}, air * 0.62f);
        const float day = x * lx + y * ly + z * lz;
        const float lit = 0.035f + 0.80f * smooth(-0.05f, 1.0f, day);
        const float rim = std::pow(1.0f - z, 3.0f) * (0.18f + 0.82f * smooth(-0.35f, 0.7f, day));
        return Color{c.r * lit + 70.0f * rim, c.g * lit + 170.0f * rim, c.b * lit + 250.0f * rim};
    });
    constexpr float kCells = 21.0f;
    for (int yi = 0; yi < h; ++yi) {
        std::uint8_t* p = &base_.rgba[std::size_t(yi) * std::size_t(w) * 4];
        const float y = float(yi) + 0.5f, dy = y - cy;
        for (int xi = 0; xi < w; ++xi, p += 4) {
            const float x = float(xi) + 0.5f, dx = x - cx;
            Color c = haze.at(xi, yi);
            const float d = std::sqrt(dx * dx + dy * dy);
            const float edge = d - rs;
            if (d < rs * 1.25f) {
                const float side = 0.30f + 0.70f * smooth(-0.55f, 0.95f, (-dx * 0.80f - dy * 0.42f) / std::max(d, 1.0f));
                if (edge > 0.0f) {
                    const float t = 1.0f - edge / (rs * 0.25f);
                    const float a = t * t * t * t * 0.42f * side;
                    c.r += 20.0f * a;
                    c.g += 110.0f * a;
                    c.b += 190.0f * a;
                } else {
                    const float r = d / rs, rim = std::pow(r, 9.0f);
                    c = mix(c, Color{8, 40, 70}, 0.30f + 0.30f * rim);
                    c.g += 62.0f * rim * side;
                    c.r += 14.0f * rim * side;
                    c.b += 92.0f * rim * side;
                    if (d > rp - 2.0f) {
                        const float bend = std::asin(std::min(r, 0.9995f)) / std::max(r, 0.001f) / rs * kCells;
                        float id = 0;
                        const float e = hex_edge(dx * bend + 0.3f, dy * bend, id);
                        const float px = kCells / rs;
                        const float ln = clamp01((1.7f * u_ * px + px * 0.5f - e) / px);
                        const float halo = std::max(0.0f, 1.0f - e / 0.16f);
                        const float a = side * (0.13f + 0.42f * smooth(0.66f, 1.0f, r));
                        const float cell = id > 0.90f ? 0.16f * side : 0.0f;
                        c.r += 40.0f * (ln * a) + 20.0f * cell;
                        c.g += 185.0f * (ln * a + halo * halo * a * 0.22f) + 120.0f * cell;
                        c.b += 235.0f * (ln * a + halo * halo * a * 0.26f) + 190.0f * cell;
                    }
                }
                const float ring = std::fabs(edge);
                const float core = clamp01(1.8f * u_ - ring + 0.5f), soft = std::max(0.0f, 1.0f - ring / (26.0f * u_));
                c = mix(c, kIce, core * 0.92f * side);
                const float s = soft * soft * soft * 0.75f * side;
                c.r += 40.0f * s;
                c.g += 165.0f * s;
                c.b += 235.0f * s;
                if (d < rp + 60.0f * u_) {
                    const float cover = clamp01(rp - d + 0.5f);
                    const float t = 1.0f - std::fabs(d - rp) / (60.0f * u_);
                    if (t > 0.0f && d > rp) {
                        const float a = t * t * t * side * 0.8f;
                        c.r += 40.0f * a;
                        c.g += 140.0f * a;
                        c.b += 225.0f * a;
                    }
                    if (cover > 0.0f && xi >= px0) c = mix(c, globe.at(xi - px0, yi), cover);
                }
            }
            const float dark = 1.0f - 0.45f * smooth(0.72f, 1.0f, y / fh) - 0.18f * smooth(0.12f, 0.0f, y / fh);
            const float grain = hash(xi, yi, 7);
            p[0] = std::uint8_t(std::min(255.0f, c.r * dark + grain));
            p[1] = std::uint8_t(std::min(255.0f, c.g * dark + grain));
            p[2] = std::uint8_t(std::min(255.0f, c.b * dark + grain));
        }
    }
    const Pen pen(base_);
    const int stars = int(420.0f * fw / fh / 1.78f);
    for (int i = 0; i < stars; ++i) {
        const float x = hash(i, 1, 11) * fw, y = hash(i, 2, 11) * fh, m = std::pow(hash(i, 3, 11), 14.0f);
        const float dx = x - cx, dy = y - cy;
        if (dx * dx + dy * dy < rs * rs * 1.01f) continue;
        const Color tone = mix(Color{150, 190, 255}, Color{255, 240, 222}, hash(i, 4, 11));
        const float r = (0.75f + 1.1f * m) * std::max(u_, 0.7f), a = 0.22f + 0.75f * m;
        const float reach = r * (m > 0.55f ? 8.0f : 2.4f);
        pen.each(x - reach, y - reach, x + reach, y + reach, [&](std::uint8_t* p, float ax, float ay) {
            const float ex = std::fabs(ax - x), ey = std::fabs(ay - y);
            float v = std::exp(-(ex * ex + ey * ey) / (r * r)) * a;
            if (m > 0.55f) {
                v += 0.5f * a * std::max(0.0f, 1.0f - ex / reach) * std::exp(-ey * ey / (r * r * 0.25f));
                v += 0.5f * a * std::max(0.0f, 1.0f - ey / reach) * std::exp(-ex * ex / (r * r * 0.25f));
            }
            Pen::add(p, tone, v);
        });
    }
}

void SplashPainter::paint_shell(const std::string& name, const SplashImage& emblem) {
    const Pen pen(base_);
    const float u = u_;
    const float mcx = (mark_.x0 + mark_.x1) * 0.5f, mcy = (mark_.y0 + mark_.y1) * 0.5f, size = mark_.x1 - mark_.x0;

    pen.each(mcx - size, mcy - size, mcx + size, mcy + size, [&](std::uint8_t* p, float x, float y) {
        const float d = std::sqrt((x - mcx) * (x - mcx) + (y - mcy) * (y - mcy)) / size;
        if (d >= 1.0f) return;
        Pen::add(p, Color{30, 90, 160}, 0.38f * (1.0f - d) * (1.0f - d));
    });
    if (emblem.rgba && emblem.w > 1 && emblem.h > 1) {
        const float k = float(emblem.w) / size;
        const int n = std::max(1, int(std::ceil(k)));
        pen.each(mark_.x0, mark_.y0, mark_.x1, mark_.y1, [&](std::uint8_t* p, float x, float y) {
            float r = 0, g = 0, b = 0, a = 0;
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i) {
                    const float sx = (x - mark_.x0 + (float(i) + 0.5f) / float(n) - 0.5f) * k - 0.5f;
                    const float sy = (y - mark_.y0 + (float(j) + 0.5f) / float(n) - 0.5f) * k - 0.5f;
                    const int ix = std::clamp(int(std::floor(sx)), 0, emblem.w - 2), iy = std::clamp(int(std::floor(sy)), 0, emblem.h - 2);
                    const float tx = clamp01(sx - float(ix)), ty = clamp01(sy - float(iy));
                    for (int q = 0; q < 4; ++q) {
                        const float wt = ((q & 1) ? tx : 1 - tx) * ((q & 2) ? ty : 1 - ty);
                        const std::uint8_t* s = emblem.rgba + (std::size_t(iy + (q >> 1)) * std::size_t(emblem.w) + std::size_t(ix + (q & 1))) * 4;
                        const float sa = float(s[3]) / 255.0f * wt;
                        r += float(s[0]) * sa;
                        g += float(s[1]) * sa;
                        b += float(s[2]) * sa;
                        a += sa;
                    }
                }
            const float all = float(n * n), top = std::max({r, g, b}) / 255.0f;
            const float ex = (x - mark_.x0) / size - 0.522f, ey = (y - mark_.y0) / size - 0.484f;
            const float body = clamp01((0.299f - std::sqrt(ex * ex + ey * ey)) * size + 0.5f) * a;
            const float cover = std::max(top, body);
            if (cover > 0.0f) Pen::over(p, Color{r / cover, g / cover, b / cover}, cover / all);
        });
    }

    const float word_h = 74.0f * u, word_x = safe_.x0 + 24.0f * u, word_y = mark_.y1 + 58.0f * u;
    TextLook word{kIce, Color{92, 196, 255}, 10.5f * u, 0.30f, 34.0f * u, Color{20, 110, 235}};
    text(pen, name, word_x, word_y, word_h, word);
    const float word_w = text_width(name, word_h), rule = word_y + word_h + 36.0f * u;
    line(pen, {word_x, rule}, {word_x + word_w, rule}, 1.6f * u, kSteel, 0.75f);
    line(pen, {word_x, rule}, {word_x + word_w * 0.22f, rule}, 3.6f * u, kCyan, 1.0f, 0.45f, 18.0f * u);
    for (int i = 0; i <= 24; ++i) {
        const float x = word_x + word_w * float(i) / 24.0f;
        line(pen, {x, rule + 8.0f * u}, {x, rule + (i % 6 == 0 ? 18.0f : 12.0f) * u}, 1.6f * u, i % 6 == 0 ? kCyan : kSteel, 0.65f);
    }

    const float arm = 46.0f * u;
    const Pt corner[2][3] = {{{safe_.x0, safe_.y0 + arm}, {safe_.x0, safe_.y0}, {safe_.x0 + arm, safe_.y0}},
                             {{safe_.x1 - arm, safe_.y0}, {safe_.x1, safe_.y0}, {safe_.x1, safe_.y0 + arm}}};
    for (const auto& c : corner) {
        line(pen, c[0], c[1], 2.4f * u, kCyan, 0.70f, 0.18f, 12.0f * u);
        line(pen, c[1], c[2], 2.4f * u, kCyan, 0.70f, 0.18f, 12.0f * u);
    }

    const float cut = 30.0f * u, x0 = panel_.x0, y0 = panel_.y0, x1 = panel_.x1, y1 = panel_.y1;
    const std::vector<Pt> outer{{x0 + cut, y0}, {x1 - cut, y0}, {x1, y0 + cut}, {x1, y1 - cut}, {x1 - cut, y1}, {x0 + cut, y1}, {x0, y1 - cut}, {x0, y0 + cut}};
    const float hh = y1 - y0;
    pen.each(x0 - 30.0f * u, y0 - 30.0f * u, x1 + 30.0f * u, y1 + 30.0f * u, [&](std::uint8_t* p, float x, float y) {
        const float d = inside(outer, x, y);
        if (d < 0.0f) {
            const float t = 1.0f + d / (30.0f * u);
            if (t > 0.0f) {
                Pen::over(p, Color{0, 2, 6}, 0.45f * t * t);
                Pen::add(p, kBlue, 0.13f * t * t);
            }
        }
        const float cover = clamp01(d + 0.5f);
        if (cover <= 0.0f) return;
        const float t = (y - y0) / hh;
        Pen::over(p, mix(kPanelTop, kPanelLow, smooth(0.0f, 0.75f, t)), 0.93f * cover);
        const float rim = cover * clamp01(2.6f * u - d + 0.5f);
        Pen::over(p, mix(Color{112, 172, 214}, Color{28, 62, 98}, clamp01(t * 1.15f)), rim);
        const float groove = clamp01(1.0f - std::fabs(d - 5.0f * u) / (2.4f * u));
        Pen::over(p, Color{1, 4, 10}, groove * 0.75f * cover);
        const float inner = clamp01(1.0f - std::fabs(d - 9.0f * u) / (1.3f * u));
        Pen::over(p, mix(Color{66, 128, 176}, Color{22, 50, 82}, t), inner * 0.8f * cover);
    });
    const float tab = 250.0f * u;
    line(pen, {x0 + cut, y0 + 1.0f * u}, {x0 + cut + tab, y0 + 1.0f * u}, 4.2f * u, kCyan, 1.0f, 0.40f, 20.0f * u);
    line(pen, {x0 + 1.0f * u, y0 + cut}, {x0 + cut, y0 + 1.0f * u}, 4.2f * u, kCyan, 1.0f, 0.40f, 20.0f * u);
    line(pen, {x1 - cut - tab * 0.4f, y1 - 1.0f * u}, {x1 - cut, y1 - 1.0f * u}, 4.2f * u, kCyan, 1.0f, 0.32f, 18.0f * u);
    line(pen, {x1 - cut, y1 - 1.0f * u}, {x1 - 1.0f * u, y1 - cut}, 4.2f * u, kCyan, 1.0f, 0.32f, 18.0f * u);

    const float gh = bar_.y1 - bar_.y0, frame = 7.0f * u, lean = gh * kSlant * 0.5f;
    const std::vector<Pt> slot{{bar_.x0 - frame + lean, bar_.y0 - frame}, {bar_.x1 + frame + lean, bar_.y0 - frame},
                               {bar_.x1 + frame - lean, bar_.y1 + frame}, {bar_.x0 - frame - lean, bar_.y1 + frame}};
    pen.each(bar_.x0 - frame - lean, bar_.y0 - frame - 1, bar_.x1 + frame + lean, bar_.y1 + frame + 1, [&](std::uint8_t* p, float x, float y) {
        const float d = inside(slot, x, y);
        const float cover = clamp01(d + 0.5f);
        if (cover <= 0.0f) return;
        Pen::over(p, Color{2, 6, 14}, 0.85f * cover);
        Pen::over(p, mix(Color{20, 46, 76}, Color{62, 116, 158}, (y - bar_.y0) / gh), 0.85f * cover * clamp01(1.4f * u - d + 0.5f));
    });
}

void SplashPainter::take(SplashLayer& layer, const Box& box) const {
    layer.x = std::clamp(int(std::floor(box.x0)), 0, base_.w - 1);
    layer.y = std::clamp(int(std::floor(box.y0)), 0, base_.h - 1);
    layer.w = std::clamp(int(std::ceil(box.x1)), layer.x + 1, base_.w) - layer.x;
    layer.h = std::clamp(int(std::ceil(box.y1)), layer.y + 1, base_.h) - layer.y;
    layer.rgba.resize(std::size_t(layer.w) * std::size_t(layer.h) * 4);
}

void SplashPainter::restore(SplashLayer& layer) const {
    const std::size_t row = std::size_t(layer.w) * 4;
    for (int y = 0; y < layer.h; ++y)
        std::memcpy(&layer.rgba[std::size_t(y) * row], &base_.rgba[(std::size_t(layer.y + y) * std::size_t(base_.w) + std::size_t(layer.x)) * 4], row);
    layer.changed = true;
}

void SplashPainter::paint_text(float shown, const std::string& stage) {
    const int percent = std::clamp(int(shown * 100.0f + 0.001f), 0, 100);
    SplashLayer& layer = overlays_[0];
    layer.changed = false;
    if (percent == percent_ && stage == stage_) return;
    percent_ = percent;
    stage_ = stage;
    restore(layer);
    const Pen pen(layer);
    const float big = 42.0f * u_, small = 22.0f * u_;
    const std::string number = std::to_string(percent) + "%";
    const float nw = text_width(number, big), nx = text_.x1 - nw;
    text(pen, number, nx, text_.y0, big, TextLook{kIce, kCyan, 5.0f * u_});
    const float room = text_.x1 - text_width("100%", big) - 60.0f * u_ - text_.x0 - 30.0f * u_;
    std::string s = stage;
    while (!s.empty() && text_width(s, small) > room) {
        s.resize(s.size() > 4 ? s.size() - 4 : 0);
        s += s.empty() ? "" : "...";
        if (s.size() <= 3) s.clear();
    }
    const float ty = text_.y0 + big - small;
    const float mid = ty + small * 0.5f, dx = text_.x0 + 4.0f * u_;
    pen.each(dx - 8.0f * u_, mid - 9.0f * u_, dx + 10.0f * u_, mid + 9.0f * u_, [&](std::uint8_t* p, float x, float y) {
        Pen::over(p, kCyan, clamp01(6.5f * u_ - std::fabs(x - dx) - std::fabs(y - mid) + 0.5f));
    });
    text(pen, s, text_.x0 + 30.0f * u_, ty, small, TextLook{Color{208, 234, 250}, kText, 2.7f * u_});
}

void SplashPainter::paint_bar(double seconds, float shown) {
    SplashLayer& layer = overlays_[1];
    restore(layer);
    const Pen pen(layer);
    const float w = bar_.x1 - bar_.x0, h = bar_.y1 - bar_.y0, mid = (bar_.y0 + bar_.y1) * 0.5f;
    const float pitch = w / float(kSegments), gap = std::max(1.5f, 5.0f * u_);
    const float lit = shown * float(kSegments), reach = 12.0f * u_;
    const float beat = 0.5f + 0.5f * float(std::sin(seconds * 4.2));
    const float sweep = float(std::fmod(seconds * 0.42, 1.35)) * std::max(shown, 0.08f) * w;
    std::array<float, kSegments> level{};
    for (int i = 0; i < kSegments; ++i) level[std::size_t(i)] = smooth(0.0f, 1.0f, lit - float(i));
    const int lead = std::clamp(int(lit), 0, kSegments - 1);
    pen.each(float(layer.x), float(layer.y), float(layer.x + layer.w), float(layer.y + layer.h), [&](std::uint8_t* p, float x, float y) {
        const float along = x + (y - mid) * kSlant - bar_.x0;
        const float out = std::max(0.0f, std::max(bar_.y0 - y, y - bar_.y1));
        const float end = lit * pitch, beyond = std::max(0.0f, std::max(-along, along - end));
        if (lit > 0.02f) {
            const float t = 1.0f - std::sqrt(out * out + beyond * beyond) / reach;
            if (t > 0.0f) Pen::add(p, kBlue, 0.42f * t * t);
        }
        if (out > 1.0f || along < 0.0f || along >= w) return;
        const int i = std::min(kSegments - 1, int(along / pitch));
        const float local = along - float(i) * pitch;
        const float cover = clamp01(std::min(local - gap * 0.5f, pitch - gap * 0.5f - local) + 0.5f) * clamp01(std::min(y - bar_.y0, bar_.y1 - y) + 0.5f);
        if (cover <= 0.0f) return;
        const float v = (y - bar_.y0) / h;
        Color c = mix(Color{20, 42, 68}, Color{11, 25, 44}, v);
        const float l = level[std::size_t(i)];
        const float pulse = i == lead && shown < 0.999f ? 0.22f + 0.30f * beat : 0.0f;
        const float on = std::min(1.0f, l + pulse * (1.0f - l));
        if (on > 0.0f) {
            const float run = float(i) / float(kSegments);
            Color hot = mix(Color{34, 128, 236}, Color{84, 214, 255}, 0.25f + 0.75f * run);
            hot = mix(hot, kIce, 0.55f * smooth(0.30f, 0.0f, v));
            hot = mix(hot, Color{12, 72, 168}, 0.45f * smooth(0.55f, 1.0f, v));
            const float near = 1.0f - std::fabs(along - sweep) / (0.055f * w);
            if (near > 0.0f) hot = mix(hot, kIce, 0.55f * near * near);
            if (i + 1 >= lead && shown < 0.999f) hot = mix(hot, kIce, 0.35f);
            c = mix(c, hot, on);
        }
        Pen::over(p, c, cover);
    });
}

void SplashPainter::paint_ring(double seconds) {
    SplashLayer& layer = overlays_[2];
    restore(layer);
    const Pen pen(layer);
    const float cx = (mark_.x0 + mark_.x1) * 0.5f, cy = (mark_.y0 + mark_.y1) * 0.5f, size = mark_.x1 - mark_.x0;
    const float r = size * 0.555f, thin = size * 0.595f;
    constexpr float kTurn = 6.2831853f;
    const float a0 = float(std::fmod(seconds * 0.055, 1.0)), a1 = float(std::fmod(seconds * 0.028, 1.0));
    const float lo = size * 0.50f, hi = size * 0.61f;
    pen.each(float(layer.x), float(layer.y), float(layer.x + layer.w), float(layer.y + layer.h), [&](std::uint8_t* p, float x, float y) {
        const float dx = x - cx, dy = y - cy, d2 = dx * dx + dy * dy;
        if (d2 < lo * lo || d2 > hi * hi) return;
        const float d = std::sqrt(d2), turn = std::atan2(dy, dx) / kTurn + 1.0f;
        auto arcs = [&](float phase, float count, float part) {
            float t = (turn + phase) * count;
            t -= std::floor(t);
            const float px = d * kTurn / count;
            return clamp01((part * 0.5f - std::fabs(t - 0.5f)) * px + 0.5f);
        };
        const float da = std::fabs(d - r), db = std::fabs(d - thin);
        const float major = arcs(-a0, 3.0f, 0.62f), minor = arcs(a1, 60.0f, 0.22f);
        const float t = std::max(0.0f, 1.0f - da / (11.0f * u_));
        Pen::add(p, kBlue, 0.40f * t * t * major);
        Pen::over(p, kSteel, 0.45f * clamp01(0.8f * u_ - da + 0.5f));
        Pen::over(p, kCyan, 0.90f * major * clamp01(1.7f * u_ - da + 0.5f));
        Pen::over(p, kCyan, 0.55f * minor * clamp01(3.0f * u_ - db + 0.5f));
    });
}

void SplashPainter::update(double seconds, float frac, const std::string& stage) {
    const float target = clamp01(frac);
    if (last_ < 0.0) shown_ = target;
    else shown_ += (target - shown_) * (1.0f - std::exp(-float(std::max(0.0, seconds - last_)) * 9.0f));
    if (std::fabs(target - shown_) < 0.002f) shown_ = target;
    last_ = seconds;
    paint_text(shown_, stage);
    paint_bar(seconds, shown_);
    paint_ring(seconds);
}

void SplashPainter::compose(std::vector<std::uint8_t>& rgba) const {
    rgba = base_.rgba;
    for (const SplashLayer& l : overlays_)
        for (int y = 0; y < l.h; ++y)
            std::memcpy(&rgba[(std::size_t(l.y + y) * std::size_t(base_.w) + std::size_t(l.x)) * 4], &l.rgba[std::size_t(y) * std::size_t(l.w) * 4],
                        std::size_t(l.w) * 4);
}

}
