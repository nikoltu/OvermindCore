#include "omc/app/melee_game.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <optional>

#include "omc/app/hangar_ability.hpp"
#include "omc/app/hud_render.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/app/touch_hud.hpp"
#include "omc/platform/touch_input.hpp"

namespace omc::app {

static ui::Rect box_of(const HudRect& r) { return {float(r.x0), float(r.y0), float(r.w()), float(r.h())}; }

static std::vector<ui::Rect> finger_boxes(const std::vector<HudButton>& all, float reach) {
    std::vector<ui::Rect> out;
    std::vector<std::size_t> bar;
    for (const HudButton& b : all) {
        if (b.enabled && (b.id == HudButtonId::MenuHelp || b.id == HudButtonId::MenuChat || b.id == HudButtonId::MenuSocial || b.id == HudButtonId::MenuMenu)) bar.push_back(out.size());
        out.push_back(box_of(b.hit));
    }
    if (touch_bar_share_old() || reach <= 0.0f) return out;
    std::sort(bar.begin(), bar.end(), [&](std::size_t a, std::size_t b) { return out[a].x < out[b].x; });
    std::vector<ui::Rect> row;
    for (const std::size_t i : bar) row.push_back(out[i]);
    constexpr float kLeastOfFinger = 14.0f / 9.0f;
    share_row(row, reach * kLeastOfFinger);
    for (std::size_t i = 0; i < bar.size(); ++i) out[bar[i]] = row[i];
    return out;
}

struct MeleeGame::TouchView final : TouchScene {
    TouchView(MeleeGame& game, std::uint32_t view_w, std::uint32_t view_h) : g(game), w(view_w), h(view_h) {}

    TouchPlace place_at(float x, float y) override {
        const HudMenuUi& menu = g.hud_ui_.menu;
        if (menu.message_log_open) return kTouchMinimap;
        if (g.pause_menu_open_ || g.presentation_.input_locked || menu.help_open || menu.social_open || menu.chat_panel_open) return kTouchMenu;
        if (!g.presentation_.hud_drawn()) return field_place(x, y);
        const ConsolePanel console = g.console_view();
        if (const HudButton* b = g.hud_buttons_.at(x, y)) {
            if (!touch_groups_old() && b->id >= HudButtonId::Group0 && b->id <= HudButtonId::Group9 && !g.selection_.empty()) return kTouchTab;
            if (!touch_tip_away_old() && b->id >= HudButtonId::Tip0 && b->id <= HudButtonId::Tip5) return kTouchTab;
            return !touch_hold_tip_old() && !b->tooltip_key.empty() ? kTouchTip : kTouchConsole;
        }
        if (!touch_hold_tip_old() && cell_at(x, y, console)) return runs_alone_at(x, y, console) ? kTouchAuto : kTouchTip;
        for (std::size_t i = 0; !touch_kind_old() && i < g.hud_group_pane_ids_.size(); ++i) {
            const HudRect s = hud_group_slot(w, h, int(i), &console);
            if (s.w() > 0 && x >= float(s.x0) && x < float(s.x1) && y >= float(s.y0) && y < float(s.y1)) return kTouchPane;
        }
        const HudRect mm = g.presentation_.hides(UiFrame::Minimap) ? HudRect{} : hud_minimap_rect(w, h, g.console_tex_.ok() ? &console : nullptr);
        if (x >= float(mm.x0) && x < float(mm.x1) && y >= float(mm.y0) && y < float(mm.y1)) return kTouchMinimap;
        if (hud_covers_point(w, h, &console, x, y)) return kTouchConsole;
        return field_place(x, y);
    }

    TouchPlace field_place(float x, float y) {
        const std::uint32_t id = unit_at(x, y);
        if (id == kTouchNoUnit) return kTouchField;
        const sim::Unit& u = g.world_.unit(id);
        if (own(id)) return acts_on(id, x, y) ? kTouchUsable : kTouchOwnUnit;
        const bool resource = u.player < 0 && (u.resource_left > 0 || u.is_gas);
        return !resource || acts_on(id, x, y) || only_buildings() ? kTouchTargetUnit : kTouchOther;
    }

    std::vector<HudRect> cells(const ConsolePanel& console) {
        std::vector<HudRect> out;
        if (g.selection_.empty() || g.presentation_.hides(UiFrame::CommandCard)) return out;
        const CardLayout layout = g.command_card_layout();
        for (int i = 0; i < kCommandCols * kCommandRows && i < CommandCard::kSlots; ++i)
            if (layout.card.slots[i].state != ButtonState::Empty) out.push_back(hud_command_cell(w, h, i, &console));
        return out;
    }

