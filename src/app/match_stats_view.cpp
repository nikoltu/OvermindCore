#include "omc/app/match_stats_view.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

#include "omc/app/front_end.hpp"
#include "omc/app/hud_render.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/app/shell_screens.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;
using theme::Rgb;

namespace {

constexpr const char* kLineKey = "stats.line";
constexpr const char* kLineId = "stats/line";
constexpr const char* kListId = "stats/builds";
constexpr float kDark = 45.0f;

struct Spot {
    float x = 0, y = 0;
};

float luma(Rgb c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }

std::string clock_at(double tick) { return hud_clock_text(int(tick / sim::World::kTicksPerSecond)); }

void line_colour(Ui& ui, Rect clip, const std::vector<Spot>& p, float half, Rgb c) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || p.empty()) return;
    const float ring = half + float(ui.px(2.0f)), reach = ring + 1.0f;
    const Rgb rim = luma(c) < kDark ? v2::kLine3 : v2::kSurface1;
    std::size_t first = 0;
    const int x0 = std::max(clip.x0, int(std::floor(p.front().x - reach))), x1 = std::min(clip.x1, int(std::ceil(p.back().x + reach)) + 1);
    std::vector<float> dist;
    for (int x = x0; x < x1; ++x) {
        const float cx = float(x) + 0.5f;
        while (first + 1 < p.size() && p[first + 1].x < cx - reach) ++first;
        std::size_t last = first;
        float lo = p[first].y, hi = p[first].y;
        while (last + 1 < p.size() && p[last].x <= cx + reach) {
            ++last;
            lo = std::min(lo, p[last].y);
            hi = std::max(hi, p[last].y);
        }
        const int y0 = std::max(clip.y0, int(std::floor(lo - reach))), y1 = std::min(clip.y1, int(std::ceil(hi + reach)) + 1);
        if (y1 <= y0) continue;
        dist.assign(std::size_t(y1 - y0), reach * reach);
        for (std::size_t i = first; i == first || i < last; ++i) {
            const Spot a = p[i], b = p[std::min(i + 1, p.size() - 1)];
            const float dx = b.x - a.x, dy = b.y - a.y, len = dx * dx + dy * dy;
            const int s0 = std::max(y0, int(std::floor(std::min(a.y, b.y) - reach))), s1 = std::min(y1, int(std::ceil(std::max(a.y, b.y) + reach)) + 1);
            for (int y = s0; y < s1; ++y) {
                const float cy = float(y) + 0.5f;
                const float t = len > 0.0f ? std::clamp(((cx - a.x) * dx + (cy - a.y) * dy) / len, 0.0f, 1.0f) : 0.0f;
                const float ex = a.x + dx * t - cx, ey = a.y + dy * t - cy;
                float& d = dist[std::size_t(y - y0)];
                d = std::min(d, ex * ex + ey * ey);
            }
        }
        for (int y = y0; y < y1; ++y) {
            const float away = std::sqrt(dist[std::size_t(y - y0)]);
            const float outer = std::clamp(ring + 0.5f - away, 0.0f, 1.0f), inner = std::clamp(half + 0.5f - away, 0.0f, 1.0f);
            if (outer > 0.0f && inner < 1.0f) draw::blend(*out, ui.view_w(), ui.view_h(), x, y, rim.r, rim.g, rim.b, std::uint8_t(outer * 255.0f + 0.5f));
            if (inner > 0.0f) draw::blend(*out, ui.view_w(), ui.view_h(), x, y, c.r, c.g, c.b, std::uint8_t(inner * 255.0f + 0.5f));
        }
    }
}

void swatch(Ui& ui, Rect r, Rgb c) {
    ui.fill(r, c);
    if (luma(c) < kDark) ui.edge(r, v2::kLine3);
}

void tip(Ui& ui, Rect area, int x, int y, const std::string& title, const std::vector<std::pair<std::optional<Rgb>, std::pair<std::string, std::string>>>& rows) {
    const int pad = ui.px(16.0f), rh = ui.px(32.0f), mark = ui.px(16.0f), gap = ui.px(12.0f);
    int name_w = 0, value_w = 0;
    for (const auto& r : rows) {
        name_w = std::max(name_w, ui.text_width(r.second.first, v2::kSmall) + (r.first ? mark + gap : 0));
        value_w = std::max(value_w, ui.text_width(r.second.second, v2::kSmall));
    }
    const int w = std::min(area.w(), std::max(ui.text_width(title, v2::kSmall), name_w + 2 * gap + value_w) + 2 * pad + ui.px(4.0f));
    const int h = pad * 2 + rh * int(rows.size() + 1);
    int x0 = x + ui.px(20.0f);
    if (x0 + w > area.x1) x0 = x - ui.px(20.0f) - w;
    x0 = std::max(area.x0, std::min(x0, area.x1 - w));
    const int y0 = std::max(area.y0, std::min(y - h / 2, area.y1 - h));
    const Rect box{x0, y0, x0 + w, y0 + h};
    ui.fill(box, v2::kSurface3, 245);
    ui.edge(box, v2::kLine3);
    int ty = y0 + pad;
    ui.text(Rect{box.x0 + pad, ty, box.x1 - pad, ty + rh}, title, v2::kSmall, v2::kTextHi);
    for (const auto& r : rows) {
        ty += rh;
        int tx = box.x0 + pad;
        if (r.first) {
            swatch(ui, Rect{tx, ty + (rh - mark) / 2, tx + mark, ty + (rh - mark) / 2 + mark}, *r.first);
            tx += mark + gap;
        }
        ui.text(Rect{tx, ty, box.x1 - pad - value_w - gap, ty + rh}, r.second.first, v2::kSmall, v2::kTextBody);
        ui.text(Rect{box.x1 - pad - value_w - 1, ty, box.x1 - pad, ty + rh}, r.second.second, v2::kSmall, v2::kTextHi, Align::Right);
    }
}

