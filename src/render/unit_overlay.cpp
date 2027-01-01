#include "omc/render/project.hpp"
#include "omc/render/unit_overlay.hpp"
#include "omc/core/fixed.hpp"
#include "omc/sim/transport.hpp"
#include "omc/sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace omc::render {

namespace {

int g_dirty_y0 = 0;
int g_dirty_y1 = -1;

struct Color {
    uint8_t r, g, b, a;
};

constexpr Color kGreen{60, 220, 60, 255};
constexpr Color kRed{220, 60, 60, 255};

void blend(std::vector<uint8_t>& buf, uint32_t w, uint32_t h, int x, int y,
           const Color& c) {
    if (x < 0 || y < 0 || x >= int(w) || y >= int(h)) return;
    if (y < g_dirty_y0) g_dirty_y0 = y;
    if (y > g_dirty_y1) g_dirty_y1 = y;
    const size_t i = (size_t(y) * size_t(w) + size_t(x)) * 4;
    const int a = c.a;
    const int ia = 255 - a;
    buf[i + 0] = uint8_t((int(c.r) * a + int(buf[i + 0]) * ia) / 255);
    buf[i + 1] = uint8_t((int(c.g) * a + int(buf[i + 1]) * ia) / 255);
    buf[i + 2] = uint8_t((int(c.b) * a + int(buf[i + 2]) * ia) / 255);
    buf[i + 3] = uint8_t(a + int(buf[i + 3]) * ia / 255);
}

void blend(StatusLayer& layer, uint32_t, uint32_t, int x, int y, const Color& c) {
    if (x < 0 || y < 0 || x >= layer.width() || y >= layer.height()) return;
    uint8_t* p = layer.at(x, y);
    const int a = c.a, ia = 255 - a;
    p[0] = uint8_t((int(c.r) * a + int(p[0]) * ia) / 255);
    p[1] = uint8_t((int(c.g) * a + int(p[1]) * ia) / 255);
    p[2] = uint8_t((int(c.b) * a + int(p[2]) * ia) / 255);
    p[3] = uint8_t(a + int(p[3]) * ia / 255);
}

void fill_rect(std::vector<uint8_t>& buf, uint32_t w, uint32_t h, int x0, int y0,
               int x1, int y1, const Color& c) {
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) blend(buf, w, h, x, y, c);
}

void fill_rect(StatusLayer& layer, uint32_t w, uint32_t h, int x0, int y0, int x1, int y1, const Color& c) {
    if (c.a != 255) {
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) blend(layer, w, h, x, y, c);
        return;
    }
    x0 = std::max(x0, 0);
    y0 = std::max(y0, 0);
    x1 = std::min(x1, layer.width());
    y1 = std::min(y1, layer.height());
    const uint8_t px[4] = {c.r, c.g, c.b, 255};
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1;) {
            const int end = std::min(x1, (x / StatusLayer::kTileW + 1) * StatusLayer::kTileW);
            uint8_t* p = layer.at(x, y);
            for (; x < end; ++x, p += 4) std::memcpy(p, px, 4);
        }
}

void draw_ring(std::vector<uint8_t>& buf, uint32_t w, uint32_t h, int cx, int cy,
               int radius, const Color& c) {
    const int span = radius + 2;
    for (int dy = -span; dy <= span; ++dy) {
        for (int dx = -span; dx <= span; ++dx) {
            float d = std::sqrt(float(dx * dx + dy * dy));
            if (std::fabs(d - float(radius)) <= UnitOverlay::kRingThickness)
                blend(buf, w, h, cx + dx, cy + dy, c);
        }
    }
}