    bool cell_at(float x, float y, const ConsolePanel& console) {
        const std::vector<HudRect> all = cells(console);
        return std::any_of(all.begin(), all.end(), [&](const HudRect& r) { return x >= float(r.x0) && x < float(r.x1) && y >= float(r.y0) && y < float(r.y1); });
    }

    bool runs_alone_at(float x, float y, const ConsolePanel& console) {
        if (touch_autocast_old() || !g.cat_) return false;
        for (const AbilityCardEntry& e : g.command_card_layout().abilities) {
            const HudRect r = hud_command_cell(w, h, e.slot, &console);
            if (x >= float(r.x0) && x < float(r.x1) && y >= float(r.y0) && y < float(r.y1)) return hangar_ability(g.cat_, e.ability) || g.cat_->ability_autocast(e.ability).offered;
        }
        return false;
    }

    void snap(float& x, float& y) {
        const float finger = touch_reach(h);
        if (touch_hud_reach_old() || !g.presentation_.hud_drawn() || finger <= 0.0f || g.hud_buttons_.at(x, y)) return;
        const ConsolePanel console = g.console_view();
        if (cell_at(x, y, console)) return;
        const TouchPlace place = place_at(x, y);
        if (place != kTouchConsole && (place != kTouchField || aim() != kTouchNoAim)) return;
        float least = 0.0f;
        const HudRect* best = nullptr;
        std::vector<HudRect> all = cells(console);
        std::vector<ui::Rect> boxes;
        for (const HudRect& r : all) boxes.push_back(box_of(r));
        const std::vector<HudButton>& buttons = g.hud_buttons_.all();
        const std::vector<ui::Rect> shared = finger_boxes(buttons, finger);
        for (std::size_t i = 0; i < buttons.size(); ++i) {
            if (!buttons[i].enabled || buttons[i].hover_only) continue;
            all.push_back(buttons[i].hit);
            boxes.push_back(shared[i]);
        }
        for (const HudPageButton& p : g.hud_page_buttons_) all.push_back({p.rect.x0, p.rect.y0, p.rect.x1, p.rect.y1});
        for (std::size_t i = boxes.size(); i < all.size(); ++i) boxes.push_back(box_of(all[i]));
        for (std::size_t i = 0; i < all.size(); ++i) {
            const HudRect& r = all[i];
            const ui::Rect& box = boxes[i];
            const float gap = rect_gap(box, x, y);
            if (r.w() <= 0 || gap >= touch_reach_of(box, finger) - (place == kTouchField ? 0.5f * finger : 0.0f) || (best && gap >= least)) continue;
            least = gap;
            best = &r;
        }
        if (!best) return;
        x = 0.5f * float(best->x0 + best->x1);
        y = 0.5f * float(best->y0 + best->y1);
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
        const Control& c = control();
        const auto reached = [&](const ScreenPoint& p) {
            return c.pick_target(g.world_, p) == id || c.pick_own(g.world_, p) == id || c.pick_ally(g.world_, p) == id || c.pick_resource(g.world_, p) == id;
        };
        const bool boards = std::any_of(g.selection_.begin(), g.selection_.end(), [&](std::uint32_t s) { return can_board(s, id); });
        if (!boards && reached({x, y})) return;
        float cx = 0.0f, cy = 0.0f;
        if (!Control::order_pick_old() && unit_point(id, cx, cy) && reached({cx, cy})) {
            x = cx;
            y = cy;
            return;
        }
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
        if (g.armed_.build || g.armed_.refinery || g.armed_.land || g.armed_.root) return kTouchPlacing;
        return g.modal_armed() ? kTouchTarget : kTouchNoAim;
    }

    bool units_selected() override {
        return std::any_of(g.selection_.begin(), g.selection_.end(), [this](std::uint32_t id) { return own(id); });
    }

    bool own(std::uint32_t id) const {
        return g.cfg_.human_player >= 0 && id < g.world_.units().size() && g.world_.unit(id).player == g.cfg_.human_player;
    }

