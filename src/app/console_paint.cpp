#include "omc/app/console_paint.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <thread>
#include <unordered_map>

namespace omc::app::console {

using ui::PaintImage;
using ui::PaintTarget;
using ui::Rect;

namespace {

constexpr Color kGroundTop{9, 20, 42};
constexpr Color kGroundLow{4, 8, 18};

float hash(int x, int y, int z) {
    std::uint32_t h = std::uint32_t(x) * 374761393u + std::uint32_t(y) * 668265263u + std::uint32_t(z) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xffffu) / 65535.0f;
}

float noise(float x, float y, int z) {
    const float fx = std::floor(x), fy = std::floor(y);
    const int ix = int(fx), iy = int(fy);
    float tx = x - fx, ty = y - fy;
    tx = tx * tx * (3 - 2 * tx);
    ty = ty * ty * (3 - 2 * ty);
    return lerp(lerp(hash(ix, iy, z), hash(ix + 1, iy, z), tx), lerp(hash(ix, iy + 1, z), hash(ix + 1, iy + 1, z), tx), ty);
}

float cloud(float x, float y, int z) {
    float sum = 0, amp = 0.5f;
    for (int i = 0; i < 4; ++i, amp *= 0.5f, x = x * 2.03f + 11.7f, y = y * 2.03f + 5.3f) sum += amp * noise(x, y, z + i);
    return sum / 0.9375f;
}

struct Stroke {
    char c;
    int width;
    const char* path;
};

constexpr Stroke kStrokes[] = {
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
    {'a', 3, "32 36,33 22 12 03 05 16 26 35"},
    {'b', 3, "00 06,03 12 22 33 35 26 16 05"},
    {'c', 3, "33 22 12 03 05 16 26 35"},
    {'d', 3, "30 36,33 22 12 03 05 16 26 35"},
    {'e', 3, "04 34 33 22 12 03 05 16 36"},
    {'f', 2, "20 11 16,02 22"},
    {'g', 3, "32 37 28 08,33 22 12 03 05 16 26 35"},
    {'h', 3, "00 06,03 12 22 33 36"},
    {'i', 0, "02 06,00 00"},
    {'j', 1, "12 17 08,10 10"},
    {'k', 3, "00 06,32 04,14 36"},
    {'l', 1, "00 05 16"},
    {'m', 4, "02 06,03 12 23 26,23 32 43 46"},
    {'n', 3, "02 06,03 12 22 33 36"},
    {'o', 3, "12 22 33 35 26 16 05 03 12"},
    {'p', 3, "02 08,03 12 22 33 35 26 16 05"},
    {'q', 3, "32 38,33 22 12 03 05 16 26 35"},
    {'r', 2, "02 06,04 12 22"},
    {'s', 3, "32 12 03 14 24 35 26 06"},
    {'t', 2, "10 15 26,02 22"},
    {'u', 3, "02 05 16 26 35,32 36"},
    {'v', 4, "02 26 42"},
    {'w', 4, "02 16 23 36 42"},
    {'x', 3, "02 36,32 06"},
    {'y', 4, "02 26,42 18"},
    {'z', 3, "02 32 06 36"},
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
    {'!', 0, "00 04,06 06"},
    {'?', 4, "01 10 30 41 42 23 24,26 26"},
    {'-', 3, "04 34"},
    {'_', 4, "06 46"},
    {'/', 3, "06 30"},
    {'\\', 3, "00 36"},
    {':', 0, "03 03,06 06"},
    {';', 1, "13 13,15 07"},
    {'(', 1, "10 01 05 16"},
    {')', 1, "00 11 15 06"},
    {'[', 1, "10 00 06 16"},
    {']', 1, "00 10 16 06"},
    {'\'', 0, "00 01"},
    {'"', 2, "00 01,20 21"},
    {'+', 4, "03 43,21 25"},
    {'=', 3, "02 32,04 34"},
    {'<', 3, "31 03 35"},
    {'>', 3, "01 33 05"},
    {'&', 4, "46 12 11 20 31 32 05 16 26 44"},
    {'%', 5, "00 20 22 02 00,34 54 56 36 34,16 40"},
};

constexpr float kAdvance = 1.8f;
constexpr float kBlank = 1.5f;
constexpr float kCap = 0.7f;

const Stroke* stroke_of(std::uint32_t code) {
    for (const Stroke& s : kStrokes)
        if (std::uint32_t(static_cast<unsigned char>(s.c)) == code) return &s;
    return nullptr;
}

struct Letter {
    const Stroke* stroke = nullptr;
    bool dots = false;
};

Letter letter_of(std::uint32_t code) {
    static const char base[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYpsaaaaaaaceeeeiiiidnooooo-ouuuuypy";
    if (code >= 0xc0 && code <= 0xff) {
        const std::uint32_t low = code & 0x1f;
        return {stroke_of(static_cast<unsigned char>(base[code - 0xc0])), low == 4 || low == 11 || low == 15 || low == 22 || low == 28};
    }
    if (code == 0x2013 || code == 0x2014) code = '-';
    if (code == 0x2018 || code == 0x2019) code = '\'';
    if (code >= 0x201c && code <= 0x201e) code = '"';
    if (code == ' ' || code == 0xa0 || code == '\t') return {};
    const Stroke* s = stroke_of(code);
    return {s ? s : stroke_of('?'), false};
}

float own_width(const std::string& s, float px) {
    float w = 0;
    for (std::size_t at = 0; at < s.size();) {
        const Letter g = letter_of(next_code(s, at));
        w += (g.stroke ? float(g.stroke->width) : kBlank) + kAdvance;
    }
    return s.empty() ? 0.0f : (w - kAdvance) * px * kCap / 6.0f;
}

float segment_distance(float ax, float ay, float bx, float by, float x, float y) {
    const float dx = bx - ax, dy = by - ay, px = x - ax, py = y - ay, len = dx * dx + dy * dy;
    const float t = len > 0.0f ? clamp01((px * dx + py * dy) / len) : 0.0f;
    const float ex = px - dx * t, ey = py - dy * t;
    return std::sqrt(ex * ex + ey * ey);
}

void over(std::uint8_t* p, Color c, float a) {
    if (a <= 0.0f) return;
    const int k = int(std::min(a, 1.0f) * 256.0f + 0.5f);
    p[0] = std::uint8_t(p[0] + (((int(c.r) - int(p[0])) * k) >> 8));
    p[1] = std::uint8_t(p[1] + (((int(c.g) - int(p[1])) * k) >> 8));
    p[2] = std::uint8_t(p[2] + (((int(c.b) - int(p[2])) * k) >> 8));
    p[3] = std::uint8_t(p[3] + (((255 - int(p[3])) * k) >> 8));
}

Area cross(const Area& a, const Area& b) { return {std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)}; }
Area join(const Area& a, const Area& b) { return {std::min(a.x0, b.x0), std::min(a.y0, b.y0), std::max(a.x1, b.x1), std::max(a.y1, b.y1)}; }

struct Key {
    std::uint64_t v = 0x9e3779b97f4a7c15ull;
    Key& word(std::uint64_t w) {
        v = (v ^ w) * 0xff51afd7ed558ccdull;
        v ^= v >> 32;
        return *this;
    }
    Key& num(float f) {
        std::uint32_t w = 0;
        std::memcpy(&w, &f, 4);
        return word(w);
    }
    Key& nums(std::initializer_list<float> list) {
        for (float f : list) num(f);
        return *this;
    }
    Key& rect(Rect r) { return nums({r.x, r.y, r.w, r.h}); }
    Key& color(Color c) { return word(std::uint64_t(c.r) | std::uint64_t(c.g) << 8 | std::uint64_t(c.b) << 16); }
    Key& bytes(const void* p, std::size_t n) {
        const std::uint8_t* b = static_cast<const std::uint8_t*>(p);
        word(n);
        for (; n >= 8; n -= 8, b += 8) {
            std::uint64_t w = 0;
            std::memcpy(&w, b, 8);
            word(w);
        }
        std::uint64_t w = 0;
        std::memcpy(&w, b, n);
        return word(w);
    }
};

template <class F>
void each(std::vector<std::uint8_t>& rgba, int w, const Area& a, F&& f) {
    for (int y = a.y0; y < a.y1; ++y) {
        std::uint8_t* p = rgba.data() + (std::size_t(y) * std::size_t(w) + std::size_t(a.x0)) * 4;
        for (int x = a.x0; x < a.x1; ++x, p += 4) f(p, float(x) + 0.5f, float(y) + 0.5f);
    }
}

}