void nothing(Ui& ui, Rect area) { ui.text(area, "No statistics recorded", v2::kBody, v2::kTextMuted, Align::Centre); }

bool pointer_free(Ui& ui) { return ui.state().open_dropdown.empty() && ui.state().modal.empty(); }

}

double stat_axis_step(double top, int lines) {
    if (!(top > 0.0) || lines <= 0) return 1.0;
    const double raw = top / lines, ten = std::pow(10.0, std::floor(std::log10(raw)));
    for (const double m : {1.0, 2.0, 5.0, 10.0})
        if (m * ten >= raw * 0.999999) return std::max(1.0, m * ten);
    return std::max(1.0, 10.0 * ten);
}

int stat_time_step(int seconds, int marks) {
    for (const int s : {5, 10, 15, 30, 60, 120, 300, 600, 900, 1200, 1800, 3600})
        if (seconds <= s * std::max(1, marks)) return s;
    return 7200;
}

std::string stat_axis_label(double v) {
    if (v < 10000.0) return stat_number(v);
    const bool m = v >= 1000000.0;
    char s[32];
    std::snprintf(s, sizeof s, "%.4g%s", v / (m ? 1000000.0 : 1000.0), m ? "M" : "k");
    return s;
}

void score_art(Ui& ui, RetailGlue& rg, const std::string& ref, const Rect& r, float k, ui::SliceKind slice, int state, int states) {
    std::vector<std::uint8_t>* out = ui.canvas();
    const ui::PaintImage im = rg.image(ref);
    if (!out || !im.ok() || r.empty()) return;
    ui::PaintTarget target;
    target.rgba = out;
    target.w = ui.view_w();
    target.h = ui.view_h();
    ui::blit_frame(target, r.x0, r.y0, r.x1, r.y1, im, slice, false, k, 255, 255, 255, 1.0f, false, state, states);
}

const char* score_race_icon(int race) {
    return race == int(Race::Protoss) ? "@UI/Battlenet_Glue_Ladder_Score_RaceIcon_Prot"
           : race == int(Race::Zerg) ? "@UI/Battlenet_Glue_Ladder_Score_RaceIcon_Zerg" : "@UI/Battlenet_Glue_Ladder_Score_RaceIcon_Terr";
}

namespace {

int art_px(const StatView& v, float units) { return int(std::lround(units * v.unit)); }

void art_frame_halves(Ui& ui, const StatView& v, const char* ref, const Rect& r, float opacity) {
    std::vector<std::uint8_t>* out = ui.canvas();
    const ui::PaintImage im = v.art->image(ref);
    if (!out || !im.ok() || r.empty() || v.unit <= 0.0f) return;
    const auto source = [&](int at, int size, int tex) {
        const float u = (float(at) + 0.5f) / v.unit, half = float(tex) * 0.5f;
        const float s = at * 2 < size ? std::min(u, half) : std::max(float(tex) - float(size - at - 0.5f) / v.unit, half);
        return std::clamp(int(s), 0, tex - 1);
    };
    for (int y = std::max(0, r.y0); y < std::min(int(ui.view_h()), r.y1); ++y) {
        const int sy = source(y - r.y0, r.h(), int(im.h));
        for (int x = std::max(0, r.x0); x < std::min(int(ui.view_w()), r.x1); ++x) {
            const std::uint8_t* from = &(*im.rgba)[(std::size_t(sy) * im.w + std::size_t(source(x - r.x0, r.w(), int(im.w)))) * 4];
            const float a = float(from[3]) / 255.0f * opacity;
            if (a <= 0.0f) continue;
            std::uint8_t* to = &(*out)[(std::size_t(y) * ui.view_w() + std::size_t(x)) * 4];
            for (int c = 0; c < 3; ++c) to[c] = std::uint8_t(float(from[c]) * a + float(to[c]) * (1.0f - a) + 0.5f);
            to[3] = std::uint8_t(a * 255.0f + float(to[3]) * (1.0f - a) + 0.5f);
        }
    }
}

int art_text_w(const StatView& v, const std::string& s, const char* style) { return int(std::ceil(v.art->text_width(s, style, v.unit) * v.unit)) + 2; }

void art_label(Ui& ui, const StatView& v, const Rect& r, const std::string& s, const char* style) {
    if (std::vector<std::uint8_t>* out = ui.canvas()) v.art->draw_label(*out, ui.view_w(), ui.view_h(), r.x0, r.y0, r.x1, r.y1, s, style, v.unit, ui::FrameLook{}, 1.0f);
}

void art_label_up(Ui& ui, const StatView& v, int left, int bottom, const std::string& s, const char* style) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out) return;
    const int w = int(ui.view_w()), h = int(ui.view_h()), len = std::min({art_text_w(v, s, style), w, bottom}), tall = std::max(1, art_px(v, 28.0f));
    std::vector<std::uint8_t> sheet(std::size_t(w) * std::size_t(h) * 4, 0);
    v.art->draw_label(sheet, ui.view_w(), ui.view_h(), 0, 0, len, tall, s, style, v.unit, ui::FrameLook{}, 1.0f);
    for (int y = 0; y < tall && y < h; ++y)
        for (int x = 0; x < len; ++x) {
            const int dx = left + y, dy = bottom - 1 - x;
            if (dx < 0 || dx >= w || dy < 0 || dy >= h) continue;
            const std::uint8_t* from = &sheet[(std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4];
            const int a = std::max({from[0], from[1], from[2]});
            if (!a) continue;
            std::uint8_t* to = &(*out)[(std::size_t(dy) * std::size_t(w) + std::size_t(dx)) * 4];
            for (int c = 0; c < 3; ++c) to[c] = std::uint8_t(std::min(255, from[c] + to[c] * (255 - a) / 255));
        }
}

