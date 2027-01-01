#include <algorithm>
#include <string>

#include "omc/app/setting_trouble.hpp"
#include "omc/app/display_question.hpp"
#include "omc/app/front_end.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/app/ui_settings.hpp"
#include "omc/app/ui_theme.hpp"
#include "omc/platform/display_control.hpp"
#include "omc/platform/touch_input.hpp"

namespace omc::app {

namespace {

using omc::platform::DisplayControl;
using omc::platform::DisplayWish;

bool inside(const ui::Rect& r, float x, float y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }

}

DisplayQuestion::Places DisplayQuestion::places(std::uint32_t w, std::uint32_t h, int finger) {
    Places p;
    const float k = float(h) / 900.0f, bh = std::max(48.0f * k, float(finger)), bw = std::min(460.0f * k, float(w) * 0.9f), height = 120.0f * k + bh;
    p.box = {(float(w) - bw) * 0.5f, (float(h) - height) * 0.5f, bw, height};
    const float pad = 20.0f * k, half = (bw - 3.0f * pad) * 0.5f, y = p.box.y + height - pad - bh;
    p.keep = {p.box.x + pad, y, half, bh};
    p.back = {p.box.x + 2.0f * pad + half, y, half, bh};
    return p;
}

DisplayQuestion::Answer DisplayQuestion::input(const render::InputState& in, const Places& at) {
    mouse_x_ = in.mouse_x;
    mouse_y_ = in.mouse_y;
    if (in.quit) return Answer::Back;
    if (std::find(in.key_tokens.begin(), in.key_tokens.end(), "Enter") != in.key_tokens.end()) return Answer::Keep;
    if (!in.left_pressed) return Answer::None;
    if (inside(at.keep, in.mouse_x, in.mouse_y)) return Answer::Keep;
    return inside(at.back, in.mouse_x, in.mouse_y) ? Answer::Back : Answer::None;
}

void DisplayQuestion::paint(const MenuFrameTarget& t, const Places& at, RetailGlue* glue, int left_ms) const {
    const float k = float(t.h) / 900.0f;
    const auto fill = [&](const ui::Rect& r, theme::Rgb c, std::uint8_t a) {
        draw::fill_a(t.rgba, t.w, t.h, int(r.x), int(r.y), int(r.x + r.w), int(r.y + r.h), c.r, c.g, c.b, a);
    };
    fill({0.0f, 0.0f, float(t.w), float(t.h)}, {0, 0, 0}, 150);
    fill({at.box.x - 2.0f, at.box.y - 2.0f, at.box.w + 4.0f, at.box.h + 4.0f}, theme::kBorderStrong, 255);
    fill(at.box, theme::kSurface, 255);
    const int em = std::max(12, int(20.0f * k));
    const auto line = [&](float y, const std::string& text, theme::Rgb c) {
        const std::string shown = draw::text_ellipsis(text, em, 0.0f, int(at.box.w - 24.0f * k));
        draw::text_em(t.rgba, t.w, t.h, int(at.box.x + (at.box.w - float(draw::text_w_em(shown, em, 0.0f))) * 0.5f), int(y), shown, em, 0.0f, c.r, c.g, c.b);
    };
    line(at.box.y + 18.0f * k, "Keep this picture?", theme::kTextHi);
    line(at.box.y + 52.0f * k, "The old one comes back in " + std::to_string((left_ms + 999) / 1000) + " s", theme::kTextBody);
    for (const bool keep : {true, false}) {
        const ui::Rect& r = keep ? at.keep : at.back;
        ui::FrameLook look;
        look.hover = inside(r, mouse_x_, mouse_y_) ? 1.0f : 0.0f;
        paint_menu_button(glue, t, r, keep ? "Keep" : "Go back", look);
    }
}

DisplayWish FrontEnd::display_wish() const {
    const DisplayMode m = display_mode_from_config([this](const std::string& k) { return settings_.get(k); });
    DisplayWish w;
    w.mode = settings_.has(kDisplayModeKey) ? settings_.display_mode() : -1;
    w.screen = {int(m.width), int(m.height), int(m.refresh_mHz)};
    w.window_w = parse_int(settings_.get(kDisplayWindowWidthKey), 0);
    w.window_h = parse_int(settings_.get(kDisplayWindowHeightKey), 0);
    if (w.mode < 0 && w.window_w > 0) w.mode = omc::platform::kDisplayWindowed;
    w.window_pick = window_pick_;
    return w;
}

bool FrontEnd::store_display(const DisplayWish& w) {
    window_pick_ = w.window_pick;
    static const char* const kTokens[] = {"windowed", "borderless", "exclusive"};
    bool ok = settings_.set(kDisplayModeKey, kTokens[std::clamp(w.mode, 0, 2)]);
    if (w.mode == omc::platform::kDisplayExclusive && w.screen.w > 0) {
        ok = settings_.set(kDisplayWidthKey, std::to_string(w.screen.w)) && ok;
        ok = settings_.set(kDisplayHeightKey, std::to_string(w.screen.h)) && ok;
        ok = settings_.set(kDisplayRefreshKey, std::to_string(w.screen.mhz)) && ok;
    }
    if (w.mode == omc::platform::kDisplayWindowed && w.window_w > 0) {
        ok = settings_.set(kDisplayWindowWidthKey, std::to_string(w.window_w)) && ok;
        ok = settings_.set(kDisplayWindowHeightKey, std::to_string(w.window_h)) && ok;
    }
    apply_performance_settings();
    if (!ok) fx_.toast(setting_trouble(), true);
    return ok;
}

void FrontEnd::pick_display(const DisplayWish& w) {
    DisplayControl& c = omc::platform::display_control();
    if (!omc::platform::changes_screen(c.info(), w)) {
        store_display(w);
        return;
    }
    c.begin_trial(w, omc::platform::display_clock_ms());
}

bool FrontEnd::display_frame(const render::InputState& in, render::InputState& quiet) {
    DisplayControl& c = omc::platform::display_control();
    const std::int64_t now = omc::platform::display_clock_ms();
    const auto settle = [&] {
        switch (c.take_end(now)) {
            case DisplayControl::End::Kept: store_display(c.tried()); break;
            case DisplayControl::End::Failed: fx_.toast("The monitor did not take this mode", true); break;
            case DisplayControl::End::Undone:
            case DisplayControl::End::TimedOut: fx_.toast("The old picture mode is back", false); break;
            default: break;
        }
    };
    settle();
    if (!c.on_trial(now) || !in.view_w || !in.view_h) return false;
    const int finger = omc::platform::touch_mode_on() ? omc::platform::finger_px(float(in.view_h)) : 0;
    const DisplayQuestion::Answer a = display_question_.input(in, DisplayQuestion::places(in.view_w, in.view_h, finger));
    if (a != DisplayQuestion::Answer::None) {
        c.end_trial(a == DisplayQuestion::Answer::Keep ? DisplayControl::End::Kept : DisplayControl::End::Undone);
        settle();
        quit_held_ = in.quit;
    }
    quiet = render::InputState{};
    quiet.view_w = in.view_w;
    quiet.view_h = in.view_h;
    quiet.mouse_x = in.mouse_x;
    quiet.mouse_y = in.mouse_y;
    return true;
}

void FrontEnd::paint_display_question(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    const int left = omc::platform::display_control().trial_left_ms(omc::platform::display_clock_ms());
    if (left <= 0 || !view_w || !view_h) return;
    ensure_overlay_font();
    out.resize(std::size_t(view_w) * view_h * 4, 0);
    const int finger = omc::platform::touch_mode_on() ? omc::platform::finger_px(float(view_h)) : 0;
    display_question_.paint({out, view_w, view_h}, DisplayQuestion::places(view_w, view_h, finger), retail_ && retail_->ready() ? retail_.get() : nullptr, left);
}

omc::platform::DisplayWish shell::ShellCtx::display_wish() const { return fe.display_wish(); }
void shell::ShellCtx::pick_display(const omc::platform::DisplayWish& wish) { fe.pick_display(wish); }

}
