#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "omc/ui/layout.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::app::console {

struct Color {
    std::uint8_t r = 255, g = 255, b = 255;
};

struct Font {
    std::function<float(const std::string& text, float px, bool strong)> width;
    std::function<void(const ui::PaintTarget& target, const std::string& text, float x, float y, float px, bool strong, Color color, float alpha)> draw;
    bool ok() const { return width && draw; }
};

inline constexpr Color kPanelTop{17, 39, 68};
inline constexpr Color kPanelLow{6, 14, 29};
inline constexpr Color kWell{5, 12, 25};
inline constexpr Color kSteel{58, 104, 146};
inline constexpr Color kCyan{74, 206, 255};
inline constexpr Color kBlue{26, 112, 230};
inline constexpr Color kIce{226, 249, 255};
inline constexpr Color kText{176, 212, 236};
inline constexpr Color kDim{112, 148, 178};
inline constexpr Color kWarn{255, 193, 107};
inline constexpr Color kGood{122, 232, 178};
inline constexpr float kTapDp = 48.0f;

inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline Color mix(Color a, Color b, float t) {
    return {std::uint8_t(lerp(a.r, b.r, t) + 0.5f), std::uint8_t(lerp(a.g, b.g, t) + 0.5f), std::uint8_t(lerp(a.b, b.b, t) + 0.5f)};
}

ui::Rect inset(ui::Rect r, float d);
ui::Rect meet(ui::Rect a, ui::Rect b);
bool holds(ui::Rect r, float x, float y);
std::string upper(std::string s);
std::uint32_t next_code(const std::string& s, std::size_t& at);

struct Area {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool empty() const { return x1 <= x0 || y1 <= y0; }
    long long size() const { return empty() ? 0 : (long long)(x1 - x0) * (y1 - y0); }
};

class Canvas {
public:
    using Run = std::function<void(std::vector<std::uint8_t>& rgba, const Area& part)>;

    Canvas();

    bool resize(int w, int h);
    void set_font(Font f);
    const Font& font() const { return font_; }
    void set_threads(int n) { threads_ = n < 1 ? 1 : n; }
    void set_ground(const ui::PaintImage& picture);
    void set_clear();
    void set_full(bool on) { full_ = on; }

    int width() const { return w_; }
    int height() const { return h_; }

    void begin(std::vector<std::uint8_t>* direct);
    void ground(std::vector<std::uint8_t>& rgba);
    void end(std::vector<std::uint8_t>& rgba);
    void forget() { fresh_ = true; }

    const std::vector<Area>& damage() const { return damage_; }

private:
    friend class Pen;
    struct Glyph {
        int x = 0, y = 0, w = 0, h = 0;
        std::vector<std::uint8_t> cover;
    };
    struct Op {
        Area area;
        std::uint64_t key = 0;
        bool alone = false;
        Run run;
    };

    void add(Op op);
    enum class Ground : std::uint8_t { Stars, Clear, Picture };
    void make_ground();
    void premultiply(std::vector<std::uint8_t>& rgba, const Area& a) const;
    void straighten(const std::vector<std::uint8_t>& from, std::vector<std::uint8_t>& to, const Area& a) const;
    void change_ground(Ground g, std::uint64_t key);
    void compare();
    void replay(const std::vector<Area>& areas);
    void parallel(int jobs, bool alone, const std::function<void(int)>& job) const;

    int w_ = 0, h_ = 0;
    int threads_ = 1;
    bool full_ = false, fresh_ = true;
    Font font_;
    Ground kind_ = Ground::Stars;
    std::uint64_t ground_key_ = 0;
    std::vector<std::uint8_t> pixels_, ground_, shown_;
    std::vector<std::uint8_t>* direct_ = nullptr;
    std::vector<Op> ops_;
    std::vector<std::pair<Area, std::uint64_t>> before_;
    std::vector<Area> damage_;
    std::map<std::pair<std::uint32_t, int>, Glyph> glyphs_;
    std::map<std::pair<std::int32_t, int>, std::vector<std::uint8_t>> planets_;
};

class Pen {
public:
    Pen(Canvas& canvas, bool on, float px_per_dp);

    mutable ui::Rect clip;
    float u, tap, body, small, head, title, gap, dp;

    bool drawing() const { return on_; }

    void fill(ui::Rect r, Color c, float a) const;
    void rule(float x, float y, float w, Color c, float a) const;
    void plate(ui::Rect r, float cut, Color top, Color low, Color edge, float edge_alpha, float glow = 0.0f, float alpha = 1.0f) const;
    void stroke(float ax, float ay, float bx, float by, float width, Color c, float a) const;
    void shape(const std::vector<std::pair<float, float>>& points, float width, Color edge, float edge_alpha, Color face, float face_alpha) const;
    void image(ui::Rect r, const ui::PaintImage& img, bool cover, float alpha = 1.0f, float cut = 0.0f, std::uint64_t known = 0) const;
    void planet(ui::Rect r, std::int32_t id) const;
    void diamond(float cx, float cy, float reach, Color edge, Color face) const;
    void words(ui::Rect r, const std::string& s, Color c) const;
    void tooltip(const std::string& s, float x, float y, bool touch) const;
    void emblem(ui::Rect r, const std::string& name, Color c) const;

    float width(const std::string& s, float px, bool strong) const;
    void text(float x, float y, const std::string& s, float px, Color c, bool strong = false, float alpha = 1.0f) const;
    void text_in(ui::Rect r, const std::string& s, float px, Color c, bool strong, float along) const;
    std::string fit(const std::string& s, float px, bool strong, float room) const;
    std::vector<std::string> wrap(const std::string& s, float px, bool strong, float room) const;
    float paragraph(float x, float y, float w, const std::string& s, float px, Color c, bool strong = false) const;
    float centred(ui::Rect r, float px) const { return r.y + (r.h - line_of(px)) * 0.5f; }
    static float line_of(float px);

private:
    const Canvas::Glyph& glyph(std::uint32_t code, float px, bool strong, int phase) const;
    void put(Area area, std::uint64_t key, bool alone, Canvas::Run run) const;
    Area area_of(ui::Rect r) const;

    Canvas& canvas_;
    bool on_;
};

}