void stat_graph_art(Ui& ui, Rect area, const StatView& v) {
    const bool any = v.log && !v.log->empty() && !v.players.empty() && v.log->points() > 0;
    const auto u = [&](float units) { return art_px(v, units); };
    if (ui.painting()) score_art(ui, *v.art, "@UI/Battlenet_Glue_Ladder_Score_OuterContainer", area, v.unit, ui::SliceKind::NineSlice);
    std::vector<std::string> names;
    for (int i = 0; i < int(StatLine::Count); ++i) names.push_back(stat_line_info(StatLine(i)).label);
    int pick = int(stat_graph_line(ui));
    const Rect pull{area.x0 + u(20.0f), area.y0 + u(20.0f), area.x0 + u(383.0f), area.y0 + u(63.0f)};
    if (any && ui.dropdown(kLineId, pull, names, pick)) set_stat_graph_line(ui, StatLine(pick));
    if (!any) {
        if (ui.painting()) nothing(ui, area);
        return;
    }
    std::vector<const StatViewPlayer*> shown;
    for (std::size_t i = 0; i < v.players.size(); ++i) {
        const StatViewPlayer& p = v.players[i];
        const int y = pull.y1 + u(15.0f) + int(i) * u(46.0f), mid = y + u(21.0f);
        const Rect row{area.x0 + u(23.0f), y, area.x0 + u(380.0f), y + u(42.0f)};
        if (row.y1 > area.y1) break;
        int& off = ui.state().num["stats.off." + std::to_string(p.id)];
        Ui::BareLook look;
        if (ui.bare_button("stats/player/" + std::to_string(p.id), row, p.name, Opts{}, &look)) off = !off;
        if (!off) shown.push_back(&p);
        if (!ui.painting()) continue;
        score_art(ui, *v.art, "@UI/SC2_UI_Battlenet_Glue_Arcade_MainListItem_Normal", row, v.unit, ui::SliceKind::NineSlice);
        const Rect box{row.x0 + u(5.0f), mid - u(15.0f), row.x0 + u(36.0f), mid + u(15.0f)};
        score_art(ui, *v.art, look.hover > 0.5f ? "@UI/StandardCheckBoxHover" : "@UI/StandardCheckBox", box, v.unit, ui::SliceKind::Stretch, 0, 2);
        if (!off) score_art(ui, *v.art, "@UI/StandardCheckBoxMark", box, v.unit, ui::SliceKind::Stretch);
        const Rect icon{box.x1 + u(10.0f), mid - u(22.0f), box.x1 + u(47.0f), mid + u(22.0f)};
        score_art(ui, *v.art, score_race_icon(p.race), icon, v.unit, ui::SliceKind::Stretch);
        ui.text(Rect{icon.x1 + u(7.0f), row.y0, row.x1 - u(6.0f), row.y1}, p.name, v2::kSmall, p.colour);
    }
    if (!ui.painting()) return;
    const StatLog& log = *v.log;
    const StatLine line = StatLine(pick);
    const int gx0 = area.x0 + u(383.0f);
    art_frame_halves(ui, v, "@UI/Battlenet_Glue_Multiplayer_Score_Graph_Border", Rect{gx0 + u(50.0f), area.y0 + u(20.0f), area.x1 - u(20.0f), area.y1 - u(50.0f)},
                     150.0f / 255.0f);
    const Rect plot{gx0 + u(143.0f), area.y0 + u(30.0f), area.x1 - u(30.0f), area.y1 - u(93.0f)};
    if (plot.w() < 16 || plot.h() < 16) return;
    const std::size_t n = log.points();
    const double span = std::max<double>(1.0, double(n - 1) * log.stride);
    double top = 0.0;
    for (const StatViewPlayer& p : v.players)
        for (std::size_t i = 0; i < n; ++i) top = std::max(top, log.value(p.id, line, i));
    const double most_seen = top;
    const double step = stat_axis_step(top, std::clamp(plot.h() / std::max(1, u(100.0f)), 2, 8));
    top = std::max(step, std::ceil(top / step - 1e-9) * step);
    const Rgb tick{95, 198, 237};
    const int hair = std::max(1, u(2.0f));
    const auto x_of = [&](double at) { return float(plot.x0) + float(at / span) * float(plot.w() - 1); };
    const auto y_of = [&](double value) { return float(plot.y1) - float(value / top) * float(plot.h() - 1); };
    const char* const small = "ScoreScreenGraphTickLabel";
    for (double y = step; most_seen > 0.0 && y <= top + step * 0.5; y += step) {
        const int at = int(std::lround(y_of(y)));
        ui.fill(Rect{plot.x0 - u(10.0f), at, plot.x0, at + hair}, tick);
        const std::string t = stat_axis_label(y);
        const int right = plot.x0 - u(15.0f);
        art_label(ui, v, Rect{right - art_text_w(v, t, small), at - u(12.0f), right, at + u(12.0f)}, t, small);
    }
    const int seconds = int(span / sim::World::kTicksPerSecond), every = stat_time_step(seconds, std::max(2, plot.w() / std::max(1, u(150.0f))));
    for (int s = every; s <= seconds; s += every) {
        const int at = int(std::lround(x_of(double(s) * sim::World::kTicksPerSecond)));
        ui.fill(Rect{at, plot.y1, at + hair, plot.y1 + u(8.0f)}, tick);
        const std::string t = hud_clock_text(s);
        const int wide = art_text_w(v, t, small), x = std::min(at - wide / 2, area.x1 - u(24.0f) - wide);
        art_label(ui, v, Rect{x, plot.y1 + u(12.0f), x + wide, plot.y1 + u(36.0f)}, t, small);
    }
    const char* const axis = "ScoreScreenGraphAxisLabel";
    std::string elapsed = v.art->text("@UI/ScoreScreenGraphs/ElapsedGameTime");
    if (elapsed.empty()) elapsed = "Elapsed Game Time";
    const int right = area.x1 - u(21.0f);
    art_label(ui, v, Rect{right - art_text_w(v, elapsed, axis), area.y1 - u(46.0f), right, area.y1 - u(20.0f)}, elapsed, axis);
    art_label_up(ui, v, gx0 + u(16.0f), area.y1 - u(41.0f), names[std::size_t(pick)], axis);

    const float half = std::max(1.0f, float(u(3.0f)) * 0.5f);
    const Rect clip{plot.x0 - u(4.0f), plot.y0 - u(4.0f), plot.x1 + u(4.0f), plot.y1 + u(4.0f)};
    const std::size_t stride = 1 + 3 * n / std::size_t(plot.w());
    std::vector<Spot> spots;
    for (const StatViewPlayer* p : shown) {
        spots.clear();
        for (std::size_t i = 0; i < n; i += stride) {
            std::size_t best = i;
            for (std::size_t k = i; k < std::min(n, i + stride); ++k)
                if (log.value(p->id, line, k) > log.value(p->id, line, best)) best = k;
            spots.push_back({x_of(double(best) * log.stride), y_of(log.value(p->id, line, best))});
        }
        line_colour(ui, clip, spots, half, p->colour);
    }
    const float mx = ui.state().mouse_x, my = ui.state().mouse_y;
    if (!plot.hit(mx, my) || !pointer_free(ui) || shown.empty()) return;
    const double at = std::round((mx - float(plot.x0)) / float(plot.w() - 1) * span / log.stride) * log.stride;
    const int x = int(std::lround(x_of(at)));
    ui.fill(Rect{x, plot.y0, x + hair, plot.y1}, v2::kLine3);
    std::vector<std::pair<double, const StatViewPlayer*>> order;
    for (const StatViewPlayer* p : shown) order.emplace_back(log.value_at(p->id, line, at), p);
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<std::pair<std::optional<Rgb>, std::pair<std::string, std::string>>> rows;
    for (const auto& [value, p] : order) {
        line_colour(ui, clip, {Spot{x_of(at), y_of(value)}}, float(u(6.0f)), p->colour);
        rows.push_back({p->colour, {p->name, stat_number(value)}});
    }
    tip(ui, area, x, int(my), clock_at(at) + "  " + names[std::size_t(pick)], rows);
}

