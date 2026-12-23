#include "omc/app/melee_game.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

#include "omc/app/hud_render.hpp"
#include "omc/platform/touch_input.hpp"

namespace omc::app {

struct MeleeGame::TouchView final : TouchScene {
    TouchView(const MeleeGame& game, std::uint32_t view_w, std::uint32_t view_h) : g(game), w(view_w), h(view_h) {}

    TouchPlace place_at(float x, float y) override {
        const HudMenuUi& menu = g.hud_ui_.menu;
        if (menu.message_log_open) return kTouchMinimap;
        if (g.pause_menu_open_ || g.presentation_.input_locked || menu.help_open || menu.social_open || menu.chat_panel_open) return kTouchMenu;
        if (g.hud_buttons_.at(x, y)) return kTouchConsole;
        const ConsolePanel console = g.console_view();
        const HudRect mm = hud_minimap_rect(w, h, g.console_tex_.ok() ? &console : nullptr);
        if (x >= float(mm.x0) && x < float(mm.x1) && y >= float(mm.y0) && y < float(mm.y1)) return kTouchMinimap;
        if (hud_covers_point(w, h, &console, x, y)) return kTouchConsole;
        const std::uint32_t id = unit_at(x, y);
        if (id == kTouchNoUnit) return kTouchField;
        const sim::Unit& u = g.world_.unit(id);
        if (own(id)) return acts_on(id, x, y) ? kTouchUsable : kTouchOwnUnit;
        const bool resource = u.player < 0 && (u.resource_left > 0 || u.is_gas);
        return !resource || acts_on(id, x, y) || only_buildings() ? kTouchTargetUnit : kTouchOther;
    }

    std::uint32_t unit_at(float x, float y) override {
        const std::uint32_t id = g.click_select_at(control(), ScreenPoint{x, y});
        return id != sim::kNoTarget ? id : control().pick_resource(g.world_, ScreenPoint{x, y});
    }

    std::uint32_t nearest_unit(float x, float y, float reach) override {
        std::uint32_t best = kTouchNoUnit;
        float best_gap = reach;
        for (const sim::Unit& u : g.world_.units()) {
            ScreenRect r;
            float cx = 0, cy = 0;
            if (!u.alive || !control().project_on_ground(float(u.x.to_double()), float(u.y.to_double()), cx, cy)) continue;
            if (std::fabs(cx - x) > reach + 600.0f || std::fabs(cy - y) > reach + 600.0f || !body(u.id, r)) continue;
            const float gap = std::hypot(std::max({r.x0 - x, x - r.x1, 0.0f}), std::max({r.y0 - y, y - r.y1, 0.0f}));
            float px = 0, py = 0;
            if (gap > best_gap || (gap == best_gap && best != kTouchNoUnit) || !unit_point(u.id, px, py) || unit_at(px, py) != u.id) continue;
            best = u.id;
            best_gap = gap;
        }
        return best;
    }

    bool unit_point(std::uint32_t id, float& x, float& y) override {
        ScreenRect r;
        if (!body(id, r)) return false;
        x = 0.5f * (r.x0 + r.x1);
        y = 0.5f * (r.y0 + r.y1);
        return true;
    }

    void order_point(std::uint32_t id, float& x, float& y) override {
        const ScreenPoint p{x, y};
        const Control& c = control();
        const bool boards = std::any_of(g.selection_.begin(), g.selection_.end(), [&](std::uint32_t s) { return can_board(s, id); });
        if (!boards && (c.pick_target(g.world_, p) == id || c.pick_own(g.world_, p) == id || c.pick_ally(g.world_, p) == id || c.pick_resource(g.world_, p) == id)) return;
        const sim::Unit& u = g.world_.unit(id);
        c.project_on_ground(float(u.x.to_double()), float(u.y.to_double()), x, y);
    }

    bool to_ground(float x, float y, float& wx, float& wy) override {
        sim::Fixed fx, fy;
        if (!control().ground_point(g.world_, ScreenPoint{x, y}, fx, fy)) return false;
        wx = float(fx.to_double());
        wy = float(fy.to_double());
        return true;
    }

    bool to_screen(float wx, float wy, float& x, float& y) override { return control().project_on_ground(wx, wy, x, y); }

    TouchAim aim() override {
        if (g.hud_ui_.minimap.ping_armed) return kTouchPing;
        if (g.pending_build_ || g.pending_refinery_ || g.pending_land_ || g.pending_root_) return kTouchPlacing;
        return g.modal_armed() ? kTouchTarget : kTouchNoAim;
    }

    bool units_selected() override {
        return std::any_of(g.selection_.begin(), g.selection_.end(), [this](std::uint32_t id) { return own(id); });
    }

    bool own(std::uint32_t id) const {
        return g.cfg_.human_player >= 0 && id < g.world_.units().size() && g.world_.unit(id).player == g.cfg_.human_player;
    }

    const Control& control() {
        if (!ctrl) ctrl.emplace(g.make_control(g.camctl_.view_proj(float(w) / float(h)), w, h, g.cfg_.human_player));
        return *ctrl;
    }

    bool body(std::uint32_t id, ScreenRect& r) {
        if (id >= g.world_.units().size() || !g.world_.unit(id).alive) return false;
        if (control().volume_screen_rect(id, r)) return true;
        const sim::Unit& u = g.world_.unit(id);
        const float wx = float(u.x.to_double()), wy = float(u.y.to_double()), radius = float(u.radius.to_double());
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        const bool ok = control().project_on_ground(wx - radius, wy, x0, r.y0) && control().project_on_ground(wx + radius, wy, x1, r.y0) &&
                        control().project_on_ground(wx, wy + radius, r.x0, y0) && control().project_on_ground(wx, wy - radius, r.x0, y1);
        r = ScreenRect{std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1)};
        return ok;
    }

