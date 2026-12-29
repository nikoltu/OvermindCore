#include "omc/app/replay_bar.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "omc/app/overlay_draw.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/ui_theme.hpp"

namespace omc::app {

namespace {

bool inside(const ui::Rect& r, float x, float y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }

std::string seat_detail(const ReplaySeatRow& s) {
    char buf[128];
    std::snprintf(buf, sizeof buf, "M %d  G %d  S %d/%d  +%d -%d", s.minerals, s.gas, s.supply_used, s.supply_max, s.made, s.lost);
    return buf;
}

int clamp_tick(const ReplayBarView& v, long long tick) { return int(std::clamp<long long>(tick, 0, std::max(0, v.total))); }

}

std::string ReplayBar::clock_text(int tick, int per_second) {
    const int s = std::max(0, tick) / std::max(1, per_second);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%d:%02d", s / 60, s % 60);
    return buf;
}

bool ReplayBar::own_row_old() {
    static const bool old = std::getenv("OMC_REPLAY_OWN_ROW_OLD") != nullptr;
    return old;
}

int ReplayBar::shown_tick(const ReplayBarView& v) const { return dragging_ ? drag_tick_ : v.tick; }

ReplayBarPlaces ReplayBar::places(std::uint32_t w, std::uint32_t h, const ui::Rect& panel, int finger, const omc::platform::ScreenCover& cover,
                                  const ReplayBarView& v) const {
    ReplayBarPlaces out;
    out.panel = panel;
    const float k = panel.h / 164.0f, gap = 6.0f * k;
    if (k <= 0.0f) return out;
    out.bar = {panel.x + 26.0f * k, panel.y + 66.0f * k, panel.w - 52.0f * k, 20.0f * k};
    out.touch = finger > 0 ? panel : ui::Rect{panel.x, panel.y + 55.0f * k, panel.w, 42.0f * k};
    const float row = std::max(40.0f * k, float(finger)), right = panel.x + panel.w;
    const float left = cover.left * float(w) + gap, top = cover.top * float(h) + gap;
    const bool game_panel = finger <= 0 && !own_row_old();
    if (game_panel) out.watched = {panel.x, panel.y + panel.h, panel.w, 66.0f * k};
    if (list_) {
        std::vector<ReplayBarSpot> rows;
        rows.push_back({ReplayAct::View, -1, {}, "All players", "", v.view < 0});
        for (const ReplaySeatRow& s : v.seats) rows.push_back({ReplayAct::View, s.seat, {}, s.name, seat_detail(s), v.view == s.seat});
        const float floor_y = game_panel ? out.watched.y : panel.y;
        const float room = floor_y - gap - top;
        const int per_column = std::max(1, int((room + gap) / (row + gap))), columns = (int(rows.size()) + per_column - 1) / per_column;
        const float width = std::min(panel.w, (right - left - gap * float(columns - 1)) / float(columns));
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const int c = int(i) / per_column, r = int(i) % per_column, in_column = std::min(per_column, int(rows.size()) - c * per_column);
            rows[i].rect = {right - width - float(c) * (width + gap), floor_y - float(in_column - r) * (row + gap), width, row};
            out.spots.push_back(rows[i]);
        }
        return out;
    }
    if (game_panel) {
        const auto button = [&](float u, float wide) { return ui::Rect{panel.x + u * k, panel.y + panel.h - 62.0f * k, wide * k, 51.0f * k}; };
        out.spots.push_back({v.complete ? ReplayAct::Restart : ReplayAct::Pause, 0, button(9.0f, 51.0f), "", "", false});
        if (!v.complete) out.spots.push_back({ReplayAct::Restart, 0, button(60.0f, 51.0f), "", "", false});
        const std::string seconds = std::to_string(kStepSeconds);
        out.spots.push_back({ReplayAct::Back, 0, button(253.0f, 42.0f), "-" + seconds, "", false});
        out.spots.push_back({ReplayAct::Forward, 0, button(297.0f, 43.0f), "+" + seconds, "", false});
        ReplayBarSpot who{ReplayAct::List, 0, {panel.x + 8.0f * k, out.watched.y + 7.0f * k, 281.0f * k, 52.0f * k}, "All players", "", false};
        for (const ReplaySeatRow& s : v.seats)
            if (s.seat == v.view) who.label = s.name;
        out.spots.push_back(std::move(who));
        out.spots.push_back({ReplayAct::Bars, 0, {panel.x + 340.0f * k, out.watched.y + 8.0f * k, 51.0f * k, 51.0f * k}, "", "", v.bars});
        return out;
    }
    const std::string step = std::to_string(kStepSeconds) + " s";
    std::vector<ReplayBarSpot> strip = {{ReplayAct::Restart, 0, {}, "Restart", "", false},
                                        {ReplayAct::Back, 0, {}, "-" + step, "", false},
                                        {ReplayAct::Pause, 0, {}, v.paused ? "Play" : "Pause", "", false},
                                        {ReplayAct::Forward, 0, {}, "+" + step, "", false},
                                        {ReplayAct::Slower, 0, {}, "Slower", "", false},
                                        {ReplayAct::Faster, 0, {}, "Faster", "", false}};
    const float n = float(strip.size());
    const float cell = std::min(std::max({panel.w / 3.0f - gap, float(finger), (own_row_old() ? 96.0f : 150.0f) * k}), (right - left - gap * (n - 1.0f)) / n);
    for (std::size_t i = 0; i < strip.size(); ++i)
        strip[i].rect = {right - (n - float(i)) * cell - (n - 1.0f - float(i)) * gap, panel.y - gap - row, cell, row};
    out.spots = std::move(strip);
    ReplayBarSpot who{ReplayAct::List, 0, {right - panel.w, panel.y - 2.0f * (gap + row), panel.w, row}, "View: all players", "", false};
    for (const ReplaySeatRow& s : v.seats)
        if (s.seat == v.view) who.label = "View: " + s.name, who.detail = seat_detail(s);
    out.spots.push_back(std::move(who));
    return out;
}