void stat_build_order_art(Ui& ui, Rect area, const StatView& v) {
    const auto u = [&](float units) { return art_px(v, units); };
    const int columns = std::min<int>(2, int(v.players.size()));
    if (!v.log || columns <= 0) {
        if (ui.painting()) nothing(ui, area);
        return;
    }
    const StatLog& log = *v.log;
    const int gap = u(16.0f), cw = (area.w() - gap) / 2;
    std::vector<std::string> names;
    for (const StatViewPlayer& p : v.players) names.push_back(p.name);
    const StatViewPlayer* who[2] = {nullptr, nullptr};
    Rect column[2];
    std::size_t most = 0;
    for (int c = 0; c < columns; ++c) {
        column[c] = Rect{area.x0 + c * (cw + gap), area.y0 + u(58.0f), area.x0 + c * (cw + gap) + cw, area.y1};
        int& pick = ui.state().num.try_emplace("stats.col" + std::to_string(c), c).first->second;
        pick = std::clamp(pick, 0, int(v.players.size()) - 1);
        const Rect pull = c == 0 ? Rect{column[c].x1 - u(255.0f), area.y0 + u(10.0f), column[c].x1 - u(5.0f), area.y0 + u(52.0f)}
                                 : Rect{column[c].x0 + u(5.0f), area.y0 + u(10.0f), column[c].x0 + u(255.0f), area.y0 + u(52.0f)};
        ui.dropdown("stats/col" + std::to_string(c), pull, names, pick);
        who[c] = &v.players[std::size_t(pick)];
        if (who[c]->id >= 0 && std::size_t(who[c]->id) < log.players.size()) most = std::max(most, log.players[std::size_t(who[c]->id)].items.size());
    }
    const char* const head = "ScoreScreenTableHeader";
    if (ui.painting())
        for (int c = 0; c < columns; ++c) {
            const Rect r = column[c];
            score_art(ui, *v.art, "@UI/Glues_Battlenet_PageAssets_TableSmallHeaderBg", r, v.unit, ui::SliceKind::NineSlice);
            const int y = r.y0 + u(8.0f), x = r.x0 + u(41.0f);
            art_label(ui, v, Rect{x, y, x + art_text_w(v, "Time", head), y + u(34.0f)}, "Time", head);
            art_label(ui, v, Rect{x + u(100.0f), y, x + u(100.0f) + art_text_w(v, "Action", head), y + u(34.0f)}, "Action", head);
            const int right = r.x1 - u(57.0f);
            art_label(ui, v, Rect{right - art_text_w(v, "Supply", head), y, right, y + u(34.0f)}, "Supply", head);
        }
    const int rh = u(54.0f);
    const Rect body{column[0].x0 + u(16.0f), column[0].y0 + u(51.0f), column[columns - 1].x1 - u(12.0f), area.y1 - u(15.0f)};
    if (most == 0 || body.h() < rh) return;
    int focus_row = std::clamp(ui.state().scroll_px[kListId] / rh, 0, int(most) - 1);
    const Ui::Range range = ui.list(kListId, body, int(most), rh, rh, 1, focus_row);
    if (ui.painting())
        for (int i = range.first; i < range.first + range.count; ++i) {
            const Rect line = ui.list_item_rect(i);
            for (int c = 0; c < columns; ++c) {
                const int id = who[c]->id;
                if (id < 0 || std::size_t(id) >= log.players.size() || std::size_t(i) >= log.players[std::size_t(id)].items.size()) continue;
                const StatItem& it = log.players[std::size_t(id)].items[std::size_t(i)];
                const std::string& key = log.names[it.name];
                const Rect r{column[c].x0 + u(16.0f), line.y0, column[c].x1 - u(28.0f), line.y0 + u(50.0f)};
                const bool dropped = it.state == StatState::Cancelled || it.state == StatState::Lost;
                const Rgb ink = dropped ? v2::kTextFaint : v2::kTextBody;
                score_art(ui, *v.art, "@UI/SC2_UI_Battlenet_Glue_Arcade_MainListItem_Normal", r, v.unit, ui::SliceKind::NineSlice);
                ui.text(Rect{r.x0, r.y0, r.x0 + u(100.0f), r.y1}, clock_at(it.start), v2::kSmall, dropped ? v2::kTextFaint : v2::kTextMuted, Align::Centre);
                const IconAtlas::Icon* img = v.icon ? v.icon(key, it.kind) : nullptr;
                const Rect box{r.x0 + u(138.0f), r.y0 + u(3.0f), r.x0 + u(183.0f), r.y0 + u(48.0f)};
                if (img && img->ok()) ui.picture(box, img);
                const std::string supply = std::to_string(it.used / 2) + " / " + std::to_string(it.limit / 2);
                const int supply_w = ui.text_width(supply, v2::kSmall);
                ui.text(Rect{r.x1 - u(32.0f) - supply_w, r.y0, r.x1 - u(32.0f), r.y1}, supply, v2::kSmall, ink, Align::Right);
                std::string text = v.name ? v.name(key, it.kind) : key;
                if (it.count > 1) text += " x" + std::to_string(it.count);
                if (it.state == StatState::Cancelled) text += " - cancelled";
                if (it.state == StatState::Lost) text += " - lost";
                ui.text(Rect{box.x1 + u(20.0f), r.y0, r.x1 - u(42.0f) - supply_w, r.y1}, text, v2::kSmall, ink);
            }
        }
    ui.list_end();
    ui.scrollbar(kListId, Rect{area.x1 - u(14.0f), body.y0, area.x1 - u(2.0f), body.y1});
}

}