    bool can_board(std::uint32_t s, std::uint32_t id) const {
        return !touch_board_old() && own(s) && own(id) && touch_can_board(g.world_, s, id);
    }

    bool acts_on(std::uint32_t id, float x, float y) {
        float wx = 0, wy = 0;
        if (!to_ground(x, y, wx, wy)) return false;
        return std::any_of(g.selection_.begin(), g.selection_.end(), [&](std::uint32_t s) {
            if (s == id || !own(s) || !g.world_.unit(s).alive) return false;
            if (g.world_.unit(s).is_worker && g.world_.is_halted(id)) return true;
            if (can_board(s, id)) return true;
            return g.world_.smart_order(s, id, sim::Fixed::from_double(wx), sim::Fixed::from_double(wy)).type != sim::OrderType::Move;
        });
    }

    bool only_buildings() const {
        bool any = false;
        for (const std::uint32_t id : g.selection_) {
            if (!own(id)) continue;
            if (!(g.world_.unit(id).attributes & sim::kAttrStructure)) return false;
            any = true;
        }
        return any;
    }

    const MeleeGame& g;
    std::uint32_t w, h;
    std::optional<Control> ctrl;
};

bool touch_can_board(const sim::World& world, std::uint32_t unit, std::uint32_t transport) {
    if (unit >= world.units().size() || transport >= world.units().size() || unit == transport) return false;
    const sim::Unit& u = world.units()[unit];
    const sim::Unit& t = world.units()[transport];
    if (!u.alive || !t.alive || u.loaded || t.constructing || t.cargo_space <= 0 || u.cargo_size <= 0 || u.cargo_space > 0) return false;
    if (t.max_cargo_size > 0 && u.cargo_size > t.max_cargo_size) return false;
    if (t.load_require_race >= 0 && u.race_index != t.load_require_race) return false;
    const auto lists = [&u](const std::vector<std::string>& ids) { return std::find(ids.begin(), ids.end(), u.catalog_id) != ids.end(); };
    if (lists(t.load_exclude_types) || (!t.load_require_types.empty() && !lists(t.load_require_types))) return false;
    if (sim::World::boarding_suppressed(u)) return false;
    for (const std::uint32_t beh : t.load_block_behaviors)
        for (const sim::BehaviorInstance& b : u.behaviors)
            if (b.src == beh && (b.permanent || b.timer.raw() > 0)) return false;
    return world.cargo_used(transport) + u.cargo_size <= t.cargo_space;
}

const render::InputState& MeleeGame::touch_input(const render::InputState& in, render::InputState& out) {
    const bool on = omc::platform::touch_mode_on() && omc::platform::touch_source_present() && in.view_w && in.view_h &&
                    outcome_ == MatchResult::Outcome::Ongoing;
    if (on != touch_on_) {
        touch_on_ = on;
        touch_.reset();
        if (on) omc::platform::take_touch();
        dragging_ = minimap_drag_ = minimap_rdrag_ = false;
    }
    if (!on) return in;

    const omc::platform::TouchBatch batch = omc::platform::take_touch();
    if (batch.gap) touch_.reset();
    TouchTick tick;
    tick.now_ms = batch.now_ms;
    tick.view_w = float(in.view_w);
    tick.view_h = float(in.view_h);
    tick.pick_dp = float(omc::platform::touch_pick_dp());
    tick.layout = omc::platform::touch_layout();
    if (batch.view_w > 0.0f && batch.view_h > 0.0f) {
        touch_.add(batch.gestures, tick.view_w / batch.view_w, tick.view_h / batch.view_h);
        tick.px_per_dp = batch.px_per_dp * tick.view_h / batch.view_h;
    }
    TouchView view(*this, in.view_w, in.view_h);
    const TouchMouse m = touch_.next(view, tick);
    if (!m.left_active()) dragging_ = false;
    if (!dragging_) touch_box_ = false;
    else if (!touch_box_) touch_box_ = view.to_ground(drag_x0_, drag_y0_, touch_box_x_, touch_box_y_);
    else view.to_screen(touch_box_x_, touch_box_y_, drag_x0_, drag_y0_);
    if (m.clear_selection) set_selection({});
    if (m.cancel_command) cancel_pending_modal();

    const float units_per_px = 2.0f * camctl_.distance * std::tan(camctl_.fovy * 0.5f) / float(in.view_h);
    const float gain = units_per_px / cfg_.pan_mouse;
    out = in;
    out.mouse_x = m.x;
    out.mouse_y = m.y;
    const float edge = cfg_.pan_speed / cfg_.pan_mouse;
    out.mouse_dx = m.dx * gain - m.edge_x * edge;
    out.mouse_dy = m.dy * gain / std::max(0.1f, std::sin(camctl_.pitch)) + m.edge_y * edge;
    out.middle_down = out.mouse_dx != 0.0f || out.mouse_dy != 0.0f;
    out.wheel = m.wheel;
    out.left_down = m.left_down;
    out.left_pressed = m.left_pressed;
    out.left_released = m.left_released;
    out.right_down = m.right_down;
    out.right_pressed = m.right_pressed;
    out.right_released = m.right_released;
    if (m.same_type) out.key_ctrl = true;
    return out;
}

}