Rect inset(Rect r, float d) { return {r.x + d, r.y + d, std::max(0.0f, r.w - 2 * d), std::max(0.0f, r.h - 2 * d)}; }

Rect meet(Rect a, Rect b) {
    const float x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
    return {x0, y0, std::max(0.0f, std::min(a.x + a.w, b.x + b.w) - x0), std::max(0.0f, std::min(a.y + a.h, b.y + b.h) - y0)};
}

bool holds(Rect r, float x, float y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

std::uint32_t next_code(const std::string& s, std::size_t& at) {
    const unsigned char c = static_cast<unsigned char>(s[at++]);
    if (c < 0x80) return c;
    int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
    std::uint32_t v = more == 3 ? c & 7u : more == 2 ? c & 15u : c & 31u;
    if (!more) return ' ';
    for (; more > 0 && at < s.size() && (static_cast<unsigned char>(s[at]) & 0xc0) == 0x80; --more) v = (v << 6) | (static_cast<unsigned char>(s[at++]) & 63u);
    return v;
}

std::string upper(std::string s) {
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    return s;
}

Canvas::Canvas() : threads_(std::clamp(int(std::thread::hardware_concurrency()), 1, 4)) {}

bool Canvas::resize(int w, int h) {
    if (w == w_ && h == h_) return false;
    w_ = w;
    h_ = h;
    ground_.clear();
    pixels_.clear();
    planets_.clear();
    glyphs_.clear();
    fresh_ = true;
    return true;
}

void Canvas::set_font(Font f) {
    font_ = std::move(f);
    fresh_ = true;
}

void Canvas::parallel(int jobs, bool alone, const std::function<void(int)>& job) const {
    const int n = alone || full_ ? 1 : std::min(threads_, jobs);
    std::atomic<int> next{0};
    const auto work = [&] {
        for (int i = next++; i < jobs; i = next++) job(i);
    };
    std::vector<std::thread> crew;
    try {
        for (int i = 1; i < n; ++i) crew.emplace_back(work);
    } catch (const std::exception&) {
    }
    work();
    for (std::thread& t : crew) t.join();
}

void Canvas::begin(std::vector<std::uint8_t>* direct) {
    direct_ = direct;
    ops_.clear();
}

void Canvas::add(Op op) {
    if (op.area.empty()) return;
    if (!direct_) {
        ops_.push_back(std::move(op));
        return;
    }
    if (kind_ == Ground::Clear) premultiply(*direct_, op.area);
    op.run(*direct_, op.area);
    if (kind_ == Ground::Clear) straighten(*direct_, *direct_, op.area);
}

void Canvas::change_ground(Ground g, std::uint64_t key) {
    if (g == kind_ && key == ground_key_) return;
    kind_ = g;
    ground_key_ = key;
    ground_.clear();
    shown_.clear();
    fresh_ = true;
}

void Canvas::set_clear() { change_ground(Ground::Clear, 0); }

void Canvas::set_ground(const PaintImage& picture) {
    if (!picture.ok()) return set_clear();
    change_ground(Ground::Picture, Key().word(std::uint64_t(picture.w) << 32 | picture.h).bytes(picture.rgba->data(), std::size_t(picture.w) * picture.h * 4).v);
    if (!ground_.empty()) return;
    std::vector<Op> kept;
    std::vector<std::uint8_t>* const direct = direct_;
    kept.swap(ops_);
    direct_ = nullptr;
    std::vector<std::uint8_t> px(std::size_t(w_) * std::size_t(h_) * 4, 0);
    Pen(*this, true, 1.0f).image({0, 0, float(w_), float(h_)}, picture, true);
    parallel((h_ + 31) / 32, false, [&](int band) {
        const Area part{0, band * 32, w_, std::min(h_, band * 32 + 32)};
        for (const Op& op : ops_) op.run(px, part);
    });
    for (std::size_t i = 3; i < px.size(); i += 4) px[i] = 255;
    ground_ = std::move(px);
    ops_.swap(kept);
    direct_ = direct;
}

void Canvas::premultiply(std::vector<std::uint8_t>& rgba, const Area& a) const {
    for (int y = a.y0; y < a.y1; ++y) {
        std::uint8_t* p = &rgba[(std::size_t(y) * std::size_t(w_) + std::size_t(a.x0)) * 4];
        for (int x = a.x0; x < a.x1; ++x, p += 4)
            if (p[3] != 255)
                for (int k = 0; k < 3; ++k) p[k] = std::uint8_t((p[k] * p[3] + 127) / 255);
    }
}

void Canvas::straighten(const std::vector<std::uint8_t>& from, std::vector<std::uint8_t>& to, const Area& a) const {
    for (int y = a.y0; y < a.y1; ++y) {
        const std::size_t at = (std::size_t(y) * std::size_t(w_) + std::size_t(a.x0)) * 4;
        const std::uint8_t* p = &from[at];
        std::uint8_t* q = &to[at];
        for (int x = a.x0; x < a.x1; ++x, p += 4, q += 4) {
            const int alpha = p[3];
            if (alpha == 255 || alpha == 0) {
                std::memcpy(q, p, 4);
                continue;
            }
            for (int k = 0; k < 3; ++k) q[k] = std::uint8_t(std::min(255, (p[k] * 255 + alpha / 2) / alpha));
            q[3] = std::uint8_t(alpha);
        }
    }
}

void Canvas::make_ground() {
    if (!ground_.empty()) return;
    if (kind_ != Ground::Stars) {
        ground_.assign(std::size_t(w_) * std::size_t(h_) * 4, 0);
        return;
    }
    ground_.resize(std::size_t(w_) * std::size_t(h_) * 4);
    const float s = float(h_) / 900.0f;
    std::vector<float> haze(std::size_t(w_ / 8 + 2) * std::size_t(h_ / 8 + 2));
    for (int y = 0; y < h_ / 8 + 2; ++y)
        for (int x = 0; x < w_ / 8 + 2; ++x) haze[std::size_t(y) * std::size_t(w_ / 8 + 2) + std::size_t(x)] = cloud(float(x * 8) / (330 * s), float(y * 8) / (330 * s), 5);
    const float cell = 60.0f * s;
    parallel((h_ + 63) / 64, false, [&](int band) {
        for (int y = band * 64; y < std::min(h_, band * 64 + 64); ++y)
            for (int x = 0; x < w_; ++x) {
                const std::size_t row = std::size_t(w_ / 8 + 2), at = std::size_t(y / 8) * row + std::size_t(x / 8);
                const float tx = float(x % 8) / 8.0f, ty = float(y % 8) / 8.0f;
                const float n = lerp(lerp(haze[at], haze[at + 1], tx), lerp(haze[at + row], haze[at + row + 1], tx), ty);
                Color c = mix(kGroundTop, kGroundLow, float(y) / float(h_));
                c = mix(c, {22, 58, 104}, 0.55f * clamp01((n - 0.42f) * 2.2f));
                const float gx = std::fmod(float(x), cell), gy = std::fmod(float(y), cell);
                if (gx < 1.0f || gy < 1.0f) c = mix(c, kCyan, 0.05f);
                if (hash(x, y, 9) > 0.9994f) c = mix(c, kIce, 0.25f + 0.5f * hash(x, y, 4));
                std::uint8_t* p = &ground_[(std::size_t(y) * std::size_t(w_) + std::size_t(x)) * 4];
                p[0] = c.r;
                p[1] = c.g;
                p[2] = c.b;
                p[3] = 255;
            }
    });
}

void Canvas::ground(std::vector<std::uint8_t>& rgba) {
    make_ground();
    std::memcpy(rgba.data(), ground_.data(), ground_.size());
}

void Canvas::compare() {
    damage_.clear();
    const Area whole{0, 0, w_, h_};
    if (fresh_ || full_ || pixels_.size() != ground_.size()) {
        damage_.push_back(whole);
        return;
    }
    std::unordered_map<std::uint64_t, int> old_left, new_left;
    for (const auto& b : before_) ++old_left[b.second];
    std::vector<std::uint64_t> kept_new, kept_old;
    for (const Op& op : ops_) {
        const auto it = old_left.find(op.key);
        if (it != old_left.end() && it->second > 0) {
            --it->second;
            ++new_left[op.key];
            kept_new.push_back(op.key);
        } else {
            damage_.push_back(op.area);
        }
    }
    for (const auto& b : before_) {
        const auto it = new_left.find(b.second);
        if (it != new_left.end() && it->second > 0) {
            --it->second;
            kept_old.push_back(b.second);
        } else {
            damage_.push_back(b.first);
        }
    }
    if (kept_new != kept_old) {
        damage_.assign(1, whole);
        return;
    }
    for (std::size_t i = 0; i < damage_.size(); ++i)
        for (std::size_t j = i + 1; j < damage_.size();) {
            const Area both = join(damage_[i], damage_[j]);
            if (both.size() * 4 <= (damage_[i].size() + damage_[j].size()) * 5) {
                damage_[i] = both;
                damage_[j] = damage_.back();
                damage_.pop_back();
                j = i + 1;
            } else {
                ++j;
            }
        }
}

void Canvas::replay(const std::vector<Area>& areas) {
    bool alone = false;
    for (const Op& op : ops_) alone = alone || op.alone;
    std::vector<Area> jobs;
    for (const Area& a : areas) {
        const int step = alone || full_ ? h_ : 64;
        for (int y = a.y0; y < a.y1; y += step) jobs.push_back({a.x0, y, a.x1, std::min(a.y1, y + step)});
    }
    for (std::size_t i = 0; i + 1 < jobs.size(); ++i)
        for (std::size_t j = i + 1; j < jobs.size(); ++j)
            if (!cross(jobs[i], jobs[j]).empty()) alone = true;
    parallel(int(jobs.size()), alone, [&](int i) {
        const Area& part = jobs[std::size_t(i)];
        const std::size_t row = std::size_t(part.x1 - part.x0) * 4;
        for (int y = part.y0; y < part.y1; ++y) {
            const std::size_t at = (std::size_t(y) * std::size_t(w_) + std::size_t(part.x0)) * 4;
            std::memcpy(&pixels_[at], &ground_[at], row);
        }
        for (const Op& op : ops_) {
            const Area c = cross(op.area, part);
            if (!c.empty()) op.run(pixels_, c);
        }
    });
}

void Canvas::end(std::vector<std::uint8_t>& rgba) {
    if (direct_) {
        direct_ = nullptr;
        damage_.assign(1, {0, 0, w_, h_});
        return;
    }
    make_ground();
    compare();
    pixels_.resize(ground_.size());
    replay(damage_);
    before_.clear();
    for (const Op& op : ops_) before_.emplace_back(op.area, op.key);
    ops_.clear();
    fresh_ = false;
    if (kind_ != Ground::Clear) {
        rgba = pixels_;
        return;
    }
    shown_.resize(pixels_.size());
    std::vector<Area> bands;
    for (const Area& a : damage_)
        for (int y = a.y0; y < a.y1; y += 64) bands.push_back({a.x0, y, a.x1, std::min(a.y1, y + 64)});
    parallel(int(bands.size()), damage_.size() > 1, [&](int i) { straighten(pixels_, shown_, bands[std::size_t(i)]); });
    rgba = shown_;
}

Pen::Pen(Canvas& canvas, bool on, float px_per_dp)
    : clip{0, 0, float(canvas.width()), float(canvas.height())}, dp(px_per_dp), canvas_(canvas), on_(on) {
    u = std::min(clip.w / 1600.0f, clip.h / 900.0f);
    tap = std::max(kTapDp * dp, 50.0f * u);
    body = std::max(22.0f * u, 14.0f * dp);
    small = std::max(18.0f * u, 12.0f * dp);
    head = std::max(27.0f * u, 17.0f * dp);
    title = std::max(38.0f * u, 22.0f * dp);
    gap = std::max(14.0f * u, 7.0f * dp);
}

Area Pen::area_of(Rect r) const {
    const Rect c = meet(r, clip);
    if (c.w <= 0.0f || c.h <= 0.0f) return {};
    return {std::max(0, int(std::floor(c.x))), std::max(0, int(std::floor(c.y))), std::min(canvas_.w_, int(std::ceil(c.x + c.w))), std::min(canvas_.h_, int(std::ceil(c.y + c.h)))};
}

void Pen::put(Area area, std::uint64_t key, bool alone, Canvas::Run run) const {
    if (area.empty()) return;
    Key k;
    k.word(key).word(std::uint64_t(std::uint32_t(area.x0)) << 32 | std::uint32_t(area.y0)).word(std::uint64_t(std::uint32_t(area.x1)) << 32 | std::uint32_t(area.y1));
    canvas_.add({area, k.v, alone, std::move(run)});
}

void Pen::fill(Rect r, Color c, float a) const {
    if (!on_) return;
    put(area_of(r), Key().word(1).rect(r).color(c).num(a).v, false, [w = canvas_.w_, r, c, a](std::vector<std::uint8_t>& rgba, const Area& part) {
        const auto soft = [&](std::uint8_t* p, float x, float y) {
            over(p, c, a * clamp01(std::min(x - r.x, r.x + r.w - x) + 0.5f) * clamp01(std::min(y - r.y, r.y + r.h - y) + 0.5f));
        };
        const Area inner = cross(part, {int(std::ceil(r.x)) + 1, int(std::ceil(r.y)) + 1, int(std::floor(r.x + r.w)) - 1, int(std::floor(r.y + r.h)) - 1});
        if (inner.empty()) return each(rgba, w, part, soft);
        each(rgba, w, {part.x0, part.y0, part.x1, inner.y0}, soft);
        each(rgba, w, {part.x0, inner.y1, part.x1, part.y1}, soft);
        each(rgba, w, {part.x0, inner.y0, inner.x0, inner.y1}, soft);
        each(rgba, w, {inner.x1, inner.y0, part.x1, inner.y1}, soft);
        if (a > 0.0f) each(rgba, w, inner, [k = int(std::min(a, 1.0f) * 256.0f + 0.5f), c](std::uint8_t* p, float, float) {
            p[0] = std::uint8_t((p[0] * (256 - k) + c.r * k) >> 8);
            p[1] = std::uint8_t((p[1] * (256 - k) + c.g * k) >> 8);
            p[2] = std::uint8_t((p[2] * (256 - k) + c.b * k) >> 8);
            p[3] = std::uint8_t((p[3] * (256 - k) + 255 * k) >> 8);
        });
    });
}

void Pen::rule(float x, float y, float w, Color c, float a) const {
    if (!on_) return;
    const Rect r{x, std::round(y), w, std::max(1.0f, std::round(1.5f * u))};
    put(area_of(r), Key().word(2).rect(r).color(c).num(a).v, false, [wide = canvas_.w_, x, w, c, a](std::vector<std::uint8_t>& rgba, const Area& part) {
        each(rgba, wide, part, [&](std::uint8_t* p, float px, float) { over(p, c, a * (1.0f - 0.85f * clamp01((px - x) / std::max(1.0f, w)))); });
    });
}

void Pen::stroke(float ax, float ay, float bx, float by, float width, Color c, float a) const {
    if (!on_) return;
    const float pad = width * 0.5f + 1.0f;
    const Rect r{std::min(ax, bx) - pad, std::min(ay, by) - pad, std::abs(ax - bx) + 2 * pad, std::abs(ay - by) + 2 * pad};
    put(area_of(r), Key().word(3).nums({ax, ay, bx, by, width, a}).color(c).v, false, [=, w = canvas_.w_](std::vector<std::uint8_t>& rgba, const Area& part) {
        each(rgba, w, part, [&](std::uint8_t* p, float x, float y) { over(p, c, a * clamp01(width * 0.5f - segment_distance(ax, ay, bx, by, x, y) + 0.5f)); });
    });
}

void Pen::shape(const std::vector<std::pair<float, float>>& points, float width, Color edge, float edge_alpha, Color face, float face_alpha) const {
    if (!on_ || points.size() < 3) return;
    float x0 = 1e18f, y0 = 1e18f, x1 = -1e18f, y1 = -1e18f;
    Key k;
    k.word(4).color(edge).color(face).nums({width, edge_alpha, face_alpha});
    for (const auto& p : points) {
        x0 = std::min(x0, p.first), x1 = std::max(x1, p.first);
        y0 = std::min(y0, p.second), y1 = std::max(y1, p.second);
        k.nums({p.first, p.second});
    }
    const float reach = width * 4.0f, pad = reach + 1.0f;
    put(area_of({x0 - pad, y0 - pad, x1 - x0 + 2 * pad, y1 - y0 + 2 * pad}), k.v, false, [=, w = canvas_.w_](std::vector<std::uint8_t>& rgba, const Area& part) {
        each(rgba, w, part, [&](std::uint8_t* p, float x, float y) {
            float d = 1e18f;
            bool in = false;
            for (std::size_t i = 0, j = points.size() - 1; i < points.size(); j = i++) {
                const auto &a = points[i], &b = points[j];
                d = std::min(d, segment_distance(a.first, a.second, b.first, b.second, x, y));
                if ((a.second > y) != (b.second > y) && x < (b.first - a.first) * (y - a.second) / (b.second - a.second) + a.first) in = !in;
            }
            const float inner = clamp01((in ? d : -d) + 0.5f);
            over(p, face, face_alpha * inner);
            if (d < reach) {
                const float g = 1.0f - d / reach;
                over(p, edge, edge_alpha * 0.35f * g * g);
            }
            over(p, edge, edge_alpha * clamp01(width * 0.5f - d + 0.5f));
        });
    });
}

void Pen::plate(Rect r, float cut, Color top, Color low, Color edge, float edge_alpha, float glow, float alpha) const {
    if (!on_) return;
    const float wide = std::max(1.0f, 1.6f * u), reach = 9.0f * u;
    put(area_of(r), Key().word(5).rect(r).nums({cut, edge_alpha, glow, alpha}).color(top).color(low).color(edge).v, false,
        [=, w = canvas_.w_](std::vector<std::uint8_t>& rgba, const Area& part) {
            const int x0 = part.x0, y0 = part.y0, x1 = part.x1, y1 = part.y1;
            const auto dot = [&](std::uint8_t* p, float x, float y, Color face) {
                const float ax = x - r.x, ay = y - r.y, bx = r.x + r.w - x, by = r.y + r.h - y;
                float d = std::min(std::min(ax, bx), std::min(ay, by));
                if (ax + ay < cut * 2 + reach) d = std::min(d, (ax + ay - cut) * 0.7071f);
                if (bx + by < cut * 2 + reach) d = std::min(d, (bx + by - cut) * 0.7071f);
                if (d <= -0.5f) return;
                const float in = clamp01(d + 0.5f);
                over(p, face, in * alpha);
                if (glow > 0.0f && d < reach) {
                    const float g = 1.0f - d / reach;
                    over(p, edge, in * glow * g * g);
                }
                const float rim = in * clamp01(wide + 0.5f - d);
                over(p, ay < by ? mix(edge, kIce, 0.25f) : edge, rim * edge_alpha);
                if (d >= wide && d < wide * 2.2f && ay < by) over(p, kIce, 0.06f);
            };
            const float band = std::max(reach, wide * 2.2f) + 1.0f, corner = cut * 1.5f + reach * 1.5f + 2.0f;
            for (int y = y0; y < y1; ++y) {
                const float fy = float(y) + 0.5f, ay = fy - r.y, by = r.y + r.h - fy;
                const Color face = mix(top, low, clamp01(ay / r.h));
                int a = x1, b = x1;
                if (ay > band && by > band) {
                    a = std::clamp(int(std::ceil(r.x + (ay < corner * 2 ? corner * 2 : band))), x0, x1);
                    b = std::clamp(int(std::floor(r.x + r.w - (by < corner * 2 ? corner * 2 : band))), a, x1);
                }
                std::uint8_t* p = rgba.data() + (std::size_t(y) * std::size_t(w) + std::size_t(x0)) * 4;
                for (int x = x0; x < a; ++x, p += 4) dot(p, float(x) + 0.5f, fy, face);
                const int k = int(std::min(alpha, 1.0f) * 256.0f + 0.5f), rest = 256 - k, fr = face.r * k, fg = face.g * k, fb = face.b * k, fa = 255 * k;
                for (int x = a; x < b; ++x, p += 4) {
                    p[0] = std::uint8_t((p[0] * rest + fr) >> 8);
                    p[1] = std::uint8_t((p[1] * rest + fg) >> 8);
                    p[2] = std::uint8_t((p[2] * rest + fb) >> 8);
                    p[3] = std::uint8_t((p[3] * rest + fa) >> 8);
                }
                for (int x = b; x < x1; ++x, p += 4) dot(p, float(x) + 0.5f, fy, face);
            }
        });
}

const Canvas::Glyph& Pen::glyph(std::uint32_t code, float px, bool strong, int phase) const {
    const Letter s = letter_of(code);
    const std::uint32_t key = (std::uint32_t(static_cast<unsigned char>(s.stroke->c)) << 4) | (s.dots ? 8u : 0u) | (strong ? 4u : 0u) | std::uint32_t(phase);
    const auto [it, fresh] = canvas_.glyphs_.try_emplace({key, int(px * 4.0f + 0.5f)});
    Canvas::Glyph& g = it->second;
    if (!fresh) return g;
    const float k = px * kCap / 6.0f, wide = std::max(1.25f, px * (strong ? 0.115f : 0.078f)), pad = wide * 0.5f + 1.0f;
    g.x = -int(std::ceil(pad));
    g.y = -int(std::ceil(pad + 2.0f * k));
    g.w = int(std::ceil(float(s.stroke->width) * k + pad + 1.0f)) - g.x + 1;
    g.h = int(std::ceil(8.0f * k + pad)) - g.y + 1;
    std::vector<std::array<float, 4>> segs;
    const float shift = float(phase) * 0.25f;
    float ox = 0, oy = 0;
    bool open = false;
    for (const char* p = s.stroke->path; *p;) {
        if (*p == ',' || *p == ' ') {
            if (*p == ',') open = false;
            ++p;
            continue;
        }
        const float x = float(p[0] - '0') * k + shift, y = float(p[1] - '0') * k;
        if (open) segs.push_back({ox, oy, x, y});
        ox = x;
        oy = y;
        open = true;
        p += 2;
    }
    if (s.dots) {
        const float c = float(s.stroke->width) * 0.5f * k + shift, y = s.stroke->c >= 'a' ? 0.2f * k : -1.5f * k;
        segs.push_back({c - k, y, c - k, y});
        segs.push_back({c + k, y, c + k, y});
    }
    g.cover.resize(std::size_t(g.w) * std::size_t(g.h));
    for (int y = 0; y < g.h; ++y)
        for (int x = 0; x < g.w; ++x) {
            float d = 1e9f;
            for (const auto& q : segs) d = std::min(d, segment_distance(q[0], q[1], q[2], q[3], float(x + g.x) + 0.5f, float(y + g.y) + 0.5f));
            g.cover[std::size_t(y) * std::size_t(g.w) + std::size_t(x)] = std::uint8_t(255.0f * clamp01(wide * 0.5f - d + 0.5f));
        }
    return g;
}
float Pen::width(const std::string& s, float px, bool strong) const { return canvas_.font_.ok() ? canvas_.font_.width(s, px, strong) : own_width(s, px); }

void Pen::text(float x, float y, const std::string& s, float px, Color c, bool strong, float alpha) const {
    if (!on_ || s.empty() || y > clip.y + clip.h || y + px * 1.5f < clip.y) return;
    Key k;
    k.word(strong ? 6 : 7).nums({x, y, px, alpha}).color(c).bytes(s.data(), s.size());
    const Area room{std::max(0, int(clip.x)), std::max(0, int(clip.y)), std::min(canvas_.w_, int(clip.x + clip.w)), std::min(canvas_.h_, int(clip.y + clip.h))};
    if (canvas_.font_.ok()) {
        const Area box{int(std::floor(x - px)), int(std::floor(y - px)), int(std::ceil(x + width(s, px, strong) + px)), int(std::ceil(y + px * 2.5f))};
        put(cross(room, box), k.v, true, [canvas = &canvas_, s, x, y, px, strong, c, alpha](std::vector<std::uint8_t>& rgba, const Area& part) {
            PaintTarget target;
            target.rgba = &rgba;
            target.w = std::uint32_t(canvas->w_);
            target.h = std::uint32_t(canvas->h_);
            target.clip_x0 = part.x0;
            target.clip_y0 = part.y0;
            target.clip_x1 = part.x1;
            target.clip_y1 = part.y1;
            canvas->font_.draw(target, s, x, y, px, strong, c, alpha);
        });
        return;
    }
    struct Spot {
        const Canvas::Glyph* glyph;
        int x, y;
    };
    std::vector<Spot> spots;
    Area box{1 << 30, 1 << 30, -(1 << 30), -(1 << 30)};
    const float k6 = px * kCap / 6.0f;
    const int top = int(std::lround(y + px * 0.32f));
    for (std::size_t at = 0; at < s.size();) {
        const std::uint32_t code = next_code(s, at);
        const Letter letter = letter_of(code);
        if (!letter.stroke) {
            x += (kBlank + kAdvance) * k6;
            continue;
        }
        const int quarter = int(std::floor(x * 4.0f + 0.5f)), whole = quarter >> 2;
        const Canvas::Glyph& g = glyph(code, px, strong, quarter & 3);
        const Spot spot{&g, whole + g.x, top + g.y};
        spots.push_back(spot);
        box = join(box, {spot.x, spot.y, spot.x + g.w, spot.y + g.h});
        x += (float(letter.stroke->width) + kAdvance) * k6;
    }
    if (spots.empty()) return;
    put(cross(room, box), k.v, false, [w = canvas_.w_, spots = std::move(spots), c, alpha](std::vector<std::uint8_t>& rgba, const Area& part) {
        for (const Spot& at : spots) {
            const Canvas::Glyph& g = *at.glyph;
            const int from = std::max(0, part.x0 - at.x), to = std::min(g.w, part.x1 - at.x);
            for (int row = std::max(0, part.y0 - at.y); row < std::min(g.h, part.y1 - at.y); ++row)
                for (int col = from; col < to; ++col) {
                    const std::uint8_t a = g.cover[std::size_t(row) * std::size_t(g.w) + std::size_t(col)];
                    if (a) over(rgba.data() + (std::size_t(at.y + row) * std::size_t(w) + std::size_t(at.x + col)) * 4, c, alpha * float(a) / 255.0f);
                }
        }
    });
}

std::string Pen::fit(const std::string& s, float px, bool strong, float room) const {
    if (width(s, px, strong) <= room) return s;
    std::string cut = s;
    while (!cut.empty()) {
        while (!cut.empty() && (static_cast<unsigned char>(cut.back()) & 0xc0) == 0x80) cut.pop_back();
        if (!cut.empty()) cut.pop_back();
        while (!cut.empty() && cut.back() == ' ') cut.pop_back();
        if (width(cut + "...", px, strong) <= room) return cut + "...";
    }
    return {};
}
float Pen::line_of(float px) { return std::round(px * 1.36f); }

void Pen::text_in(Rect r, const std::string& s, float px, Color c, bool strong, float along) const {
    const std::string shown = fit(s, px, strong, r.w);
    text(r.x + (r.w - width(shown, px, strong)) * along, centred(r, px), shown, px, c, strong);
}

std::vector<std::string> Pen::wrap(const std::string& s, float px, bool strong, float room) const {
    std::vector<std::string> out;
    std::string line, word;
    const auto take = [&] {
        if (word.empty()) return;
        const std::string next = line.empty() ? word : line + " " + word;
        if (!line.empty() && width(next, px, strong) > room) {
            out.push_back(line);
            line = word;
        } else {
            line = next;
        }
        word.clear();
    };
    for (char c : s + "\n") {
        if (c != ' ' && c != '\n') {
            word += c;
            continue;
        }
        take();
        if (c == '\n') {
            out.push_back(line);
            line.clear();
        }
    }
    while (!out.empty() && out.back().empty()) out.pop_back();
    for (std::string& l : out) l = fit(l, px, strong, room);
    return out;
}
float Pen::paragraph(float x, float y, float w, const std::string& s, float px, Color c, bool strong) const {
    for (const std::string& l : wrap(s, px, strong, w)) {
        text(x, y, l, px, c, strong);
        y += line_of(px);
    }
    return y;
}

void Pen::image(Rect r, const PaintImage& img, bool cover, float alpha, float cut, std::uint64_t known) const {
    if (!on_ || !img.ok() || r.w < 1 || r.h < 1) return;
    const float sx = float(img.w) / r.w, sy = float(img.h) / r.h;
    const float s = cover ? std::min(sx, sy) : std::max(sx, sy);
    const float ox = float(img.w) * 0.5f - (r.x + r.w * 0.5f) * s, oy = float(img.h) * 0.5f - (r.y + r.h * 0.5f) * s;
    const int n = std::clamp(int(std::ceil(s)), 1, 6);
    Key k;
    k.word(8).rect(r).nums({alpha, cut}).word(cover).word(std::uint64_t(img.w) << 32 | img.h);
    if (known) k.word(known);
    else k.bytes(img.rgba->data(), std::size_t(img.w) * img.h * 4);
    put(area_of(r), k.v, false, [=, w = canvas_.w_](std::vector<std::uint8_t>& rgba, const Area& part) {
        const std::uint8_t* data = img.rgba->data();
        const auto pixel = [&](int x, int y) {
            x = std::clamp(x, 0, int(img.w) - 1);
            y = std::clamp(y, 0, int(img.h) - 1);
            return data + (std::size_t(y) * img.w + std::size_t(x)) * 4;
        };
        each(rgba, w, part, [&](std::uint8_t* p, float x, float y) {
            const float corner = cut > 0.0f ? clamp01((std::min(x - r.x + y - r.y, r.x + r.w - x + r.y + r.h - y) - cut) * 0.7071f + 0.5f) : 1.0f;
            if (corner <= 0.0f) return;
            float sum[4] = {0, 0, 0, 0};
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i) {
                    const float fx = (x + (float(i) + 0.5f) / float(n) - 0.5f) * s + ox - 0.5f, fy = (y + (float(j) + 0.5f) / float(n) - 0.5f) * s + oy - 0.5f;
                    if (fx < -0.5f || fy < -0.5f || fx > float(img.w) - 0.5f || fy > float(img.h) - 0.5f) continue;
                    const int ix = int(std::floor(fx)), iy = int(std::floor(fy));
                    const float tx = fx - float(ix), ty = fy - float(iy);
                    for (int k = 0; k < 4; ++k) {
                        const std::uint8_t* q = pixel(ix + (k & 1), iy + (k >> 1));
                        const float share = ((k & 1) ? tx : 1 - tx) * ((k >> 1) ? ty : 1 - ty) * float(q[3]);
                        sum[0] += share * q[0];
                        sum[1] += share * q[1];
                        sum[2] += share * q[2];
                        sum[3] += share;
                    }
                }
            if (sum[3] <= 0) return;
            const Color c{std::uint8_t(sum[0] / sum[3]), std::uint8_t(sum[1] / sum[3]), std::uint8_t(sum[2] / sum[3])};
            over(p, c, corner * alpha * sum[3] / (255.0f * float(n * n)));
        });
    });
}