int ReplayBar::tick_at(const ReplayBarPlaces& at, const ReplayBarView& v, float x) const {
    if (at.bar.w <= 0.0f) return 0;
    return clamp_tick(v, std::llround(double(std::clamp((x - at.bar.x) / at.bar.w, 0.0f, 1.0f)) * double(v.total)));
}

ReplayBarCommand ReplayBar::keys(render::InputState& in, const ReplayBarView& v) {
    const int from = v.target >= 0 ? v.target : v.tick, step = kStepSeconds * v.per_second;
    ReplayBarCommand out;
    const auto take = [&](const std::string& t) {
        if (t == "Space") out = {ReplayAct::Pause, 0};
        else if (t == "Home") out = {ReplayAct::Restart, 0};
        else if (t == "PageUp") out = {ReplayAct::Seek, clamp_tick(v, (long long)from - step)};
        else if (t == "PageDown") out = {ReplayAct::Seek, clamp_tick(v, (long long)from + step)};
        else if (t == "Tab") {
            int at = 0;
            const int n = int(v.seats.size()) + 1;
            for (std::size_t i = 0; i < v.seats.size(); ++i)
                if (v.seats[i].seat == v.view) at = int(i) + 1;
            at = (at + (in.shift ? n - 1 : 1)) % n;
            out = {ReplayAct::View, at == 0 ? -1 : v.seats[std::size_t(at - 1)].seat};
        } else return false;
        return true;
    };
    in.key_tokens.erase(std::remove_if(in.key_tokens.begin(), in.key_tokens.end(), take), in.key_tokens.end());
    return out;
}

ReplayBarCommand ReplayBar::input(render::InputState& in, bool pressed, const ReplayBarPlaces& at, const ReplayBarView& v) {
    mouse_x_ = in.mouse_x;
    mouse_y_ = in.mouse_y;
    const bool down = in.left_down || in.left_pressed;
    const auto swallow = [&in] { in.left_pressed = in.left_down = in.left_released = false; };
    if (dragging_) {
        if (down) drag_tick_ = tick_at(at, v, in.mouse_x);
        swallow();
        if (down) return {};
        dragging_ = false;
        return {ReplayAct::Seek, drag_tick_};
    }
    if (held_) {
        swallow();
        held_ = down;
        return {};
    }
    if (pressed) {
        for (const ReplayBarSpot& s : at.spots) {
            if (!inside(s.rect, in.mouse_x, in.mouse_y)) continue;
            swallow();
            held_ = true;
            const int from = v.target >= 0 ? v.target : v.tick, step = kStepSeconds * v.per_second;
            switch (s.act) {
                case ReplayAct::List: list_ = true; return {};
                case ReplayAct::View: list_ = false; return {ReplayAct::View, s.value};
                case ReplayAct::Back: return {ReplayAct::Seek, clamp_tick(v, (long long)from - step)};
                case ReplayAct::Forward: return {ReplayAct::Seek, clamp_tick(v, (long long)from + step)};
                default: return {s.act, s.value};
            }
        }
        if (const int hit = replay_panel_button(at.panel, in.mouse_x, in.mouse_y)) {
            swallow();
            held_ = true;
            return {hit == 1 ? ReplayAct::Pause : hit == 2 ? ReplayAct::Slower : ReplayAct::Faster, 0};
        }
        if (inside(at.touch, in.mouse_x, in.mouse_y)) {
            drag_tick_ = tick_at(at, v, in.mouse_x);
            dragging_ = true;
            swallow();
            return {};
        }
        if (inside(at.panel, in.mouse_x, in.mouse_y) || inside(at.watched, in.mouse_x, in.mouse_y) || list_) {
            list_ = false;
            held_ = true;
            swallow();
            return {};
        }
    }
    return keys(in, v);
}