void draw_hp_bar(std::vector<uint8_t>& buf, uint32_t w, uint32_t h, int cx, int cy,
                 double frac) {
    if (frac < 0.0) frac = 0.0;
    if (frac > 1.0) frac = 1.0;
    const int total = UnitOverlay::kBarWidth;
    int green_w = int(std::lround(frac * double(total)));
    if (green_w < 0) green_w = 0;
    if (green_w > total) green_w = total;

    const int left = cx - total / 2;
    const int top = cy - UnitOverlay::kBarOffsetY - UnitOverlay::kBarHeight;
    const int bottom = top + UnitOverlay::kBarHeight;
    fill_rect(buf, w, h, left, top, left + green_w, bottom, kGreen);
    fill_rect(buf, w, h, left + green_w, top, left + total, bottom, kRed);
}

template <class Buf>
void draw_status_row(Buf& buf, uint32_t w, uint32_t h, int left, int top, double frac,
                     const Color& c, int segments, double trail = -1.0, int width = UnitOverlay::kStatusBarWidth,
                     const Color& kEmpty = Color{80, 80, 80, 255},
                     const Color& kBackground = Color{0, 0, 0, 255},
                     int height = UnitOverlay::kStatusBarHeight) {
    const int W = width, H = height;
    if (frac < 0.0) frac = 0.0;
    if (frac > 1.0) frac = 1.0;
    fill_rect(buf, w, h, left, top, left + W, top + H, kBackground);
    const int inner_w = W - 2, inner_h = H - 2;
    const int fill_w = int(std::lround(frac * double(inner_w)));
    fill_rect(buf, w, h, left + 1, top + 1, left + 1 + fill_w, top + 1 + inner_h, c);
    fill_rect(buf, w, h, left + 1 + fill_w, top + 1, left + 1 + inner_w, top + 1 + inner_h, kEmpty);
    if (trail > frac) {
        constexpr Color kReduction{255, 0, 0, 255};
        if (trail > 1.0) trail = 1.0;
        const int trail_w = int(std::lround(trail * double(inner_w)));
        fill_rect(buf, w, h, left + 1 + fill_w, top + 1, left + 1 + trail_w, top + 1 + inner_h, kReduction);
    }
    for (int s = 1; s < segments; ++s) {
        const int x = left + 1 + int(std::lround(double(inner_w) * double(s) / double(segments)));
        fill_rect(buf, w, h, x, top + 1, x + 1, top + 1 + inner_h, kBackground);
    }
}

template <class Buf>
void draw_shaded_row(Buf& buf, uint32_t w, uint32_t h, int left, int top, int width, double frac,
                     const Color& fill, const Color& empty, int segments, double trail, const Color& reduction,
                     int H = UnitOverlay::kStatusBarHeight) {
    constexpr Color kFrame{17, 18, 27, 255};
    if (H < 3) H = 3;
    std::vector<double> kShade(std::size_t(H - 2), 1.0);
    kShade.back() = 0.66;
    if (H - 2 >= 5) {
        kShade[0] = 0.82;
        kShade[1] = 1.04;
    } else if (H - 2 >= 2) {
        kShade[0] = 1.04;
    }
    if (frac < 0.0) frac = 0.0;
    if (frac > 1.0) frac = 1.0;
    fill_rect(buf, w, h, left, top, left + width, top + H, kFrame);
    const int inner_w = width - 4, ix = left + 2;
    const int fill_w = int(std::lround(frac * double(inner_w)));
    const int trail_w = trail > frac ? int(std::lround((trail > 1.0 ? 1.0 : trail) * double(inner_w))) : fill_w;
    static const bool kPartialCellOld = std::getenv("OMC_STATUS_PARTIAL_CELL_OLD") != nullptr;
    const bool cell_mix = !kPartialCellOld && segments > 1;
    auto shade = [](const Color& c, double k) {
        auto ch = [&](uint8_t v) { const double x = double(v) * k; return uint8_t(x > 255.0 ? 255.0 : x); };
        return Color{ch(c.r), ch(c.g), ch(c.b), 255};
    };
    for (int r = 0; r < H - 2; ++r) {
        const int y = top + 1 + r;
        fill_rect(buf, w, h, ix, y, ix + fill_w, y + 1, shade(fill, kShade[r]));
        fill_rect(buf, w, h, ix + fill_w, y, ix + trail_w, y + 1, shade(reduction, kShade[r]));
        fill_rect(buf, w, h, ix + trail_w, y, ix + inner_w, y + 1, shade(empty, kShade[r]));
        if (cell_mix) {
            const double covered = frac * double(segments);
            const int cell = std::min(segments, int(std::floor(covered)));
            const int x0 = ix + int(std::lround(double(inner_w) * double(cell) / double(segments)));
            fill_rect(buf, w, h, ix, y, x0, y + 1, shade(fill, kShade[r]));
            fill_rect(buf, w, h, x0, y, ix + inner_w, y + 1, shade(empty, kShade[r]));
            const double k = covered - double(cell);
            if (cell < segments && k > 0.0) {
                const int x1 = ix + int(std::lround(double(inner_w) * double(cell + 1) / double(segments)));
                auto mix = [&](uint8_t a, uint8_t b) { return uint8_t(std::lround(double(a) + (double(b) - double(a)) * k)); };
                const Color m{mix(empty.r, fill.r), mix(empty.g, fill.g), mix(empty.b, fill.b), 255};
                fill_rect(buf, w, h, x0, y, x1, y + 1, shade(m, kShade[r]));
            }
        }
    }
    for (int s = 1; s < segments; ++s) {
        const int x = ix + int(std::lround(double(inner_w) * double(s) / double(segments)));
        fill_rect(buf, w, h, x - 1, top + 1, x + 1, top + H - 1, kFrame);
    }
}

}