void Pen::planet(Rect r, std::int32_t id) const {
    if (!on_) return;
    const int side = int(std::min(r.w, r.h));
    if (side < 4) return;
    auto [it, fresh] = canvas_.planets_.try_emplace({id, side});
    std::vector<std::uint8_t>& px = it->second;
    if (fresh) {
        static const Color tones[][2] = {{{36, 74, 120}, {142, 198, 220}}, {{96, 58, 44}, {222, 168, 118}}, {{44, 84, 72}, {168, 208, 150}},
                                              {{72, 60, 104}, {188, 172, 224}}, {{78, 88, 102}, {206, 216, 226}}, {{110, 42, 38}, {244, 150, 92}}};
        const auto& tone = tones[std::size_t(id) % 6];
        px.assign(std::size_t(side) * std::size_t(side) * 4, 0);
        const float half = float(side) * 0.5f, rad = half * 0.86f;
        canvas_.parallel((side + 15) / 16, side < 64, [&, id = id](int band) {
            for (int y = band * 16; y < std::min(side, band * 16 + 16); ++y)
                for (int x = 0; x < side; ++x) {
                    const float dx = (float(x) + 0.5f - half) / rad, dy = (float(y) + 0.5f - half) / rad, d2 = dx * dx + dy * dy, d = std::sqrt(d2);
                    std::uint8_t* p = &px[(std::size_t(y) * std::size_t(side) + std::size_t(x)) * 4];
                    const float lit = clamp01(0.35f - 0.75f * (dx * 0.6f + dy * 0.6f));
                    const float cover = clamp01((1.0f - d) * rad + 0.5f);
                    const float halo = d > 1.0f ? std::exp(-(d - 1.0f) * 18.0f) * 0.55f * lit : 0.0f;
                    const float z = std::sqrt(std::max(0.0f, 1.0f - d2));
                    const float light = std::pow(clamp01(-0.52f * dx - 0.58f * dy + 0.62f * z), 0.8f);
                    const float bend = cloud(dx * 2.0f + 9.0f, dy * 2.0f + 4.0f, id * 7) * 1.6f;
                    const float land = cloud(dx * 2.1f / (0.45f + 0.55f * z) + bend + 40.0f, dy * 3.6f + bend * 0.6f + 20.0f, id * 13 + 3);
                    Color c = mix(tone[0], tone[1], clamp01((land - 0.3f) * 2.3f));
                    c = mix({2, 5, 12}, c, 0.05f + 0.95f * light);
                    c = mix(c, kCyan, std::pow(1.0f - z, 3.0f) * (0.15f + 0.6f * light));
                    const float a = std::max(cover, halo);
                    const Color o = cover > 0.0f ? mix(kCyan, c, cover) : kCyan;
                    p[0] = o.r;
                    p[1] = o.g;
                    p[2] = o.b;
                    p[3] = std::uint8_t(255.0f * a);
                }
        });
    }
    image({std::round(r.x + (r.w - float(side)) * 0.5f), std::round(r.y + (r.h - float(side)) * 0.5f), float(side), float(side)},
          {std::uint32_t(side), std::uint32_t(side), &px}, false, 1.0f, 0.0f, (std::uint64_t(std::uint32_t(id)) << 32) | 1u);
}