StatLine stat_graph_line(Ui& ui) {
    const auto it = ui.state().num.find(kLineKey);
    return StatLine(it == ui.state().num.end() ? 0 : std::clamp(it->second, 0, int(StatLine::Count) - 1));
}

void set_stat_graph_line(Ui& ui, StatLine line) { ui.state().num[kLineKey] = std::clamp(int(line), 0, int(StatLine::Count) - 1); }

void stat_graph(Ui& ui, Rect area, const StatView& v) {
    if (v.art) return stat_graph_art(ui, area, v);
    const bool any = v.log && !v.log->empty() && !v.players.empty() && v.log->points() > 0;
    const int head = ui.px(56.0f), gap = ui.px(20.0f);
    const int side = std::min(area.w() / 4, ui.px(380.0f));
    std::vector<std::string> names;
    for (int i = 0; i < int(StatLine::Count); ++i) names.push_back(stat_line_info(StatLine(i)).label);
    int pick = int(stat_graph_line(ui));
    const int pick_w = std::max(1, side);
    if (any && ui.dropdown(kLineId, Rect{area.x0, area.y0, area.x0 + pick_w, area.y0 + head}, names, pick)) set_stat_graph_line(ui, StatLine(pick));
    if (!ui.painting()) return;
    if (!any) return nothing(ui, area);
    const StatLog& log = *v.log;
    const StatLine line = StatLine(pick);

    const int mark = ui.px(16.0f), row = ui.px(40.0f);
    for (std::size_t i = 0; i < v.players.size(); ++i) {
        const int y = area.y0 + head + gap + int(i) * (row + ui.px(4.0f));
        const Rect line{area.x0, y, area.x0 + pick_w, y + row};
        if (line.y1 > area.y1) break;
        ui.fill(line, v2::kSurface2, 120);
        ui.edge(line, v2::kLine1);
        swatch(ui, Rect{line.x0 + gap / 2, y + (row - mark) / 2, line.x0 + gap / 2 + mark, y + (row - mark) / 2 + mark}, v.players[i].colour);
        ui.text(Rect{line.x0 + gap + mark, y, line.x1 - gap / 2, y + row}, v.players[i].name, v2::kSmall, v2::kTextBody);
    }

    const std::size_t n = log.points();
    const double span = std::max<double>(1.0, double(n - 1) * log.stride);
    double top = 0.0;
    for (const StatViewPlayer& p : v.players)
        for (std::size_t i = 0; i < n; ++i) top = std::max(top, log.value(p.id, line, i));
    const int plot_y0 = area.y0 + gap, plot_y1 = area.y1 - ui.px(44.0f);
    const double step = stat_axis_step(top, std::clamp((plot_y1 - plot_y0) / std::max(1, ui.px(100.0f)), 2, 8));
    top = std::max(step, std::ceil(top / step - 1e-9) * step);
    int label_w = 0;
    for (double y = 0.0; y <= top + step * 0.5; y += step) label_w = std::max(label_w, ui.text_width(stat_axis_label(y), v2::kSmall));
    const Rect plot{area.x0 + pick_w + gap + label_w + ui.px(16.0f), plot_y0, area.x1 - ui.px(24.0f), plot_y1};
    if (plot.w() < 16 || plot.h() < 16) return;
    const int hair = std::max(1, ui.px(1.5f));
    const auto x_of = [&](double tick) { return float(plot.x0) + float(tick / span) * float(plot.w() - 1); };
    const auto y_of = [&](double value) { return float(plot.y1) - float(value / top) * float(plot.h() - 1); };
    for (double y = 0.0; y <= top + step * 0.5; y += step) {
        const int at = int(std::lround(y_of(y)));
        ui.fill(Rect{plot.x0, at, plot.x1, at + hair}, y > 0.0 ? v2::kLine1 : v2::kLine3);
        ui.text(Rect{area.x0 + pick_w + gap, at - row / 2, plot.x0 - ui.px(12.0f), at + row / 2}, stat_axis_label(y), v2::kSmall, v2::kTextMuted, Align::Right);
    }
    const int seconds = int(span / sim::World::kTicksPerSecond), every = stat_time_step(seconds, std::max(2, plot.w() / std::max(1, ui.px(150.0f))));
    for (int s = 0; s <= seconds; s += every) {
        const int at = int(std::lround(x_of(double(s) * sim::World::kTicksPerSecond)));
        ui.fill(Rect{at, plot.y1, at + hair, plot.y1 + ui.px(8.0f)}, v2::kLine3);
        const std::string t = hud_clock_text(s);
        const int half = ui.text_width(t, v2::kSmall) / 2 + 2, mid = std::min(at, area.x1 - half);
        ui.text(Rect{mid - half, plot.y1 + ui.px(8.0f), mid + half, plot.y1 + ui.px(8.0f) + row}, t, v2::kSmall, v2::kTextMuted, Align::Centre);
    }

    const float half = std::max(1.0f, float(ui.px(3.0f)) * 0.5f);
    const Rect clip{plot.x0 - ui.px(4.0f), plot.y0 - ui.px(4.0f), plot.x1 + ui.px(4.0f), plot.y1 + ui.px(4.0f)};
    const std::size_t stride = 1 + 3 * n / std::size_t(plot.w());
    std::vector<Spot> spots;
    for (const StatViewPlayer& p : v.players) {
        spots.clear();
        for (std::size_t i = 0; i < n; i += stride) {
            std::size_t best = i;
            for (std::size_t k = i; k < std::min(n, i + stride); ++k)
                if (log.value(p.id, line, k) > log.value(p.id, line, best)) best = k;
            spots.push_back({x_of(double(best) * log.stride), y_of(log.value(p.id, line, best))});
        }
        line_colour(ui, clip, spots, half, p.colour);
    }

    const float mx = ui.state().mouse_x, my = ui.state().mouse_y;
    if (!plot.hit(mx, my) || !pointer_free(ui)) return;
    const double at = std::round((mx - float(plot.x0)) / float(plot.w() - 1) * span / log.stride) * log.stride;
    const int x = int(std::lround(x_of(at)));
    ui.fill(Rect{x, plot.y0, x + hair, plot.y1}, v2::kLine3);
    std::vector<std::pair<double, const StatViewPlayer*>> order;
    for (const StatViewPlayer& p : v.players) order.emplace_back(log.value_at(p.id, line, at), &p);
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<std::pair<std::optional<Rgb>, std::pair<std::string, std::string>>> rows;
    for (const auto& [value, p] : order) {
        const Spot dot{x_of(at), y_of(value)};
        line_colour(ui, clip, {dot}, float(ui.px(6.0f)), p->colour);
        rows.push_back({p->colour, {p->name, stat_number(value)}});
    }
    tip(ui, area, x, int(my), clock_at(at) + "  " + names[std::size_t(pick)], rows);
}