    const Control& control() {
        if (!ctrl) ctrl.emplace(g.make_control(g.camera_.control.view_proj(float(w) / float(h)), w, h, g.cfg_.human_player));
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
            if (g.world_.unit(s).is_worker && g.world_.wants_builder(id)) return true;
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

    static const render::InputState& ship(MeleeGame& g, const render::InputState& in, render::InputState& out);

    MeleeGame& g;
    std::uint32_t w, h;
    std::optional<Control> ctrl;
};

bool touch_can_board(const sim::World& world, std::uint32_t unit, std::uint32_t transport) {
    if (unit >= world.units().size() || transport >= world.units().size() || unit == transport) return false;
    const sim::Unit& u = world.units()[unit];
    const sim::Unit& t = world.units()[transport];
    return !t.constructing && u.cargo_space <= 0 && world.can_board(transport, unit);
}

template <class At>
static std::uint32_t thing_near(const At& at, float x, float y, float reach) {
    std::uint32_t id = at(x, y);
    constexpr int kRings = 3, kWays = 12;
    for (int ring = 1; ring <= kRings && id == sim::kNoTarget && reach > 0.0f; ++ring)
        for (int way = 0; way < kWays && id == sim::kNoTarget; ++way) {
            const float r = reach * float(ring) / float(kRings), a = 6.2831853f * float(way) / float(kWays);
            id = at(x + r * std::cos(a), y + r * std::sin(a));
        }
    return id;
}

const render::InputState& MeleeGame::TouchView::ship(MeleeGame& g, const render::InputState& in, render::InputState& out) {
    using omc::platform::GestureKind;
    const omc::platform::TouchBatch batch = omc::platform::take_touch();
    const HudMenuUi& menu = g.hud_ui_.menu;
    if (g.pause_menu_open_ || menu.message_log_open || menu.help_open || menu.social_open || menu.chat_panel_open || g.hud_ui_.chat.open) {
        RoomTouch& past = g.mission_view_.hooks.touch;
        const bool echo = past.echo && batch.gestures.empty() && !bar_toggle_old();
        past.forget();
        if (!echo) return in;
        past.echo = !in.left_released;
        out = in;
        out.left_down = out.left_pressed = out.left_released = false;
        return out;
    }
    RoomTouch& t = g.mission_view_.hooks.touch;
    if (batch.gap) t.forget();
    t.on = true;
    t.click = false;
    const float sx = batch.view_w > 0.0f ? float(in.view_w) / batch.view_w : 1.0f, sy = batch.view_h > 0.0f ? float(in.view_h) / batch.view_h : 1.0f;
    const float finger = touch_reach(in.view_h);
    const float reach = finger > 0.0f ? finger : float(omc::platform::touch_pick_dp()) * batch.px_per_dp * sy;
    const bool locked = g.presentation_.input_locked;
    const auto usable = [&g](std::uint32_t id) {
        return id < g.world_.units().size() && g.world_.units()[id].alive && !g.world_.units()[id].hidden &&
               (!g.mission_view_.hooks.cursorable || g.mission_view_.hooks.cursorable(id));
    };
    const auto tip_under = [&g](float x, float y) {
        const HudButton* b = touch_tip_away_old() ? nullptr : g.hud_buttons_.at(x, y);
        return b && b->id >= HudButtonId::Tip0 && b->id <= HudButtonId::Tip5;
    };
    static const bool room_drag_clicks = !campaign::native_switch("OMC_ROOM_DRAG_OLD");
    for (const omc::platform::Gesture& f : batch.gestures) {
        const HudButton* told = f.kind == GestureKind::LongPress && !room_bar_tips_old() ? g.hud_buttons_.at(f.x * sx, f.y * sy) : nullptr;
        const bool ends = std::exchange(t.telling, told && !told->tooltip_key.empty()) && f.kind == GestureKind::LongPressEnd;
        if (t.telling) t.told = {f.x * sx, f.y * sy};
        if (ends && !tip_under(f.x * sx, f.y * sy)) continue;
        if (f.kind == GestureKind::Tap || f.kind == GestureKind::DoubleTap) t.taps.push_back({f.x * sx, f.y * sy, f.button});
        else if (f.kind == GestureKind::LongPressEnd) t.taps.push_back({f.x * sx, f.y * sy, tip_under(f.x * sx, f.y * sy) || (g.mission_view_.hooks.wants_mouse && g.mission_view_.hooks.wants_mouse(std::uint32_t(campaign::MouseButton::Right), true))});
        else if (f.kind == GestureKind::DragStart && !f.held && !locked && room_drag_clicks && !g.hud_buttons_.at(f.x0 * sx, f.y0 * sy) && usable(g.mission_unit_at(f.x0 * sx, f.y0 * sy, in.view_w, in.view_h))) t.taps.push_back({f.x0 * sx, f.y0 * sy, f.button});
        else if (f.kind == GestureKind::Hover && !locked) t.target = g.mission_unit_at(f.x * sx, f.y * sy, in.view_w, in.view_h);
    }
    if (locked || !usable(t.target)) t.target = sim::kNoTarget;

    out = in;
    out.left_down = out.left_pressed = out.left_released = false;
    out.right_down = out.right_pressed = out.right_released = false;
    out.middle_down = false;
    out.wheel = out.mouse_dx = out.mouse_dy = 0.0f;
    out.mouse_x = out.mouse_y = kTouchNowhere;
    const auto aim = [&](const RoomTouch::Tap& at) {
        out.mouse_x = at.x;
        out.mouse_y = at.y;
    };
    if (t.holding) {
        aim(t.held);
        (t.held.right ? out.right_released : out.left_released) = true;
        t.holding = false;
        return out;
    }
    if (t.telling) aim(t.told);
    if (t.taps.empty()) return out;
    RoomTouch::Tap tap = t.taps.front();
    t.taps.pop_front();
    if (t.acted()) return out;
    if (tap.right && tip_under(tap.x, tap.y)) {
        t.target = sim::kNoTarget;
    } else if (tap.right) {
        if (!g.mission_view_.hooks.wants_mouse || !g.mission_view_.hooks.wants_mouse(std::uint32_t(campaign::MouseButton::Right), true)) return out;
    } else {
        const HudButton* bar = g.hud_buttons_.at(tap.x, tap.y);
        float least = 0.0f;
        const std::vector<HudButton>& buttons = g.hud_buttons_.all();
        const std::vector<ui::Rect> boxes = finger_boxes(buttons, finger);
        for (std::size_t i = 0; i < buttons.size(); ++i) {
            const HudButton& b = buttons[i];
            const ui::Rect& r = boxes[i];
            if (g.hud_buttons_.at(tap.x, tap.y) || b.hover_only || !b.enabled || rect_gap(r, tap.x, tap.y) > touch_reach_of(r, reach) || (bar && rect_gap(r, tap.x, tap.y) > least)) continue;
            bar = &b;
            least = rect_gap(r, tap.x, tap.y);
        }
        const std::uint32_t direct = !bar || g.hud_buttons_.at(tap.x, tap.y) || locked ? sim::kNoTarget : g.mission_unit_at(tap.x, tap.y, in.view_w, in.view_h);
        if (bar && direct == sim::kNoTarget) {
            tap.x = 0.5f * float(bar->hit.x0 + bar->hit.x1);
            tap.y = 0.5f * float(bar->hit.y0 + bar->hit.y1);
            t.target = sim::kNoTarget;
        } else if (!locked) {
            const std::uint32_t thing = thing_near([&](float x, float y) { return g.mission_unit_at(x, y, in.view_w, in.view_h); }, tap.x, tap.y, reach);
            const bool shown = thing != sim::kNoTarget && thing == t.target;
            t.target = thing;
            if (thing != sim::kNoTarget && !shown && g.mission_view_.hooks.labelled && g.mission_view_.hooks.labelled(thing)) return out;
            t.click = thing != sim::kNoTarget;
        }
    }
    aim(tap);
    t.echo = true;
    (tap.right ? out.right_down : out.left_down) = true;
    (tap.right ? out.right_pressed : out.left_pressed) = true;
    t.held = tap;
    t.holding = true;
    return out;
}

const render::InputState* MeleeGame::touch_keys_input(const render::InputState& in, render::InputState& out, bool on) {
    TouchKeys& keys = pointer_.touch_keys;
    const HudMenuUi& menu = hud_ui_.menu;
    const bool covered = pause_menu_open_ || menu.message_log_open || menu.help_open || menu.social_open || menu.chat_panel_open || hud_ui_.chat.open;
    const bool shown = on && keys.follow(mission_view_.hooks, mission_view_.presentation.camera_locked, float(in.view_w), float(in.view_h)) && !covered;
    if (!shown) {
        keys.let_go();
        const std::vector<omc::platform::KeyMove> last = covered ? std::vector<omc::platform::KeyMove>() : keys.moves();
        if (last.empty()) return nullptr;
        out = in;
        out.key_moves.insert(out.key_moves.end(), last.begin(), last.end());
        return &out;
    }
    const omc::platform::TouchBatch batch = omc::platform::take_touch();
    if (batch.gap) keys.let_go();
    keys.feed(batch.raw, batch.view_w > 0.0f ? float(in.view_w) / batch.view_w : 1.0f, batch.view_h > 0.0f ? float(in.view_h) / batch.view_h : 1.0f, mission_view_.hooks.dialog_boxes);
    touch_.reset();
    out = in;
    out.left_down = out.left_pressed = out.left_released = out.right_down = out.right_pressed = out.right_released = out.middle_down = false;
    out.wheel = 0.0f;
    out.mouse_x = out.mouse_y = kTouchNowhere;
    const std::vector<omc::platform::KeyMove> now = keys.moves();
    out.key_moves.insert(out.key_moves.end(), now.begin(), now.end());
    return &out;
}

const render::InputState& MeleeGame::touch_input(const render::InputState& in, render::InputState& out) {
    const bool on = omc::platform::touch_mode_on() && omc::platform::touch_source_present() && in.view_w && in.view_h &&
                    outcome_ == MatchResult::Outcome::Ongoing;
    if (on != pointer_.touch_on) {
        pointer_.touch_on = on;
        touch_.reset();
        if (on && campaign::native_switch("OMC_TOUCH_CONTACT_OLD")) omc::platform::take_touch();
        else if (on) omc::platform::forget_touch();
        pointer_.dragging = pointer_.minimap_drag = pointer_.minimap_rdrag = false;
    }
    if (const render::InputState* played = touch_keys_input(in, out, on)) return *played;
    const bool room = on && mission_view_.story_view && !touch_room_old();
    RoomTouch& ship = mission_view_.hooks.touch;
    ship.now_ms = clock_ms_;
    if (!room) ship.forget();
    if (!on || room || touch_plus_old()) pointer_.touch_plus = false;
    if (!on) return in;
    if (pointer_.touch_held || pointer_.touch_covered) {
        omc::platform::take_touch();
        touch_.reset();
        ship.forget();
        ship.on = room;
        return in;
    }
    if (room) return TouchView::ship(*this, in, out);

    const omc::platform::TouchBatch batch = omc::platform::take_touch();
    if (batch.gap) touch_.reset();
    TouchView view(*this, in.view_w, in.view_h);
    TouchTick tick;
    tick.now_ms = batch.now_ms;
    tick.view_w = float(in.view_w);
    tick.view_h = float(in.view_h);
    tick.pick_dp = float(omc::platform::touch_pick_dp());
    tick.layout = omc::platform::touch_layout();
    if (batch.view_w > 0.0f && batch.view_h > 0.0f) {
        const float sx = tick.view_w / batch.view_w, sy = tick.view_h / batch.view_h;
        std::vector<omc::platform::Gesture> gestures = batch.gestures;
        for (omc::platform::Gesture& f : gestures) {
            using omc::platform::GestureKind;
            if (f.pen || (f.kind != GestureKind::Tap && f.kind != GestureKind::DoubleTap && f.kind != GestureKind::TwoFingerTap && f.kind != GestureKind::LongPress && f.kind != GestureKind::LongPressEnd)) continue;
            float x = f.x * sx, y = f.y * sy;
            view.snap(x, y);
            f.x = x / sx;
            f.y = y / sy;
        }
        touch_.add(gestures, sx, sy);
        tick.px_per_dp = batch.px_per_dp * tick.view_h / batch.view_h;
    }
    const TouchMouse m = touch_.next(view, tick);
    if (!m.left_active()) pointer_.dragging = false;
    if (!pointer_.dragging) pointer_.touch_box = false;
    else if (!pointer_.touch_box) pointer_.touch_box = view.to_ground(pointer_.drag_x0, pointer_.drag_y0, pointer_.touch_box_x, pointer_.touch_box_y);
    else view.to_screen(pointer_.touch_box_x, pointer_.touch_box_y, pointer_.drag_x0, pointer_.drag_y0);
    if (m.clear_selection) {
        set_selection({});
        pointer_.touch_plus = false;
    }
    if (m.cancel_command) cancel_pending_modal();

    const float units_per_px = 2.0f * camera_.control.distance * std::tan(camera_.control.fovy * 0.5f) / float(in.view_h);
    const float gain = units_per_px / cfg_.pan_mouse;
    out = in;
    out.mouse_x = m.x;
    out.mouse_y = m.y;
    const float edge = cfg_.pan_speed / cfg_.pan_mouse;
    out.mouse_dx = m.dx * gain - m.edge_x * edge;
    out.mouse_dy = m.dy * gain / std::max(0.1f, std::sin(camera_.control.pitch)) + m.edge_y * edge;
    out.middle_down = out.mouse_dx != 0.0f || out.mouse_dy != 0.0f;
    out.wheel = m.wheel;
    out.left_down = m.left_down;
    out.left_pressed = m.left_pressed;
    out.left_released = m.left_released;
    out.right_down = m.right_down;
    out.right_pressed = m.right_pressed;
    out.right_released = m.right_released;
    if (m.same_type) out.key_ctrl = true;
    if (pointer_.touch_plus) out.shift = true;
    return out;
}

}