void Pen::diamond(float cx, float cy, float reach, Color edge, Color face) const {
    shape({{cx, cy - reach}, {cx + reach, cy}, {cx, cy + reach}, {cx - reach, cy}}, std::max(1.2f, 1.6f * u), edge, 1.0f, face, 1.0f);
}

void Pen::words(Rect r, const std::string& s, Color c) const {
    Pen part = *this;
    part.clip = meet(clip, r);
    const float px = std::clamp(r.h * 0.62f, small * 0.8f, body);
    const std::vector<std::string> l = wrap(s, px, false, r.w);
    float y = l.size() <= 1 ? centred(r, px) : r.y;
    for (const std::string& line : l) {
        part.text(r.x, y, line, px, c);
        y += line_of(px);
    }
}

void Pen::tooltip(const std::string& s, float x, float y, bool touch) const {
    if (!on_ || s.empty()) return;
    const float wide = float(canvas_.w_), high = float(canvas_.h_), pad = gap;
    const std::vector<std::string> l = wrap(s, small, false, std::min(520 * u + 60 * dp, wide * 0.5f));
    float w = 0;
    for (const std::string& line : l) w = std::max(w, width(line, small, false));
    Rect r{x + 18 * u, y + 22 * u, w + 2 * pad, line_of(small) * float(l.size()) + 1.4f * pad};
    if (touch) r.y = y - r.h - 44 * dp;
    if (r.y + r.h > high) r.y = y - r.h - 12 * u;
    r.x = std::max(4.0f, std::min(r.x, wide - r.w - 4));
    r.y = std::max(4.0f, r.y);
    plate(r, 9 * u, {20, 48, 84}, {8, 20, 40}, kCyan, 1.0f, 0.2f, 0.98f);
    float at = r.y + pad * 0.7f;
    for (const std::string& line : l) {
        text(r.x + pad, at, line, small, kIce);
        at += line_of(small);
    }
}

void Pen::emblem(Rect r, const std::string& name, Color c) const {
    const float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f, rad = std::min(r.w, r.h) * 0.36f;
    for (int i = 0; i < 6; ++i) {
        const float a = 1.0471976f * float(i) + 0.5235988f, b = a + 1.0471976f;
        stroke(cx + rad * std::cos(a), cy + rad * std::sin(a), cx + rad * std::cos(b), cy + rad * std::sin(b), std::max(1.2f, 2.0f * u), c, 0.7f);
    }
    std::size_t at = 0;
    if (!name.empty()) next_code(name, at);
    const std::string first = upper(name.substr(0, at));
    const float px = rad * 1.15f;
    text(cx - width(first, px, true) * 0.5f, cy - px * 0.67f, first, px, c, true);
}

}
