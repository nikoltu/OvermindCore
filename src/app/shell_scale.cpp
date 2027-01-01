#include "omc/app/shell_scale.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "omc/app/shell_ui.hpp"
#include "omc/platform/touch_input.hpp"

namespace omc::app::shell {

namespace {

constexpr float kDragStartMm = 1.5f;
constexpr float kDragStartPx = 8.0f;
constexpr float kWheelStep = 0.12f;
constexpr float kFollowMargin = 0.03f;
constexpr float kGlideMs = 325.0f;
constexpr float kSpeedMs = 40.0f;
constexpr float kGlideStartMm = 0.03f;
constexpr float kGlideStopMm = 0.004f;

bool ends_with(const std::string& s, const std::string& tail) {
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

bool list_drag_old() {
    static const bool old = std::getenv("OMC_SHELL_LIST_DRAG_OLD") != nullptr;
    return old;
}

float finger_row_mm() {
    const float dp = omc::platform::screen_height_dp(), mm = omc::platform::screen_height_mm();
    const float real = kTouchRowDp * omc::platform::kDpMm;
    return dp > 0.0f && mm > 0.0f ? std::clamp(kTouchRowDp * mm / dp, real, 1.5f * real) : real;
}

bool field_old() {
    static const bool old = std::getenv("OMC_SHELL_FIELD_FOLLOW_OLD") != nullptr;
    return old;
}

bool lobby_list_old() {
    static const bool old = std::getenv("OMC_SHELL_LOBBY_LIST_OLD") != nullptr;
    return old;
}

bool glide_old() {
    static const bool old = std::getenv("OMC_SHELL_GLIDE_OLD") != nullptr;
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
    static const bool low = std::getenv("OMC_SHELL_TOUCH_FIT_OLD") != nullptr;
    return int(std::ceil((low ? kListRowMm : finger_row_mm()) / mm_per_px));
}

ShellPage shell_page(std::uint32_t view_w, std::uint32_t view_h, float scale) {
    ShellPage p{view_w, view_h, view_w, view_h, 0, 0, view_w, view_h};
    if (!(scale > 1.0f)) return p;
    p.h = std::uint32_t(std::lround(float(view_h) * scale));
    if (p.h == view_h) return p;
    p.w = std::max(view_w, std::uint32_t(std::lround(float(p.h) * kPageAspect)));
    return p;
}

bool touch_fit(bool touch, int option_percent) {
    static const bool old = std::getenv("OMC_SHELL_TOUCH_FIT_OLD") != nullptr;
    return touch && !old && option_percent == kShellScaleAuto && !std::getenv("OMC_SHELL_SCALE_OLD") && !std::getenv("OMC_SHELL_SCALE");
}

bool page_tall_old() {
    static const bool old = std::getenv("OMC_SHELL_PAGE_TALL_OLD") != nullptr;
    return old;
}

ShellPage touch_page(std::uint32_t view_w, std::uint32_t view_h, float mm_per_px, bool own_rows, const omc::platform::ScreenCover& cover) {
    static const char* const asked = std::getenv("OMC_SHELL_TOUCH_ASPECT");
    static const float aspect = asked ? std::clamp(float(std::atof(asked)), 4.0f / 3.0f, kPageAspect) : kTouchPageAspect;
    const bool tall = page_tall_old();
    const auto part = [](float share, std::uint32_t of) { return int(std::lround(share * float(of))); };
    ShellPage p{view_w, view_h, view_w, view_h, part(cover.left, view_w), part(cover.top, view_h), view_w, view_h};
    p.see_w = p.w = view_w - std::uint32_t(p.x + part(cover.right, view_w));
    p.see_h = p.h = view_h - std::uint32_t(p.y + part(cover.bottom, view_h));
    const int keys = field_old() ? 0 : int(std::lround(omc::platform::screen_keyboard() * float(view_h)));
    const auto above_keys = [&p, keys, view_h]() {
        if (keys > 0) p.see_h = std::min(p.see_h, std::uint32_t(std::max(int(view_h) / 5, int(view_h) - keys - p.y)));
        return p;
    };
    if (own_rows || !p.see_w || !p.see_h) return above_keys();
    const float fit = float(p.see_w) / aspect;
    if (fit < float(p.see_h)) {
        p.h = std::uint32_t(std::lround(fit));
        p.y += int(p.see_h - p.h) / 2;
        p.see_h = p.h;
    } else if (tall && mm_per_px > 0.0f) {
        const float want = finger_row_mm() / mm_per_px / kRowUnits * layout::kCanvasH;
        p.h = std::max(p.see_h, std::uint32_t(std::lround(std::min(fit, want))));
    }
    return above_keys();
}

render::InputState TouchRest::map(const render::InputState& in, bool touch) {
    render::InputState out = in;
    static const bool old = std::getenv("OMC_SHELL_TOUCH_REST_OLD") != nullptr;
    const bool moved = seen_ && (in.mouse_x != x_ || in.mouse_y != y_);
    static const bool lights = std::getenv("OMC_SHELL_TOUCH_HOVER_OLD") != nullptr;
    const bool still = !moved || (!lights && !omc::platform::touch_pen_last());
    const bool rests = touch && !old && !in.left_down && !down_ && still && in.wheel == 0.0f;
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
    speed_x_ = speed_y_ = 0.0f;
    drag_ = drag_ == Drag::None ? Drag::None : Drag::Control;
    span_known_ = centred_ = false;
    shown_key_.clear();
    controls_.clear();
}

void ShellPager::sideways(const ShellPage& page, float& lo, float& hi) const {
    const float most = float(page.w - page.see_w);
    lo = 0.0f;
    hi = most;
    if (!span_known_ || span_page_ != page.w || span_x1_ <= span_x0_) return;
    const float m = std::round(float(page.view_h) * kFollowMargin);
    lo = std::clamp(float(span_x0_) - m, 0.0f, most);
    hi = std::clamp(float(span_x1_) + m - float(page.see_w), 0.0f, most);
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
    static const bool keep_old = std::getenv("OMC_PAGE_KEEP_OLD") != nullptr;
    if (!keep_old && sized_h_ && page.w && page.h && (sized_w_ != page.w || sized_h_ != page.h)) {
        x_ *= float(page.w) / float(sized_w_);
        y_ *= float(page.h) / float(sized_h_);
    }
    sized_w_ = page.w;
    sized_h_ = page.h;
    float lo = 0.0f, hi = 0.0f;
    sideways(page, lo, hi);
    if (hi < lo) {
        if (!centred_) x_ = (lo + hi) * 0.5f;
        centred_ = true;
        std::swap(lo, hi);
    }
    x_ = std::clamp(x_, lo, hi);
    y_ = std::clamp(y_, 0.0f, float(page.h - page.see_h));
}

Rect ShellPager::window(const ShellPage& page) {
    clamp(page);
    const int x = int(std::lround(x_)) - page.x, y = int(std::lround(y_)) - page.y;
    return Rect{x, y, x + int(page.view_w), y + int(page.view_h)};
}

bool ShellPager::can_scroll(const ShellPage& page, float dx, float dy) const {
    static const bool old = std::getenv("OMC_SHELL_TOUCH_SLIP_OLD") != nullptr;
    if (old) return true;
    if (std::fabs(dy) >= std::fabs(dx)) return page.h > page.see_h || !list_.empty() || drop_;
    float lo = 0.0f, hi = 0.0f;
    sideways(page, lo, hi);
    return hi > lo;
}

std::string ShellPager::list_under(const UiState& st, float x, float y) const {
    bool behind = false, own = false;
    if (!list_drag_old())
        for (const Control& c : controls_) {
            if (!c.region || !c.rect.hit(x, y)) continue;
            behind = behind || c.id == "lobby/window";
            own = own || c.id == "lobby/list";
        }
    if (behind && (!own || lobby_list_old())) return std::string();
    for (const Control& c : st.order) {
        const auto m = st.list_metrics.find(c.id);
        if (m != st.list_metrics.end() && m->second.first > m->second.second && c.rect.hit(x, y)) return c.id;
    }
    return std::string();
}

void ShellPager::scroll_by(const ShellPage& page, UiState& st, float dx, float dy, bool pass_on) {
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
            dy = pass_on ? got - want : 0.0f;
            if (!pass_on && got != want) speed_y_ = 0.0f;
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

void ShellPager::glide(const ShellPage& page, UiState& st, float dt) {
    if (speed_x_ == 0.0f && speed_y_ == 0.0f) return;
    if (drop_ && st.open_dropdown.empty()) {
        speed_x_ = speed_y_ = 0.0f;
        return;
    }
    const float x = x_, y = y_;
    if (drop_) {
        const float at = drop_at_;
        scroll_drop(st, speed_y_ * dt);
        if (drop_at_ == at) speed_y_ = 0.0f;
    } else {
        scroll_by(page, st, speed_x_ * dt, speed_y_ * dt, false);
        if (x_ == x) speed_x_ = 0.0f;
        if (list_.empty() && y_ == y) speed_y_ = 0.0f;
    }
    const float left = std::exp(-dt / kGlideMs);
    speed_x_ *= left;
    speed_y_ *= left;
}

void ShellPager::snap(const UiState& st, float x, float y, float mm_per_px) {
    snap_x_ = snap_y_ = 0.0f;
    if (!(mm_per_px > 0.0f) || !st.open_dropdown.empty()) return;
    for (const Control& c : controls_)
        if (!c.region && c.rect.hit(x, y)) return;
    static const bool old = std::getenv("OMC_TOUCH_LEAST_OLD") != nullptr;
    const float want = kTouchRowMm / mm_per_px, least = old ? 0.0f : kTouchLeastMm / mm_per_px;
    float best = 0.0f;
    const Control* hit = nullptr;
    for (const Control& c : st.order) {
        if (c.rect.empty()) continue;
        if (st.list_metrics.count(c.id)) {
            if (c.rect.hit(x, y)) return;
            continue;
        }
        const float dx = outside(x, float(c.rect.x0), float(c.rect.x1 - 1)), dy = outside(y, float(c.rect.y0), float(c.rect.y1 - 1));
        const auto far = [&](int size) { return std::max({0.0f, (want - float(size)) * 0.5f, least - float(size)}); };
        if (dx > far(c.rect.w()) || dy > far(c.rect.h())) continue;
        const float d = std::hypot(dx, dy);
        if (hit && d >= best) continue;
        hit = &c;
        best = d;
    }
    if (!hit) return;
    snap_x_ = std::clamp(x, float(hit->rect.x0), float(hit->rect.x1 - 1)) - x;
    snap_y_ = std::clamp(y, float(hit->rect.y0), float(hit->rect.y1 - 1)) - y;
}

render::InputState ShellPager::map(const render::InputState& host, const ShellPage& page, UiState& st, float mm_per_px, bool touch) {
    render::InputState in = host;
    if (in.mouse_x >= 0.0f || in.mouse_y >= 0.0f) {
        in.mouse_x -= float(page.x);
        in.mouse_y -= float(page.y);
    }
    render::InputState out = in;
    out.view_w = page.w;
    out.view_h = page.h;
    if (!page.zoomed() && (!touch || list_drag_old())) {
        down_ = in.left_down;
        return out;
    }
    clamp(page);
    see_h_ = page.see_h;
    const float dt = std::clamp(st.clock_ms - clock_, 0.0f, 50.0f);
    clock_ = st.clock_ms;
    if (in.wheel != 0.0f) speed_x_ = speed_y_ = 0.0f;
    if (page.zoomed() && in.wheel != 0.0f && st.open_dropdown.empty() && (in.shift || list_under(st, in.mouse_x + x_, in.mouse_y + y_).empty())) {
        const float step = (in.wheel > 0.0f ? -1.0f : 1.0f) * kWheelStep * float(page.view_h);
        float lo = 0.0f, hi = 0.0f;
        sideways(page, lo, hi);
        if (!in.shift) y_ += step;
        else if (hi > lo) x_ += step;
        clamp(page);
        out.wheel = 0.0f;
    }
    if (in.left_down && !down_ && (speed_x_ != 0.0f || speed_y_ != 0.0f)) {
        drag_ = Drag::Caught;
        speed_x_ = speed_y_ = 0.0f;
    } else if (in.left_down && !down_) {
        drag_ = Drag::Undecided;
        start_x_ = last_x_ = in.mouse_x;
        start_y_ = last_y_ = in.mouse_y;
        list_ = st.open_dropdown.empty() ? list_under(st, in.mouse_x + x_, in.mouse_y + y_) : std::string();
        list_rest_ = 0.0f;
        drop_ = !list_drag_old() && !st.open_dropdown.empty() && st.drop.last_first > 0 && st.drop.area.hit(in.mouse_x + x_, in.mouse_y + y_);
        if (drop_) drop_at_ = float(st.scroll_px[st.open_dropdown]);
        if (page.zoomed() || touch_fit(touch, kShellScaleAuto)) snap(st, in.mouse_x + x_, in.mouse_y + y_, mm_per_px);
    } else if (in.left_down) {
        const float far = mm_per_px > 0.0f ? kDragStartMm / mm_per_px : kDragStartPx;
        if ((drag_ == Drag::Undecided || drag_ == Drag::Caught) && std::hypot(in.mouse_x - start_x_, in.mouse_y - start_y_) >= far) {
            bool own = ends_with(st.pressed, "/scroll");
            for (const Control& c : st.order) own = own || (!st.pressed.empty() && c.id == st.pressed && c.takes_lr);
            const bool moves = !touch || can_scroll(page, in.mouse_x - start_x_, in.mouse_y - start_y_);
            drag_ = own ? Drag::Control : moves ? Drag::Scroll : Drag::Undecided;
            if (drag_ != Drag::Undecided) snap_x_ = snap_y_ = 0.0f;
        }
        if (drag_ == Drag::Scroll && dt > 0.0f && touch && !glide_old()) {
            const float take = std::min(1.0f, dt / kSpeedMs);
            speed_x_ += ((in.mouse_x - last_x_) / dt - speed_x_) * take;
            speed_y_ += ((in.mouse_y - last_y_) / dt - speed_y_) * take;
        }
        if (drag_ == Drag::Scroll) {
            st.pressed.clear();
            if (!drop_) scroll_by(page, st, in.mouse_x - last_x_, in.mouse_y - last_y_);
            else if (!st.open_dropdown.empty()) scroll_drop(st, in.mouse_y - last_y_);
        }
        if (drag_ != Drag::Undecided && drag_ != Drag::Caught) {
            last_x_ = in.mouse_x;
            last_y_ = in.mouse_y;
        }
    } else if (!down_) {
        snap_x_ = snap_y_ = 0.0f;
    }
    const bool parks = touch && !glide_old() && (drag_ == Drag::Scroll || drag_ == Drag::Caught);
    if (!in.left_down) {
        const float mm = mm_per_px > 0.0f ? mm_per_px : 0.1f;
        const float least = (drag_ == Drag::Scroll ? kGlideStartMm : kGlideStopMm) / mm;
        if (std::fabs(speed_x_) < least) speed_x_ = 0.0f;
        if (std::fabs(speed_y_) < least) speed_y_ = 0.0f;
        glide(page, st, dt);
        drag_ = Drag::None;
    }
    down_ = in.left_down;
    if (parks) {
        out.left_down = out.left_pressed = out.left_released = false;
        out.mouse_x = out.mouse_y = -1.0f;
        return out;
    }
    if (host.mouse_x < 0.0f && host.mouse_y < 0.0f) return out;
    out.mouse_x = in.mouse_x + float(std::lround(x_)) + snap_x_;
    out.mouse_y = in.mouse_y + float(std::lround(y_)) + snap_y_;
    return out;
}

bool ShellPager::wants_rects(const UiState& st) {
    std::string key = st.modal + "|" + st.open_dropdown + "|" + (st.keyboard_mode ? st.focus : std::string());
    if (st.text_input && !st.edit_field.empty() && !field_old()) key += "|" + st.edit_field + std::to_string(see_h_);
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
    if (st.text_input && !st.edit_field.empty() && !field_old()) {
        for (const Control& c : controls)
            if (c.id == st.edit_field) add(c.rect);
    } else if (!st.open_dropdown.empty()) {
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
    x_ = axis(x_, r.x0, r.x1, int(page.see_w));
    y_ = axis(y_, r.y0, r.y1, int(page.see_h));
    clamp(page);
}

void ShellPager::load(const ShellPage& page, const std::vector<std::uint8_t>& view, std::vector<std::uint8_t>& canvas) {
    canvas.resize(std::size_t(page.w) * page.h * 4);
    if (view.size() < std::size_t(page.view_w) * page.view_h * 4) return;
    const Rect win = window(page);
    const int x0 = std::max(0, -win.x0), x1 = std::min(int(page.view_w), int(page.w) - win.x0);
    if (x1 <= x0) return;
    for (int y = std::max(0, -win.y0); y < std::min(int(page.view_h), int(page.h) - win.y0); ++y)
        std::copy_n(view.begin() + std::ptrdiff_t((std::size_t(y) * page.view_w + std::size_t(x0)) * 4), std::size_t(x1 - x0) * 4,
                    canvas.begin() + std::ptrdiff_t((std::size_t(win.y0 + y) * page.w + std::size_t(win.x0 + x0)) * 4));
}

void ShellPager::store(const ShellPage& page, const std::vector<std::uint8_t>& canvas, std::vector<std::uint8_t>& view) {
    const Rect win = window(page);
    const std::size_t row = std::size_t(page.view_w) * 4;
    view.resize(row * page.view_h);
    const int x0 = std::max(0, -win.x0), x1 = std::min(int(page.view_w), int(page.w) - win.x0);
    if (x1 <= x0 || !page.h) return;
    for (int y = 0; y < int(page.view_h); ++y) {
        const int at = std::clamp(win.y0 + y, 0, int(page.h) - 1);
        const std::size_t from = std::size_t(at) * page.w * 4;
        const auto to = view.begin() + std::ptrdiff_t(std::size_t(y) * row);
        if (at != win.y0 + y) {
            for (int x = 0; x < int(page.view_w); ++x) std::copy_n(canvas.begin() + std::ptrdiff_t(from + page.w / 2 * 4), 4, to + std::ptrdiff_t(x) * 4);
            continue;
        }
        std::copy_n(canvas.begin() + std::ptrdiff_t(from + std::size_t(win.x0 + x0) * 4), std::size_t(x1 - x0) * 4, to + std::ptrdiff_t(x0) * 4);
        for (int x = 0; x < x0; ++x) std::copy_n(to + std::ptrdiff_t(x0) * 4, 4, to + std::ptrdiff_t(x) * 4);
        for (int x = x1; x < int(page.view_w); ++x) std::copy_n(to + std::ptrdiff_t(x1 - 1) * 4, 4, to + std::ptrdiff_t(x) * 4);
    }
    bars(page, view);
}

void ShellPager::bars(const ShellPage& page, std::vector<std::uint8_t>& view) {
    const Rect win = window(page);
    const int thick = std::max(2, int(page.view_h) / 160), w = int(page.view_w), h = int(page.view_h);
    if (page.h > page.see_h) {
        const int room = int(page.see_h), right = page.x + int(page.see_w);
        const int len = int(std::int64_t(room) * room / page.h), at = page.y + int(std::int64_t(room) * std::lround(y_) / page.h);
        draw::fill_a_c(view, page.view_w, page.view_h, right - thick, at, right, at + len, 120, 190, 255, 150);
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