std::vector<uint8_t> UnitOverlay::render_status(const sim::World& w, const Mat4& mvp, uint32_t view_w,
                                                uint32_t view_h, const StatusBarOptions& o) const {
    std::vector<uint8_t> rgba;
    int y0 = 0, y1 = -1;
    render_status_into(rgba, y0, y1, w, mvp, view_w, view_h, o);
    return rgba;
}

void UnitOverlay::render_status_into(std::vector<uint8_t>& rgba, int& dirty_y0, int& dirty_y1, const sim::World& w,
                                     const Mat4& mvp, uint32_t view_w, uint32_t view_h, const StatusBarOptions& o) const {
    const size_t bytes = size_t(view_w) * size_t(view_h) * 4;
    if (rgba.size() != bytes) {
        rgba.assign(bytes, 0);
    } else if (dirty_y0 <= dirty_y1) {
        const int y0 = dirty_y0 < 0 ? 0 : dirty_y0;
        const int y1 = dirty_y1 >= int(view_h) ? int(view_h) - 1 : dirty_y1;
        if (y0 <= y1) std::memset(rgba.data() + size_t(y0) * size_t(view_w) * 4, 0, size_t(y1 - y0 + 1) * size_t(view_w) * 4);
    }
    dirty_y0 = 0;
    dirty_y1 = -1;
    if (view_w == 0 || view_h == 0) return;
    g_dirty_y0 = int(view_h);
    g_dirty_y1 = -1;
    draw_status(rgba, w, mvp, view_w, view_h, o);
    if (g_dirty_y0 <= g_dirty_y1) {
        dirty_y0 = g_dirty_y0;
        dirty_y1 = g_dirty_y1;
    }
}

void UnitOverlay::render_status_layer(StatusLayer& layer, const sim::World& w, const Mat4& mvp, uint32_t view_w, uint32_t view_h,
                                      const StatusBarOptions& o) const {
    layer.begin(view_w, view_h);
    if (view_w && view_h) draw_status(layer, w, mvp, view_w, view_h, o);
}