void ReplayBar::paint_watched(RetailGlue* glue, const MenuFrameTarget& t, const ReplayBarPlaces& at, const ReplayBarView& v) const {
    const ui::Rect& r = at.watched;
    const float k = at.panel.h / 164.0f;
    const auto icon = [&](const char* ref, float u, float top, int state) {
        const ui::PaintImage im = glue ? glue->image(ref) : ui::PaintImage{};
        if (!im.ok()) return;
        ui::PaintTarget target;
        target.rgba = &t.rgba;
        target.w = t.w;
        target.h = t.h;
        ui::blit_frame(target, int(r.x + u * k), int(r.y + top * k), int(r.x + (u + 51.0f) * k), int(r.y + (top + 51.0f) * k), im, ui::SliceKind::Stretch, false, k, 255, 255, 255,
                       1.0f, false, state, 3);
    };
    const bool framed = glue && glue->paint_template_at("ObserverPanel/ObserverPanelTemplate", r, t.rgba, t.w, t.h, std::vector<std::pair<std::string, std::string>>{}, ui::FrameLook{},
                                                        [](const ui::SolvedFrame& f) { return f.type == "Button" || f.type == "Label" || f.type == "ListBox"; }) > 0;
    if (!framed) draw::fill_a(t.rgba, t.w, t.h, int(r.x), int(r.y), int(r.x + r.w), int(r.y + r.h), theme::kSurface.r, theme::kSurface.g, theme::kSurface.b, 220);
    icon("@UI/ObserverPanelLockCameraButtonNormal", 289.0f, 8.0f, 2);
    icon("@UI/ObserverPanelShowStatusBarButtonNormal", 340.0f, 8.0f, v.bars ? 1 : 0);
    if (!glue) return;
    for (const ReplayBarSpot& s : at.spots) {
        if (s.act != ReplayAct::List) continue;
        std::uint8_t c[3] = {255, 255, 255};
        for (const ReplaySeatRow& p : v.seats)
            if (p.seat == v.view) c[0] = p.color[0], c[1] = p.color[1], c[2] = p.color[2];
        int x = int(s.rect.x + 14.0f * k);
        const int mid = int(s.rect.y + s.rect.h * 0.5f), mark = int(std::max(4.0f, 14.0f * k));
        if (v.view >= 0) {
            draw::fill_a(t.rgba, t.w, t.h, x, mid - mark / 2, x + mark, mid - mark / 2 + mark, c[0], c[1], c[2], 255);
            x += mark + int(10.0f * k);
        }
        glue->draw_label(t.rgba, t.w, t.h, x, int(s.rect.y), int(s.rect.x + s.rect.w - 30.0f * k), int(s.rect.y + s.rect.h), s.label, "BattlenetSmallPulldown", k, ui::FrameLook{}, 1.0f);
    }
}