void stat_build_order(Ui& ui, Rect area, const StatView& v) {
    if (v.art) return stat_build_order_art(ui, area, v);
    std::size_t most = 0;
    if (v.log)
        for (const StatViewPlayer& p : v.players)
            if (p.id >= 0 && std::size_t(p.id) < v.log->players.size()) most = std::max(most, v.log->players[std::size_t(p.id)].items.size());
    const int head = ui.px(84.0f), rh = ui.px(48.0f), bar = ui.px(12.0f), gap = ui.px(16.0f);
    const Rect body{area.x0, area.y0 + head, area.x1 - bar - gap, area.y1};
    if (most == 0 || body.h() < rh) {
        if (ui.painting()) nothing(ui, area);
        return;
    }
    const StatLog& log = *v.log;
    const int columns = int(v.players.size()), cw = (body.w() + gap) / columns;
    const auto column = [&](int c) { return Rect{body.x0 + c * cw, body.y0, body.x0 + (c + 1) * cw - gap, body.y1}; };
    if (ui.painting())
        for (int c = 0; c < columns; ++c) {
            const Rect r = column(c);
            const StatViewPlayer& p = v.players[std::size_t(c)];
            const int mark = ui.px(16.0f), name_h = ui.px(44.0f), top = area.y0 + (name_h - mark) / 2;
            swatch(ui, Rect{r.x0, top, r.x0 + mark, top + mark}, p.colour);
            ui.text(Rect{r.x0 + mark + ui.px(10.0f), area.y0, r.x1, area.y0 + name_h}, p.name, v2::kBody, v2::kTextHi);
            const Rect cap{r.x0, area.y0 + name_h, r.x1, area.y0 + head - ui.px(4.0f)};
            ui.fill(cap, v2::kSurface2, 180);
            const int tw = ui.text_width("000:00", v2::kSmall), pad = ui.px(10.0f);
            ui.text(Rect{cap.x0 + pad, cap.y0, cap.x0 + pad + tw, cap.y1}, "Time", v2::kSmall, v2::kTextMuted, Align::Right);
            ui.text(Rect{cap.x0 + pad * 2 + tw, cap.y0, cap.x1, cap.y1}, "Action", v2::kSmall, v2::kTextMuted);
            ui.text(Rect{cap.x0, cap.y0, cap.x1 - pad, cap.y1}, "Supply", v2::kSmall, v2::kTextMuted, Align::Right);
            ui.fill(Rect{r.x0, area.y0 + head - ui.px(4.0f), r.x1, area.y0 + head - ui.px(2.0f)}, v2::kLine2);
        }

    int focus_row = std::clamp(ui.state().scroll_px[kListId] / rh, 0, int(most) - 1);
    const Ui::Range shown = ui.list(kListId, body, int(most), rh, rh, 1, focus_row);
    const int time_w = ui.text_width("000:00", v2::kSmall), supply_w = ui.text_width("000/000", v2::kSmall), icon = rh - ui.px(8.0f), small = ui.px(10.0f);
    const float mx = ui.state().mouse_x, my = ui.state().mouse_y;
    const StatItem* over = nullptr;
    if (ui.painting()) {
        for (int i = shown.first; i < shown.first + shown.count; ++i) {
            const Rect line = ui.list_item_rect(i);
            if (i % 2) ui.fill(line, v2::kSurface2, 120);
            for (int c = 0; c < columns; ++c) {
                const int id = v.players[std::size_t(c)].id;
                if (id < 0 || std::size_t(id) >= log.players.size() || std::size_t(i) >= log.players[std::size_t(id)].items.size()) continue;
                const StatItem& it = log.players[std::size_t(id)].items[std::size_t(i)];
                const std::string& key = log.names[it.name];
                const Rect col = column(c);
                const Rect r{col.x0, line.y0, col.x1, line.y1};
                const bool dropped = it.state == StatState::Cancelled || it.state == StatState::Lost;
                const Rgb ink = dropped ? v2::kTextFaint : v2::kTextBody;
                int x = r.x0 + small / 2;
                ui.text(Rect{x, r.y0, x + time_w, r.y1}, clock_at(it.start), v2::kSmall, dropped ? v2::kTextFaint : v2::kTextMuted, Align::Right);
                x += time_w + small;
                const IconAtlas::Icon* img = v.icon ? v.icon(key, it.kind) : nullptr;
                const Rect box{x, r.y0 + (rh - icon) / 2, x + icon, r.y0 + (rh - icon) / 2 + icon};
                if (img && img->ok()) ui.picture(box, img);
                else ui.fill(box, v2::kSurface3);
                if (dropped) ui.fill(box, v2::kSurface1, 150);
                x += icon + small;
                const std::string supply = std::to_string(it.used / 2) + "/" + std::to_string(it.limit / 2);
                const bool fits = r.x1 - supply_w - small >= x;
                const int name_x1 = fits ? r.x1 - supply_w - small : r.x1;
                if (fits) ui.text(Rect{r.x1 - supply_w - small / 2, r.y0, r.x1 - small / 2, r.y1}, supply, v2::kSmall, ink, Align::Right);
                if (x + ui.px(60.0f) <= name_x1) {
                    std::string text = v.name ? v.name(key, it.kind) : key;
                    if (it.count > 1) text += " x" + std::to_string(it.count);
                    if (it.state == StatState::Cancelled) text += " - cancelled";
                    if (it.state == StatState::Lost) text += " - lost";
                    ui.text(Rect{x, r.y0, name_x1, r.y1}, text, v2::kSmall, ink);
                }
                if (r.hit(mx, my) && body.hit(mx, my)) over = &it;
            }
        }
    }
    ui.list_end();
    ui.scrollbar(kListId, Rect{area.x1 - bar, body.y0, area.x1, body.y1});
    if (!over || !ui.painting() || !pointer_free(ui)) return;
    const std::string& key = log.names[over->name];
    std::string title = v.name ? v.name(key, over->kind) : key;
    if (over->count > 1) title += " x" + std::to_string(over->count);
    std::vector<std::pair<std::optional<Rgb>, std::pair<std::string, std::string>>> rows;
    rows.push_back({std::nullopt, {"Started", clock_at(over->start)}});
    const char* const ends[] = {"In progress", "Finished", "Cancelled", "Lost"};
    rows.push_back({std::nullopt, {ends[int(over->state)], over->end >= 0 ? clock_at(over->end) : ""}});
    rows.push_back({std::nullopt, {"Supply", std::to_string(over->used / 2) + "/" + std::to_string(over->limit / 2)}});
    tip(ui, area, int(mx), int(my), title, rows);
}