namespace {

using Options = UnitOverlay::StatusBarOptions;

constexpr Color kTeamOwn{0, 255, 0, 255};
constexpr Color kTeamAlly{11, 105, 1, 255};
constexpr Color kTeamEnemy{150, 15, 50, 255};
constexpr Color kScreenEmpty{70, 72, 92, 255};

bool colours_old() {
    static const bool old = std::getenv("OMC_STATUS_COLOURS_OLD") != nullptr;
    return old;
}

bool trail_old() {
    static const bool old = std::getenv("OMC_STATUS_TRAIL_OLD") != nullptr;
    return old;
}

bool stack_old() {
    static const bool old = std::getenv("OMC_STATUS_STACK_OLD") != nullptr;
    return old;
}

struct StatusColours {
    Color shield, energy, progress, duration, duration_empty, seat;
};

StatusColours status_colours() {
    if (colours_old())
        return {{0, 0, 255, 255}, {150, 40, 220, 255}, {0, 200, 200, 255}, {120, 120, 120, 255}, {40, 40, 40, 255}, {255, 255, 255, 255}};
    return {{54, 56, 190, 255}, {136, 79, 195, 255}, {45, 141, 165, 255}, {114, 116, 136, 255}, {37, 39, 52, 255}, {223, 223, 224, 255}};
}

float value_of(const std::vector<float>* values, uint32_t id, float fallback) { return values && id < values->size() ? (*values)[id] : fallback; }

bool selected(const Options& o, uint32_t id) {
    return o.selection && std::find(o.selection->begin(), o.selection->end(), id) != o.selection->end();
}

bool queue_progress(const sim::World& w, uint32_t id, sim::Fixed& f) {
    static const bool kResearchRowOld = std::getenv("OMC_RESEARCH_PANE_OLD") != nullptr;
    if (w.pending_progress(id, f)) return true;
    if (kResearchRowOld) return false;
    const std::vector<sim::World::ResearchSlotView> r = w.research_at(id);
    if (r.empty()) return false;
    f = sim::Fixed::from_double(double(r.front().progress));
    return true;
}

int segments_of(const sim::Fixed& max) {
    const int n = int(std::ceil(max.to_double() / double(UnitOverlay::kStatusSegmentValue)));
    return n < 1 ? 1 : n;
}

Color team_colour(const sim::World& w, const Options& o, int player) {
    if (player == o.viewer_player) return kTeamOwn;
    return o.viewer_player >= 0 && w.are_allied(player, o.viewer_player) ? kTeamAlly : kTeamEnemy;
}

bool vitals_shown(const Options& o, uint32_t id, bool hurt) {
    using Mode = Options::Mode;
    if (o.forced && o.forced->count(id)) return true;
    switch (o.mode) {
        case Mode::Always: return true;
        case Mode::Damaged: return o.reveal_all || hurt;
        case Mode::Selected: return o.reveal_all || selected(o, id);
        case Mode::Normal:
        case Mode::Targeting: return o.reveal_all || (selected(o, id) && (hurt || !o.own_rows));
    }
    return o.reveal_all;
}

Color treated(const Color& c) {
    const double l = 0.299 * c.r + 0.587 * c.g + 0.114 * c.b;
    auto ch = [&](double v, double k) { const double x = 0.478 * v + 0.356 * l + k; return uint8_t(x < 0.0 ? 0.0 : (x > 255.0 ? 255.0 : x)); };
    return Color{ch(c.r, 3.0), ch(c.g, 5.0), ch(c.b, 25.0), 255};
}

Color screen(const Color& c) { return colours_old() ? treated(c) : c; }

struct StatusRow { double frac; Color fill; Color empty; int segs; double trail; bool joined = false; };

struct StatusStack {
    StatusRow rows[8];
    int n = 0;
};

void vital_rows(StatusStack& s, const sim::World& w, const Options& o, const StatusColours& c, const sim::Unit& u, std::uint8_t off, int segs) {
    constexpr Color kScreenLife[4] = {{141, 63, 71, 255}, {160, 115, 76, 255}, {147, 145, 73, 255}, {64, 165, 76, 255}};
    const bool shield = u.shields_max.raw() > 0, energy = u.energy_max.raw() > 0;
    static const bool kWholeStack = std::getenv("OMC_STATUS_DAMAGED_WHOLE_STACK") != nullptr;
    const bool short_only = !kWholeStack && o.mode == Options::Mode::Damaged && !o.reveal_all && !selected(o, u.id);
    const bool shield_hurt = shield && u.shields < u.shields_max;
    const bool pair_hurt = !stack_old() && shield && (shield_hurt || u.hp < u.hp_max);
    const bool row_life = (off & UnitOverlay::kRowLife) == 0 && (!short_only || u.hp < u.hp_max || pair_hurt);
    const bool row_shield = (off & UnitOverlay::kRowShields) == 0 && shield && (!short_only || shield_hurt || pair_hurt);
    const bool row_energy = (off & UnitOverlay::kRowEnergy) == 0 && energy && (!short_only || u.energy < u.energy_max);
    if (row_shield) {
        const double st = double(value_of(o.shield_trail, u.id, -1.0f));
        s.rows[s.n++] = StatusRow{u.shields.to_double() / u.shields_max.to_double(), screen(c.shield), kScreenEmpty, segs, trail_old() ? st : -1.0,
                        !stack_old() && row_life};
    }
    const double lf = u.hp.to_double() / u.hp_max.to_double();
    int band = int(std::floor((lf < 0.0 ? 0.0 : (lf > 1.0 ? 1.0 : lf)) * 7.0)) / 2;
    if (band > 3) band = 3;
    Color life = kScreenLife[band];
    if (o.team_colored) life = treated(team_colour(w, o, u.player));
    const double lt = double(value_of(o.life_trail, u.id, -1.0f));
    if (row_life) s.rows[s.n++] = StatusRow{lf, life, kScreenEmpty, segs, trail_old() ? lt : -1.0};
    if (row_energy) s.rows[s.n++] = StatusRow{u.energy.to_double() / u.energy_max.to_double(), screen(c.energy), kScreenEmpty, segs, -1.0};
    if (u.constructing && (off & UnitOverlay::kRowProgress) == 0) s.rows[s.n++] = StatusRow{u.build_progress.to_double(), Color{45, 141, 165, 255}, kScreenEmpty, 1, -1.0};
    if (u.time_life.raw() > 0 && u.time_life_max.raw() > 0)
        s.rows[s.n++] = StatusRow{u.time_life.to_double() / u.time_life_max.to_double(), screen(c.duration), screen(c.duration_empty), 1, -1.0};
}

template <class Buf>
struct StatusPass {
    Buf& rgba;
    const sim::World& w;
    const Mat4& mvp;
    uint32_t view_w, view_h;
    const Options& o;
    const StatusColours c = status_colours();

