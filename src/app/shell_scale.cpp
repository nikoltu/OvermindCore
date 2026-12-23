#include "omc/app/shell_scale.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "omc/app/shell_ui.hpp"

namespace omc::app::shell {

namespace {

constexpr float kDragStartMm = 1.5f;
constexpr float kDragStartPx = 8.0f;
constexpr float kWheelStep = 0.12f;
constexpr float kFollowMargin = 0.03f;

bool ends_with(const std::string& s, const std::string& tail) {
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

bool list_drag_old() {
    static const bool old = std::getenv("OMC_SHELL_LIST_DRAG_OLD") != nullptr;
    return old;
}

float outside(float v, float lo, float hi) { return v < lo ? lo - v : (v > hi ? v - hi : 0.0f); }

}

int shell_scale_option(const ShellSettings& settings) {
    if (!settings.has(kShellScaleKey)) return kShellScaleAuto;
    const int want = settings.get_int(kShellScaleKey, kShellScaleOptions[0]);
    int best = kShellScaleOptions[0];
    for (const int o : kShellScaleOptions)
        if (std::abs(o - want) < std::abs(best - want)) best = o;
    return best;
}

float shell_auto_scale(float screen_height_mm) {
    if (!(screen_height_mm > 0.0f)) return 1.0f;
    const float mm = screen_height_mm / layout::kCanvasH;
    const float want = std::max(kTouchRowMm / (kRowUnits * mm), kSmallLetterMm / (kSmallLetterUnits * mm));
    return std::clamp(want, 1.0f, kAutoScaleMax);
}

float shell_scale(float screen_height_mm, int option_percent) {
    if (std::getenv("OMC_SHELL_SCALE_OLD")) return 1.0f;
    static const bool old = std::getenv("OMC_SHELL_SCALE_OPTION_OLD") != nullptr;
    const float fixed = float(option_percent) / 100.0f;
    float s = option_percent == kShellScaleAuto ? shell_auto_scale(screen_height_mm) : (old ? shell_auto_scale(screen_height_mm) * fixed : fixed);
    if (const char* forced = std::getenv("OMC_SHELL_SCALE")) s = float(std::atof(forced));
    return std::clamp(s, 1.0f, kScaleMax);
}

int touch_list_row(float mm_per_px, bool touch) {
    static const bool old = std::getenv("OMC_SHELL_TOUCH_ROW_OLD") != nullptr;
    if (old || !touch || !(mm_per_px > 0.0f)) return 0;
    return int(std::ceil(kListRowMm / mm_per_px));
}

ShellPage shell_page(std::uint32_t view_w, std::uint32_t view_h, float scale) {
    ShellPage p{view_w, view_h, view_w, view_h};
    if (!(scale > 1.0f)) return p;
    p.h = std::uint32_t(std::lround(float(view_h) * scale));
    if (p.h == view_h) return p;
    p.w = std::max(view_w, std::uint32_t(std::lround(float(p.h) * kPageAspect)));
    return p;
}

render::InputState TouchRest::map(const render::InputState& in, bool touch) {
    render::InputState out = in;
    static const bool old = std::getenv("OMC_SHELL_TOUCH_REST_OLD") != nullptr;
    const bool moved = seen_ && (in.mouse_x != x_ || in.mouse_y != y_);
    const bool rests = touch && !old && !in.left_down && !down_ && !moved && in.wheel == 0.0f;
    seen_ = true;
    x_ = in.mouse_x;
    y_ = in.mouse_y;
    down_ = in.left_down;
    if (rests) out.mouse_x = out.mouse_y = -1.0f;
    return out;
}

void ShellPager::enter(int page_key) {
    if (page_key == page_key_) return;
    page_key_ = page_key;
    x_ = y_ = 0.0f;
    snap_x_ = snap_y_ = 0.0f;
    drag_ = drag_ == Drag::None ? Drag::None : Drag::Control;
    span_known_ = centred_ = false;
    shown_key_.clear();
    controls_.clear();
}

void ShellPager::sideways(const ShellPage& page, float& lo, float& hi) const {
    const float most = float(page.w - page.view_w);
    lo = 0.0f;
    hi = most;
    if (!span_known_ || span_page_ != page.w || span_x1_ <= span_x0_) return;
    const float m = std::round(float(page.view_h) * kFollowMargin);
    lo = std::clamp(float(span_x0_) - m, 0.0f, most);
    hi = std::clamp(float(span_x1_) + m - float(page.view_w), 0.0f, most);
}

bool ShellPager::measured(const ShellPage& page, const UiState& st, const std::vector<Control>& controls, int x0, int x1) {
    static const bool old = std::getenv("OMC_SHELL_CROP_OLD") != nullptr;
    if (old) return false;
    ui::PaintSpan all{true, int(page.w), x0, x1}, box{true, int(page.w)};
    for (const Control& c : controls) {
        all.note(c.rect.x0, c.rect.x1, !c.region);
        if (!st.modal.empty() && (c.id == st.modal || c.id.compare(0, st.modal.size() + 1, st.modal + "/") == 0)) box.note(c.rect.x0, c.rect.x1, true);
    }
    const ui::PaintSpan& now = box.x1 > box.x0 ? box : all;
    const float was = x_;
    const bool first = !span_known_ || span_page_ != page.w || span_modal_ != st.modal;
    if (first) centred_ = false;
    span_x0_ = std::max(0, first ? now.x0 : std::min(span_x0_, now.x0));
    span_x1_ = std::min(int(page.w), first ? now.x1 : std::max(span_x1_, now.x1));
    span_known_ = true;
    span_page_ = page.w;
    span_modal_ = st.modal;
    clamp(page);
    return std::lround(x_) != std::lround(was);
}

void ShellPager::clamp(const ShellPage& page) {
    float lo = 0.0f, hi = 0.0f;
    sideways(page, lo, hi);
    if (hi < lo) {
        if (!centred_) x_ = (lo + hi) * 0.5f;
        centred_ = true;
        std::swap(lo, hi);
    }
    x_ = std::clamp(x_, lo, hi);
    y_ = std::clamp(y_, 0.0f, float(page.h - page.view_h));
}

Rect ShellPager::window(const ShellPage& page) {
    clamp(page);
    const int x = int(std::lround(x_)), y = int(std::lround(y_));
    return Rect{x, y, x + int(page.view_w), y + int(page.view_h)};
}

std::string ShellPager::list_under(const UiState& st, float x, float y) const {
    if (!list_drag_old())
        for (const Control& c : controls_)
            if (c.region && c.id == "lobby/window" && c.rect.hit(x, y)) return std::string();
    for (const Control& c : st.order) {
        const auto m = st.list_metrics.find(c.id);
        if (m != st.list_metrics.end() && m->second.first > m->second.second && c.rect.hit(x, y)) return c.id;
    }
    return std::string();
}

void ShellPager::scroll_by(const ShellPage& page, UiState& st, float dx, float dy) {
    float lo = 0.0f, hi = 0.0f;
    sideways(page, lo, hi);
    if (hi > lo) x_ -= dx;
    if (!list_.empty()) {
        const auto m = st.list_metrics.find(list_);
        if (m != st.list_metrics.end()) {
            int& at = st.scroll_px[list_];
            const float want = float(at) + list_rest_ - dy;
            const float got = std::clamp(want, 0.0f, float(std::max(0, m->second.first - m->second.second)));
            at = int(std::floor(got));
            list_rest_ = got - float(at);
            dy = got - want;
        }
    }
    y_ -= dy;
    clamp(page);
}

void ShellPager::scroll_drop(UiState& st, float dy) {
    drop_at_ = std::clamp(drop_at_ - dy / float(std::max(1, st.drop.pitch)), 0.0f, float(st.drop.last_first));
    const int first = int(std::lround(drop_at_));
    st.scroll_px[st.open_dropdown] = first;
    st.caret = std::size_t(std::clamp(int(st.caret), first, first + std::max(1, st.drop.shown) - 1));
}

void ShellPager::snap(const UiState& st, float x, float y, float mm_per_px) {
    snap_x_ = snap_y_ = 0.0f;
    if (!(mm_per_px > 0.0f) || !st.open_dropdown.empty()) return;
    for (const Control& c : controls_)
        if (!c.region && c.rect.hit(x, y)) return;
    const float want = kTouchRowMm / mm_per_px;
    float best = 0.0f;
    const Control* hit = nullptr;
    for (const Control& c : st.order) {
        if (c.rect.empty()) continue;
        if (st.list_metrics.count(c.id)) {
            if (c.rect.hit(x, y)) return;
            continue;
        }
        const float dx = outside(x, float(c.rect.x0), float(c.rect.x1 - 1)), dy = outside(y, float(c.rect.y0), float(c.rect.y1 - 1));
        if (dx > std::max(0.0f, want - float(c.rect.w())) * 0.5f || dy > std::max(0.0f, want - float(c.rect.h())) * 0.5f) continue;
        const float d = std::hypot(dx, dy);
        if (hit && d >= best) continue;
        hit = &c;
        best = d;
    }
    if (!hit) return;
    snap_x_ = std::clamp(x, float(hit->rect.x0), float(hit->rect.x1 - 1)) - x;
    snap_y_ = std::clamp(y, float(hit->rect.y0), float(hit->rect.y1 - 1)) - y;
}

render::InputState ShellPager::map(const render::InputState& in, const ShellPage& page, UiState& st, float mm_per_px, bool touch) {
    render::InputState out = in;
    out.view_w = page.w;
    out.view_h = page.h;
    if (!page.zoomed() && (!touch || list_drag_old())) {
        down_ = in.left_down;
        return out;
    }
    clamp(page);
    if (page.zoomed() && in.wheel != 0.0f && st.open_dropdown.empty() && (in.shift || list_under(st, in.mouse_x + x_, in.mouse_y + y_).empty())) {
        const float step = (in.wheel > 0.0f ? -1.0f : 1.0f) * kWheelStep * float(page.view_h);
        float lo = 0.0f, hi = 0.0f;
        sideways(page, lo, hi);
        if (!in.shift) y_ += step;
        else if (hi > lo) x_ += step;
        clamp(page);
        out.wheel = 0.0f;
    }
    if (in.left_down && !down_) {
        drag_ = Drag::Undecided;
        start_x_ = last_x_ = in.mouse_x;
        start_y_ = last_y_ = in.mouse_y;
        list_ = st.open_dropdown.empty() ? list_under(st, in.mouse_x + x_, in.mouse_y + y_) : std::string();
        list_rest_ = 0.0f;
        drop_ = !list_drag_old() && !st.open_dropdown.empty() && st.drop.last_first > 0 && st.drop.area.hit(in.mouse_x + x_, in.mouse_y + y_);
        if (drop_) drop_at_ = float(st.scroll_px[st.open_dropdown]);
        if (page.zoomed()) snap(st, in.mouse_x + x_, in.mouse_y + y_, mm_per_px);
    } else if (in.left_down) {
        const float far = mm_per_px > 0.0f ? kDragStartMm / mm_per_px : kDragStartPx;
        if (drag_ == Drag::Undecided && std::hypot(in.mouse_x - start_x_, in.mouse_y - start_y_) >= far) {
            bool own = ends_with(st.pressed, "/scroll");
            for (const Control& c : st.order) own = own || (!st.pressed.empty() && c.id == st.pressed && c.takes_lr);
            drag_ = own ? Drag::Control : Drag::Scroll;
            snap_x_ = snap_y_ = 0.0f;
        }
        if (drag_ == Drag::Scroll) {
            st.pressed.clear();
            if (!drop_) scroll_by(page, st, in.mouse_x - last_x_, in.mouse_y - last_y_);
            else if (!st.open_dropdown.empty()) scroll_drop(st, in.mouse_y - last_y_);
        }
        if (drag_ != Drag::Undecided) {
            last_x_ = in.mouse_x;
            last_y_ = in.mouse_y;
        }
    } else if (!down_) {
        snap_x_ = snap_y_ = 0.0f;
    }
    if (!in.left_down) drag_ = Drag::None;
    down_ = in.left_down;
    if (in.mouse_x < 0.0f && in.mouse_y < 0.0f) return out;
    out.mouse_x = in.mouse_x + float(std::lround(x_)) + snap_x_;
    out.mouse_y = in.mouse_y + float(std::lround(y_)) + snap_y_;
    return out;
}

bool ShellPager::wants_rects(const UiState& st) {
    const std::string key = st.modal + "|" + st.open_dropdown + "|" + (st.keyboard_mode ? st.focus : std::string());
    if (key == shown_key_) return false;
    shown_key_ = key;
    return key != "||";
}

void ShellPager::follow(const ShellPage& page, const UiState& st, const std::vector<Control>& controls) {
    Rect r;
    const auto add = [&r](const Rect& o) {
        if (o.empty()) return;
        r = r.empty() ? o : Rect{std::min(r.x0, o.x0), std::min(r.y0, o.y0), std::max(r.x1, o.x1), std::max(r.y1, o.y1)};
    };
    if (!st.open_dropdown.empty()) {
        for (const Control& c : controls)
            if (c.id == st.open_dropdown || c.id.compare(0, st.open_dropdown.size() + 1, st.open_dropdown + "/") == 0) add(c.rect);
    } else if (st.keyboard_mode && !st.focus.empty()) {
        for (const Control& c : st.order)
            if (c.id == st.focus) add(c.rect);
    } else if (!st.modal.empty()) {
        for (const Control& c : controls)
            if (c.region && c.id == st.modal) add(c.rect);
    }
    if (!r.empty()) show(page, r);
}

void ShellPager::show(const ShellPage& page, Rect r) {
    const int m = int(std::lround(float(page.view_h) * kFollowMargin));
    const auto axis = [m](float at, int lo, int hi, int view) {
        if (hi - lo + 2 * m > view) return float(lo - (hi - lo > view ? 0 : (view - (hi - lo)) / 2));
        return std::clamp(at, float(hi + m - view), float(lo - m));
    };
    x_ = axis(x_, r.x0, r.x1, int(page.view_w));
    y_ = axis(y_, r.y0, r.y1, int(page.view_h));
    clamp(page);
}

void ShellPager::load(const ShellPage& page, const std::vector<std::uint8_t>& view, std::vector<std::uint8_t>& canvas) {
    canvas.resize(std::size_t(page.w) * page.h * 4);
    if (view.size() < std::size_t(page.view_w) * page.view_h * 4) return;
    const Rect win = window(page);
    const std::size_t row = std::size_t(page.view_w) * 4;
    for (std::uint32_t y = 0; y < page.view_h; ++y)
        std::copy_n(view.begin() + std::ptrdiff_t(y * row), row,
                    canvas.begin() + std::ptrdiff_t((std::size_t(win.y0) + y) * page.w * 4 + std::size_t(win.x0) * 4));
}

void ShellPager::store(const ShellPage& page, const std::vector<std::uint8_t>& canvas, std::vector<std::uint8_t>& view) {
    const Rect win = window(page);
    const std::size_t row = std::size_t(page.view_w) * 4;
    view.resize(row * page.view_h);
    for (std::uint32_t y = 0; y < page.view_h; ++y)
        std::copy_n(canvas.begin() + std::ptrdiff_t((std::size_t(win.y0) + y) * page.w * 4 + std::size_t(win.x0) * 4), row,
                    view.begin() + std::ptrdiff_t(y * row));
    const int thick = std::max(2, int(page.view_h) / 160), w = int(page.view_w), h = int(page.view_h);
    if (page.h > page.view_h) {
        const int len = int(std::int64_t(h) * h / page.h), at = int(std::int64_t(h) * win.y0 / page.h);
        draw::fill_a_c(view, page.view_w, page.view_h, w - thick, at, w, at + len, 120, 190, 255, 150);
    }
    float lo = 0.0f, hi = 0.0f;
    sideways(page, lo, hi);
    if (hi > lo) {
        const int all = w + int(hi - lo), from = win.x0 - int(lo);
        const int len = int(std::int64_t(w) * w / all), at = int(std::int64_t(w) * from / all);
        draw::fill_a_c(view, page.view_w, page.view_h, at, h - thick, at + len, h, 120, 190, 255, 150);
    }
}

std::string ShellPager::signature() const {
    char buf[48];
    std::snprintf(buf, sizeof buf, "%ld,%ld|", std::lround(x_), std::lround(y_));
    return buf;
}

}