const StatLog& ShellCtx::match_statistics() const { return fe.host_.last_statistics; }

StatView match_stat_view(ShellCtx& ctx) {
    StatView v;
    v.log = &ctx.match_statistics();
    for (const int p : v.log->shown_players()) {
        StatViewPlayer s;
        s.id = p;
        s.name = ctx.statistics_name(p);
        ctx.player_color(p, s.colour);
        s.race = ctx.statistics_race(p);
        v.players.push_back(std::move(s));
    }
    v.name = [&ctx](const std::string& id, StatKind kind) { return ctx.statistics_item_name(id, kind); };
    v.icon = [&ctx](const std::string& id, StatKind kind) { return ctx.statistics_icon(id, kind); };
    return v;
}

std::string ShellCtx::statistics_name(int player) const {
    const std::vector<std::string>& names = fe.host_.last_statistics_names;
    const bool named = player >= 0 && std::size_t(player) < names.size() && !names[std::size_t(player)].empty();
    static const bool old = std::getenv("OMC_SCORE_WIDGETS_OLD") != nullptr;
    const bool computer = player >= 0 && std::size_t(player) < fe.lobby_.slots.size() && fe.lobby_.slots[std::size_t(player)].controller != MeleeSlot::Controller::Human;
    if (!old && (computer || !named)) return fe.seat_name(player);
    return named ? names[std::size_t(player)] : "Player " + std::to_string(player + 1);
}

int ShellCtx::statistics_race(int player) const { return player >= 0 ? int(fe.race_of(std::size_t(player))) : 0; }

std::string ShellCtx::statistics_item_name(const std::string& id, StatKind kind) const {
    if (kind != StatKind::Upgrade) return unit_name(id);
    const std::string* s = fe.cat_.strings().find("Upgrade/Name/" + id);
    return s && !s->empty() ? *s : id;
}

const IconAtlas::Icon* ShellCtx::statistics_icon(const std::string& id, StatKind kind) {
    std::optional<std::string> path;
    if (kind == StatKind::Upgrade) path = fe.cat_.scalar("CUpgrade", id, "Icon");
    if (!path || path->empty()) path = fe.cat_.button_icon(id);
    return path && !path->empty() ? data_image(*path) : nullptr;
}

}