    void stacked(const sim::Unit& u, float bar_off) const;
    void own_rows(const sim::Unit& u) const;
    void vitals(const sim::Unit& u) const;
};

template <class Buf>
void StatusPass<Buf>::stacked(const sim::Unit& u, float bar_off) const {
    const std::uint8_t off = (o.rows_off && u.id < o.rows_off->size()) ? (*o.rows_off)[u.id] : std::uint8_t(0);
    const bool own = o.own_rows && u.player == o.viewer_player && !u.constructing;
    sim::Fixed tpf;
    const bool training = own && (off & UnitOverlay::kRowProgress) == 0 && queue_progress(w, u.id, tpf);
    const bool cargo = own && (off & UnitOverlay::kRowCargo) == 0 && u.cargo_space > 0 && (!o.cargo_ok || u.id >= o.cargo_ok->size() || (*o.cargo_ok)[u.id]);
    const bool shield = u.shields_max.raw() > 0, energy = u.energy_max.raw() > 0;
    const bool hurt = u.hp < u.hp_max || (shield && u.shields < u.shields_max) || (energy && u.energy < u.energy_max);
    const bool vitals = vitals_shown(o, u.id, hurt);
    static const bool kSalvageBarOld = std::getenv("OMC_SALVAGE_BAR_OLD") != nullptr;
    const bool salvaging = !kSalvageBarOld && u.salvage_timer.raw() > 0 && u.salvage_total.raw() > 0 &&
                           o.viewer_player >= 0 && (u.player == o.viewer_player || w.are_allied(u.player, o.viewer_player));
    const auto lasting = o.durations ? o.durations->find(u.id) : std::map<uint32_t, float>::const_iterator{};
    const bool duration = o.durations && lasting != o.durations->end();
    if (!vitals && !cargo && !training && !salvaging && !duration) return;
    const float ox = float(u.x.to_double()), oy = float(u.y.to_double());
    const float oz = value_of(o.anchor_z, u.id, 0.0f);
    float spx, spy;
    if (!project(mvp, ox, oy, oz, view_w, view_h, spx, spy)) return;
    const double ps = double(o.px_scale);
    const float aw = value_of(o.bar_width, u.id, 0.0f);
    const int bw = aw > 0.0f ? int(std::lround(aw)) : std::max(8, int(std::lround(double(UnitOverlay::kStatusBarWidth) * ps)));
    const int segs = std::max(1, int(std::lround(double(bw) / (10.0 * ps))));
    const int cx = int(std::lround(spx)), cy = int(std::lround(spy));
    if (cx < -bw || cx >= int(view_w) + bw || cy < 0 || cy >= int(view_h) + 400) return;
    const int RH = stack_old() ? UnitOverlay::kStatusBarHeight : std::max(3, int(std::lround(double(UnitOverlay::kStatusBarHeight) * ps)));
    const int left = cx - bw / 2 - 3, row_w = bw + 5;
    const int last_top = cy - int(std::lround(double(bar_off + float(UnitOverlay::kStatusBarDistance - UnitOverlay::kStatusBarHeight)) * ps * 0.75)) - RH;
    StatusStack s;
    if (vitals) vital_rows(s, w, o, c, u, off, segs);
    if (cargo) {
        const sim::CargoRow row = sim::cargo_row(w, u.id);
        s.rows[s.n++] = StatusRow{double(row.used) / double(row.most), screen(c.seat), Color{53, 49, 46, 255}, row.most, -1.0};
    }
    if (duration && s.n < 8)
        s.rows[s.n++] = StatusRow{double(std::clamp(lasting->second, 0.0f, 1.0f)), screen(c.duration), screen(c.duration_empty), 1, -1.0};
    const int pitch = RH + 2;
    int row_top[8];
    for (int i = s.n - 1, t = last_top; i >= 0; --i) {
        row_top[i] = t;
        if (i > 0) t -= s.rows[i - 1].joined ? RH - 1 : pitch;
    }
    for (int i = 0; i < s.n; ++i)
        draw_shaded_row(rgba, view_w, view_h, left, row_top[i], row_w, s.rows[i].frac, s.rows[i].fill, s.rows[i].empty,
                        s.rows[i].segs, s.rows[i].trail, treated(Color{255, 0, 0, 255}), RH);
    if (training) {
        const double f = tpf.to_double();
        draw_shaded_row(rgba, view_w, view_h, left, last_top + 2 * pitch, row_w, f, Color{45, 141, 165, 255}, kScreenEmpty, 1, -1.0,
                        Color{0, 0, 0, 255}, RH);
    }
    if (salvaging)
        draw_shaded_row(rgba, view_w, view_h, left, last_top + pitch - 1, row_w, u.salvage_timer.to_double() / u.salvage_total.to_double(),
                        screen(c.duration), screen(c.duration_empty), 1, -1.0, Color{0, 0, 0, 255}, RH);
}

template <class Buf>
void StatusPass<Buf>::own_rows(const sim::Unit& u) const {
    sim::Fixed pf;
    const bool training = queue_progress(w, u.id, pf);
    if (u.cargo_space <= 0 && !training) return;
    const float ax = float(u.x.to_double()), ay = float(u.y.to_double());
    const float az = value_of(o.anchor_z, u.id, 0.0f);
    float px, py;
    if (!project(mvp, ax, ay, az, view_w, view_h, px, py)) return;
    const float authored_w = value_of(o.bar_width, u.id, 0.0f);
    const int bw = authored_w > 0.0f ? int(std::lround(authored_w))
                                     : std::max(24, int(std::lround(60.0 * u.radius.to_double())));
    const int cx = int(std::lround(px)), cy = int(std::lround(py));
    const int left = cx - bw / 2;
    const int life_top = cy - UnitOverlay::kStatusBarDistance - UnitOverlay::kStatusBarHeight;
    const int row_h = UnitOverlay::kStatusBarHeight, pitch = 9;
    constexpr Color kFrame{16, 17, 25, 255};
    if (u.cargo_space > 0) {
        const sim::CargoRow row = sim::cargo_row(w, u.id);
        const double cf = double(row.used) / double(row.most);
        draw_status_row(rgba, view_w, view_h, left, life_top - pitch, cf, Color{22, 229, 0, 255}, row.most, -1.0, bw,
                        Color{53, 49, 46, 255}, kFrame, row_h);
    }
    if (training) {
        double f = pf.to_double();
        f = f < 0.0 ? 0.0 : (f > 1.0 ? 1.0 : f);
        draw_status_row(rgba, view_w, view_h, left, life_top + pitch, f, Color{45, 141, 165, 255}, 1, -1.0, bw,
                        Color{70, 72, 92, 255}, kFrame, row_h);
    }
}

template <class Buf>
void StatusPass<Buf>::vitals(const sim::Unit& u) const {
    constexpr Color kLifeBand[4] = {{208, 34, 0, 255}, {229, 129, 0, 255}, {229, 221, 0, 255}, {22, 229, 0, 255}};
    static const bool kBandsOld = std::getenv("OMC_STATUS_LEGACY_BANDS_OLD") != nullptr;
    const bool has_shield = u.shields_max.raw() > 0;
    const bool has_energy = u.energy_max.raw() > 0;
    const bool has_progress = u.constructing;
    const bool has_duration = u.time_life.raw() > 0 && u.time_life_max.raw() > 0;
    const bool damaged = u.hp < u.hp_max || (has_shield && u.shields < u.shields_max) ||
                         (has_energy && u.energy < u.energy_max);
    const bool show = vitals_shown(o, u.id, damaged);
    if (!show) return;

    const float ax = float(u.x.to_double()), ay = float(u.y.to_double());
    const float az = value_of(o.anchor_z, u.id, 0.0f);
    float px, py;
    if (!project(mvp, ax, ay, az, view_w, view_h, px, py)) return;
    const int cx = int(std::lround(px)), cy = int(std::lround(py));
    if (cx < -UnitOverlay::kStatusBarWidth || cy < -UnitOverlay::kStatusBarDistance - 3 * UnitOverlay::kStatusBarHeight ||
        cx >= int(view_w) + UnitOverlay::kStatusBarWidth || cy >= int(view_h) + UnitOverlay::kStatusBarHeight)
        return;
    const int left = cx - UnitOverlay::kStatusBarWidth / 2;
    int top = cy - UnitOverlay::kStatusBarDistance - UnitOverlay::kStatusBarHeight;
    const int life_top = has_shield ? top + (UnitOverlay::kStatusBarHeight - 1) : top;
    if (has_shield) {
        const double sf = u.shields.to_double() / u.shields_max.to_double();
        const double st = double(value_of(o.shield_trail, u.id, -1.0f));
        draw_status_row(rgba, view_w, view_h, left, top, sf, c.shield, segments_of(u.shields_max), trail_old() ? st : -1.0);
    }
    const double lf = u.hp.to_double() / u.hp_max.to_double();
    const int legacy_band = std::min(3, int(std::floor((lf < 0.0 ? 0.0 : (lf > 1.0 ? 1.0 : lf)) * 7.0)) / 2);
    Color life = kLifeBand[kBandsOld ? (lf >= 0.75 ? 3 : lf >= 0.5 ? 2 : lf >= 0.25 ? 1 : 0) : legacy_band];
    if (o.team_colored) life = team_colour(w, o, u.player);
    const double lt = double(value_of(o.life_trail, u.id, -1.0f));
    draw_status_row(rgba, view_w, view_h, left, life_top, lf, life, segments_of(u.hp_max), trail_old() ? lt : -1.0);
    int next_top = life_top + (UnitOverlay::kStatusBarHeight - 1);
    if (has_energy) {
        const double ef = u.energy.to_double() / u.energy_max.to_double();
        draw_status_row(rgba, view_w, view_h, left, next_top, ef, c.energy, segments_of(u.energy_max));
        next_top += UnitOverlay::kStatusBarHeight - 1;
    }
    if (has_progress) {
        double pf = u.build_progress.to_double();
        pf = pf < 0.0 ? 0.0 : (pf > 1.0 ? 1.0 : pf);
        draw_status_row(rgba, view_w, view_h, left, next_top, pf, c.progress, 1);
        next_top += UnitOverlay::kStatusBarHeight - 1;
    }
    if (has_duration) {
        double df = u.time_life.to_double() / u.time_life_max.to_double();
        df = df < 0.0 ? 0.0 : (df > 1.0 ? 1.0 : df);
        draw_status_row(rgba, view_w, view_h, left, next_top, df, c.duration, 1);
    }
}

}