void ReplayBar::paint(RetailGlue* glue, const MenuFrameTarget& t, const ReplayBarPlaces& at, const ReplayBarView& v, bool bar_drawn) const {
    if (!t.w || !t.h || t.rgba.size() < std::size_t(t.w) * t.h * 4 || at.panel.h <= 0.0f) return;
    const float k = at.panel.h / 164.0f;
    const int em = std::max(9, int(std::lround(18.0f * k)));
    const auto text = [&](float x, float y, float room, const std::string& s, theme::Rgb c) {
        draw::text_em(t.rgba, t.w, t.h, int(x), int(y), draw::text_ellipsis(s, em, 0.0f, int(room)), em, 0.0f, c.r, c.g, c.b);
    };
    const auto box = [&](const ui::Rect& r, theme::Rgb c, std::uint8_t alpha) {
        draw::fill_a(t.rgba, t.w, t.h, int(r.x), int(r.y), int(r.x + r.w), int(r.y + r.h), c.r, c.g, c.b, alpha);
    };
    const float whole = float(std::max(1, v.total));
    if (!bar_drawn) {
        box(at.panel, theme::kSurface, 220);
        box(at.bar, theme::kBorderStrong, 255);
        box({at.bar.x, at.bar.y, at.bar.w * float(shown_tick(v)) / whole, at.bar.h}, theme::kAccent, 255);
        text(at.bar.x, at.panel.y + 34.0f * k, at.bar.w, clock_text(shown_tick(v), v.per_second) + " / " + clock_text(v.total, v.per_second), theme::kTextHi);
    }
    if (v.target >= 0) {
        const float x = at.bar.x + at.bar.w * float(v.target) / whole;
        box({x - 2.0f * k, at.bar.y - 6.0f * k, 4.0f * k, at.bar.h + 12.0f * k}, theme::kAccent, 255);
        const ui::Rect run{at.bar.x, at.panel.y + 8.0f * k, at.bar.w, 6.0f * k};
        box(run, theme::kBorderStrong, 255);
        box({run.x, run.y, run.w * v.progress, run.h}, theme::kAccent, 255);
        text(at.bar.x, at.panel.y + 16.0f * k, at.bar.w,
             "Jump to " + clock_text(v.target, v.per_second) + "  " + std::to_string(int(std::lround(v.progress * 100.0f))) + " %", theme::kTextHi);
    }
    const bool game_panel = at.watched.h > 0.0f;
    if (game_panel) paint_watched(glue, t, at, v);
    for (const ReplayBarSpot& s : at.spots) {
        if (game_panel && s.act != ReplayAct::View) {
            if (s.act == ReplayAct::Back || s.act == ReplayAct::Forward) {
                const bool lit = inside(s.rect, mouse_x_, mouse_y_);
                if (glue) {
                    const float unit = 0.75f * k;
                    const int tw = int(std::lround(glue->text_width(s.label, "ReplayPanelSpeed", unit) * unit)) + 2;
                    const int x0 = int(s.rect.x + (s.rect.w - float(tw)) * 0.5f);
                    if (lit) box({s.rect.x, s.rect.y + 6.0f * k, s.rect.w, s.rect.h - 12.0f * k}, theme::kAccent, 60);
                    glue->draw_label(t.rgba, t.w, t.h, x0, int(s.rect.y + 12.0f * k), x0 + tw, int(s.rect.y + 40.0f * k), s.label, "ReplayPanelSpeed", unit, ui::FrameLook{}, 1.0f);
                } else {
                    paint_menu_button(glue, t, s.rect, s.label, ui::FrameLook{});
                }
            } else if (!glue && s.act != ReplayAct::List) {
                paint_menu_button(glue, t, s.rect, s.act == ReplayAct::Pause ? std::string(v.paused ? "Play" : "Pause") : std::string(), ui::FrameLook{});
            }
            continue;
        }
        ui::FrameLook look;
        look.hover = inside(s.rect, mouse_x_, mouse_y_) ? 1.0f : 0.0f;
        look.toggled = s.on ? 1.0f : 0.0f;
        const bool two = !s.detail.empty();
        paint_menu_button(glue, t, s.rect, s.act == ReplayAct::View || s.act == ReplayAct::List ? std::string() : s.label, look);
        if (s.act != ReplayAct::View && s.act != ReplayAct::List) continue;
        const float pad = 14.0f * k, line = float(draw::text_h_em(em)) + 2.0f * k, y = s.rect.y + (s.rect.h - line * (two ? 2.0f : 1.0f)) * 0.5f;
        if (s.on) box({s.rect.x, s.rect.y, 4.0f * k, s.rect.h}, theme::kAccent, 255);
        theme::Rgb name = theme::kTextHi;
        for (const ReplaySeatRow& p : v.seats)
            if (p.seat == (s.act == ReplayAct::View ? s.value : v.view)) name = {p.color[0], p.color[1], p.color[2]};
        text(s.rect.x + pad, y, s.rect.w - 2.0f * pad, s.label, name);
        if (two) text(s.rect.x + pad, y + line, s.rect.w - 2.0f * pad, s.detail, theme::kTextBody);
    }
}

}