template <class Buf>
void UnitOverlay::draw_status(Buf& rgba, const sim::World& w, const Mat4& mvp, uint32_t view_w, uint32_t view_h, const StatusBarOptions& o) const {
    const StatusPass<Buf> pass{rgba, w, mvp, view_w, view_h, o};
    for (const sim::Unit& u : w.units()) {
        if (!u.alive || u.player < 0 || u.loaded || u.in_gas_structure || u.hp_max.raw() <= 0 || u.script_state(sim::kScriptNoStatusBar)) continue;
        if (sim::World::not_drawn(u)) continue;
        const float bar_off = value_of(o.bar_offset, u.id, 0.0f);
        if (bar_off > 0.0f) {
            pass.stacked(u, bar_off);
            continue;
        }
        if (o.own_rows && u.player == o.viewer_player && !u.constructing) pass.own_rows(u);
        pass.vitals(u);
    }
}

std::vector<uint8_t> UnitOverlay::render(const sim::World& w, const Mat4& mvp,
                                         uint32_t view_w, uint32_t view_h,
                                         const std::vector<uint32_t>& selection,
                                         int viewer_player) const {
    std::vector<uint8_t> rgba(size_t(view_w) * size_t(view_h) * 4, 0);
    if (view_w == 0 || view_h == 0) return rgba;

    for (const sim::Unit& u : w.units()) {
        if (!u.alive) continue;

        float px, py;
        if (!project(mvp, float(u.x.to_double()), float(u.y.to_double()), 0.0f, view_w,
                     view_h, px, py))
            continue;
        const int cx = int(std::lround(px));
        const int cy = int(std::lround(py));
        if (cx < 0 || cy < 0 || cx >= int(view_w) || cy >= int(view_h))
            continue;

        if (std::find(selection.begin(), selection.end(), u.id) != selection.end()) {
            const Color ring = (u.player == viewer_player) ? kGreen : kRed;
            int radius = kRingBaseRadius +
                         int(std::lround(u.radius.to_double() * kRingRadiusPerWorld));
            if (radius > kRingMaxRadius) radius = kRingMaxRadius;
            if (radius < 1) radius = 1;
            draw_ring(rgba, view_w, view_h, cx, cy, radius, ring);
        }

        if (u.player >= 0 && u.hp_max.raw() > 0 && u.hp < u.hp_max) {
            const double frac = u.hp.to_double() / u.hp_max.to_double();
            draw_hp_bar(rgba, view_w, view_h, cx, cy, frac);
        }
    }
    return rgba;
}

}
