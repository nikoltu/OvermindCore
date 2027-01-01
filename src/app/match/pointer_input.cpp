#include "match_internal.hpp"

namespace omc::app {

void MeleeGame::say_forbidden() {
    const std::string& text = mission_view_.hooks.menu_items.refusal;
    if (text.empty()) return;
    const bool timed = hud_authored_ && hud_authored_->error_timing.ok();
    messages_.emit(MsgZone::Error, text, timed ? hud_authored_->error_timing.duration_ms / 1000.0f : 5.0f);
}

int MeleeGame::card_key_slot(const render::InputState& in) {
    if (!mission_view_.hooks.menu_items.off(campaign::CommandKind::Hotkeys)) return pressed_key_slot(in);
    if (!mission_view_.hooks.menu_items.refusal.empty() && pressed_key_slot(in) >= 0) say_forbidden();
    return -1;
}

int MeleeGame::pressed_key_slot(const render::InputState& in) {
    char letter = in.key_char;
    for (const std::string& k : in.key_again)
        if (!letter && k.size() == 1) letter = k[0];
    if (card_hotkey_first_char_old())
        return letter && !in.key_ctrl && !in.key_alt && !selection_.empty()
                   ? card_slot_for_key(command_card_layout().card, letter)
                   : -1;
    if (in.key_ctrl || in.key_alt || selection_.empty() || (!letter && in.key_tokens.empty() && !armed_.esc_card))
        return -1;
    std::vector<std::string> keys;
    if (letter) keys.emplace_back(1, letter);
    for (const std::string& t : in.key_tokens) keys.push_back(t);
    if (armed_.esc_card) keys.emplace_back("Escape");
    return card_slot_for_keys(command_card_layout().card, keys);
}

void MeleeGame::fixed_order_keys(const PointerFrame& f) {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    static const bool kFixedOrderKeysOld = std::getenv("OMC_FIXED_ORDER_KEYS_OLD") != nullptr;
    if (kFixedOrderKeysOld && !selection_.empty() && f.hot_slot < 0) {
        bool ordered = false;
        if (in.key_hold && !pointer_.prev_keys.hold) {
            for (std::uint32_t id : selection_)
                order_unit(id, sim::Order{sim::OrderType::HoldPosition});
            ordered = true;
        }
        if (in.key_stop && !pointer_.prev_keys.stop) {
            for (std::uint32_t id : selection_) stop_unit(id);
            ordered = true;
        }
        if (in.key_patrol && !pointer_.prev_keys.patrol && !f.over_bar) {
            sim::Fixed wx, wy;
            if (ctrl.ground_point(world_, f.at(), wx, wy)) {
                for (std::uint32_t id : selection_) {
                    if (id >= world_.units().size()) continue;
                    const Unit& u = world_.unit(id);
                    sim::Order o;
                    o.type = sim::OrderType::Patrol;
                    o.tx = wx; o.ty = wy; o.px = u.x; o.py = u.y;
                    o.lone = selection_.size() == 1;
                    order_unit(id, o);
                }
                ordered = true;
            }
        }
        if (ordered) sound_.play_order(ctx_, camera_, human_lead_caster(), data::UnitEvent::Confirm, kUiCueTrim);
    }
    pointer_.prev_keys.hold = in.key_hold;
    pointer_.prev_keys.stop = in.key_stop;
    pointer_.prev_keys.patrol = in.key_patrol;
}

void MeleeGame::aim_build_ghost(const PointerFrame& f) {
    const Control& ctrl = f.ctrl;
    if (armed_.build || armed_.refinery) {
        sim::Fixed wx, wy;
        if (!f.over_bar && ctrl.ground_point(world_, f.at(), wx, wy)) {
            snap_build_site(wx, wy);
            armed_.site_x = wx;
            armed_.site_y = wy;
            const std::uint32_t hand = armed_.build_caster == sim::kNoTarget ? builder_for(wx, wy) : sim::kNoTarget;
            sim::CmdError why = sim::CmdError::None;
            const bool clear = build_site_old() ? armed_.site_clear(ctx_, camera_, wx, wy, true)
                                                : armed_.site_fits(ctx_, camera_, wx, wy, true, hand, why);
            armed_.site_ok = clear &&
                           world_.player(cfg_.human_player).minerals >= armed_.cost &&
                           world_.player(cfg_.human_player).gas >= armed_.gas_cost;
            static const bool kNoGhost = std::getenv("OMC_NO_PLACEMENT_GHOST") != nullptr;
            if (!kNoGhost && !build_site_old()) {
                armed_.show_site(ctx_, camera_, wx, wy,
                                 world_.player(cfg_.human_player).minerals >= armed_.cost &&
                                     world_.player(cfg_.human_player).gas >= armed_.gas_cost,
                                 clear, why);
            } else if (!kNoGhost) {
                bool site = world_.player(cfg_.human_player).minerals >= armed_.cost &&
                            world_.player(cfg_.human_player).gas >= armed_.gas_cost &&
                            world_.creep_placement_ok(armed_.proto, wx, wy) &&
                                world_.resource_halo_ok(armed_.proto, wx, wy) &&
                            (!armed_.proto.requires_vespene || on_live_gas_node(wx, wy)) &&
                            (!armed_.proto.needs_power || world_.powered_at(wx, wy, cfg_.human_player));
                set_placement_ghost(armed_.proto.catalog_id, wx, wy, site);
            }
        } else {
            armed_.site_ok = false;
        }
    }
}

void MeleeGame::aim_warp_ghost(const PointerFrame& f) {
    const Control& ctrl = f.ctrl;
    static const bool kWarpPresentOld = std::getenv("OMC_WARPIN_PRESENT_OLD") != nullptr;
    armed_.warp_ghost.active = false;
    sim::Fixed wx, wy;
    if (armed_.warp && !kWarpPresentOld && cfg_.human_player >= 0 && !f.over_bar &&
        ctrl.ground_point(world_, f.at(), wx, wy)) {
        armed_.warp_ghost.active = true;
        armed_.warp_ghost.unit_id = armed_.warp_unit;
        armed_.warp_ghost.x = float(wx.to_double());
        armed_.warp_ghost.y = float(wy.to_double());
        armed_.warp_ghost.ok = world_.powered_at(wx, wy, cfg_.human_player) && world_.warp_ready(armed_warp_gate());
    }
}

void MeleeGame::aim_land_ghost(const PointerFrame& f) {
    const Control& ctrl = f.ctrl;
    if (armed_.land && !std::getenv("OMC_LAND_CARD_OLD") && !std::getenv("OMC_NO_PLACEMENT_GHOST") &&
        armed_.land_unit < world_.units().size()) {
        sim::Fixed wx, wy;
        if (!f.over_bar && ctrl.ground_point(world_, f.at(), wx, wy)) {
            const bool ok = land_site(armed_.land_unit, wx, wy);
            set_placement_ghost(world_.unit(armed_.land_unit).catalog_id, wx, wy, ok);
            static const bool kLandAddonOld = std::getenv("OMC_LAND_ADDON_GHOST_OLD") != nullptr;
            if (const std::string addon = kLandAddonOld
                ? std::string() : land_addon_unit(armed_.land_unit); !addon.empty()) {
                const sim::Unit& lu = world_.unit(armed_.land_unit);
                sim::Fixed ax, ay;
                sim::World::addon_slot(lu, wx, wy, ax, ay);
                set_placement_ghost(addon, ax, ay, true, true);
            }
        }
    }
}

void MeleeGame::aim_root_ghost(const PointerFrame& f) {
    const Control& ctrl = f.ctrl;
    if (armed_.root && cat_) {
        sim::Fixed wx, wy;
        const std::uint32_t rid = human_lead_caster();
        const auto rms = cat_->morph_spec(armed_.root_abil);
        if (rid != sim::kNoTarget && rms && !f.over_bar && ctrl.ground_point(world_, f.at(), wx, wy)) {
            const bool ok = root_site(armed_.root_abil, rid, wx, wy);
            set_placement_ghost(rms->target, wx, wy, ok);
        }
    }
}

void MeleeGame::aim_cast_cue(const PointerFrame& f) {
    const Control& ctrl = f.ctrl;
    if (has_pending_ability_cast()) {
        sim::Fixed cwx, cwy;
        const bool cpt = !f.over_bar && !f.over_minimap && ctrl.ground_point(world_, f.at(), cwx, cwy);
        cue_cursor_point(cpt, float(cwx.to_double()), float(cwy.to_double()));
    } else if (cues_) {
        cue_cursor_point(false, 0.0f, 0.0f);
    }
}

void MeleeGame::look_at_minimap(float wx, float wy) {
    camera_.control.focus = {wx, wy, ground_z_at(wx, wy)};
    camera_.user_scrolled = true;
}

bool MeleeGame::drag_minimap_view(const PointerFrame& f) {
    const render::InputState& in = f.in;
    if (pointer_.minimap_drag && (!in.left_down || camera_.map_w <= 0.0f)) pointer_.minimap_drag = false;
    if (mission_view_.hooks.menu_items.off(campaign::CommandKind::Minimap)) pointer_.minimap_drag = pointer_.minimap_rdrag = false;
    if (pointer_.minimap_rdrag &&
        (!in.right_down || camera_.map_w <= 0.0f || !modal_armed())) pointer_.minimap_rdrag = false;
    if (!(pointer_.minimap_rdrag && !in.right_pressed && !in.left_pressed) && !(pointer_.minimap_drag &&
        !in.left_pressed))
        return false;
    float wx, wy;
    minimap_point(f, wx, wy);
    look_at_minimap(wx, wy);
    pointer_.dragging = false;
    return true;
}

void MeleeGame::minimap_point(const PointerFrame& f, float& wx, float& wy) const {
    const render::InputState& in = f.in;
    hud_minimap_pixel_to_world(f.minimap, camera_.minimap_extent(), in.mouse_x, in.mouse_y, wx, wy);
}

bool MeleeGame::ping_click(const PointerFrame& f) {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    if (!(in.left_pressed || in.right_pressed) || !(hud_ui_.minimap.ping_armed || in.key_alt)) return false;
    if (mission_view_.hooks.menu_items.off(campaign::CommandKind::Pings)) return say_forbidden(), false;
    float pwx = 0.0f, pwy = 0.0f;
    bool have_point = false;
    if (on_minimap(f)) {
        minimap_point(f, pwx, pwy);
        have_point = true;
    } else if (!f.over_bar) {
        sim::Fixed fx, fy;
        if (ctrl.ground_point(world_, f.at(), fx, fy)) {
            pwx = float(fx.to_double());
            pwy = float(fy.to_double());
            have_point = true;
        }
    }
    if (!hud_minimap_take_click(in, have_point, pwx, pwy)) return false;
    pointer_.dragging = false;
    return true;
}

void MeleeGame::minimap_click(const PointerFrame& f) {
    const render::InputState& in = f.in;
    static const bool kMinimapCastOld = std::getenv("OMC_MINIMAP_CAST_OLD") != nullptr;
    if (!in.left_pressed && !in.right_pressed) return;
    if (mission_view_.hooks.menu_items.off(campaign::CommandKind::Minimap)) return say_forbidden();
    float wx, wy;
    minimap_point(f, wx, wy);
    if (in.right_pressed && !kMinimapCastOld && modal_armed()) {
        look_at_minimap(wx, wy);
        static const bool kRightDragOld = std::getenv("OMC_MINIMAP_RIGHT_DRAG_OLD") != nullptr;
        pointer_.minimap_rdrag = !kRightDragOld && in.right_down;
        return;
    }
    if (in.left_pressed) {
        const sim::Fixed mfx = sim::Fixed::from_ratio(int(std::lround(double(wx) * 4096.0)), 4096);
        const sim::Fixed mfy = sim::Fixed::from_ratio(int(std::lround(double(wy) * 4096.0)), 4096);
        const bool spent = (!kMinimapCastOld && minimap_place_armed(mfx, mfy, in.shift)) ||
                           consume_modal_target(mfx, mfy, in.shift);
        if (!spent) {
            look_at_minimap(wx, wy);
            pointer_.minimap_drag = in.left_down;
        }
        pointer_.dragging = false;
    }
    if (in.right_pressed && !selection_.empty()) mission_view_.hooks.menu_items.off(campaign::CommandKind::SmartClick) ? say_forbidden() : minimap_move(f);
}

void MeleeGame::minimap_move(const PointerFrame& f) {
    const render::InputState& in = f.in;
    float wx, wy;
    minimap_point(f, wx, wy);
    sim::Order o;
    o.type = sim::OrderType::Move;
    o.tx = sim::Fixed::from_ratio(int(std::lround(double(wx) * 64.0)), 64);
    o.ty = sim::Fixed::from_ratio(int(std::lround(double(wy) * 64.0)), 64);
    o.lone = selection_.size() == 1;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const Unit& u = world_.unit(id);
        if (cat_ && u.alive && u.player == cfg_.human_player && !u.constructing && !u.catalog_id.empty()) {
            const std::string props = u.flying ? cat_->liftoff_target(u.catalog_id) : u.catalog_id;
            if (!props.empty() && !cat_->unit_rally_ability(props).empty()) {
                rally_unit(id, o.tx, o.ty, in.shift);
                continue;
            }
        }
        order_unit(id, o, in.shift);
    }
    cue_confirm_point(wx, wy, false);
    sound_.play_order(ctx_, camera_, human_lead_caster(), data::UnitEvent::Confirm, kUiCueTrim);
}

void MeleeGame::drop_shift_modes(const render::InputState& in) {
    if (armed_.modal_shift_kept && !in.shift) {
        armed_.modal_shift_kept = false;
        armed_.clear_moves();
    }
    if (armed_.cast_shift_kept && !in.shift) {
        armed_.cast_shift_kept = false;
        cancel_ability_cast();
    }
}

bool MeleeGame::cancel_armed_by_right(const PointerFrame& f) {
    static const bool kRightCancelOld = std::getenv("OMC_RIGHT_CANCEL_OLD") != nullptr;
    const bool cancelled = !kRightCancelOld && !f.over_bar && modal_armed();
    if (cancelled) clear_armed_modals();
    armed_.build = false;
    if (armed_.warp) armed_.clear_warp();
    armed_.refinery = false;
    return cancelled;
}

bool MeleeGame::on_minimap(const PointerFrame& f) const {
    return f.over_minimap && camera_.map_w > 0.0f && camera_.map_h > 0.0f;
}

bool MeleeGame::selection_controlled() const {
    return std::any_of(selection_.begin(), selection_.end(), [&](std::uint32_t id) {
        return ctx_.match.controls(cfg_.human_player, id);
    });
}

MeleeGame::PointerFrame MeleeGame::pointer_frame(const render::InputState& in, const Control& ctrl,
                                                 const ConsolePanel& console) {
    PointerFrame f{in, ctrl, console, HudRect{}};
    const bool drawn = mission_view_.presentation.hud_drawn();
    if (drawn && !mission_view_.presentation.hides(UiFrame::Minimap))
        f.minimap = hud_minimap_rect(in.view_w, in.view_h, console_tex_.ok() ? &console : nullptr);
    f.info_off = !drawn || mission_view_.presentation.hides(UiFrame::Info);
    f.card_off = !drawn || mission_view_.presentation.hides(UiFrame::CommandCard);
    f.over_minimap = f.over(f.minimap);
    f.over_bar = (drawn && hud_covers_point(in.view_w, in.view_h, &console, in.mouse_x, in.mouse_y)) ||
                 hud_buttons_.at(in.mouse_x, in.mouse_y);
    f.hot_slot = card_key_slot(in);
    return f;
}

void MeleeGame::handle_commands(const render::InputState& in, float aspect) {
    clear_placement_ghost();
    if (cues_) cue_cursor_point(false, 0.0f, 0.0f);
    drop_shift_modes(in);
    if (cfg_.human_player < 0 || !in.view_w || !in.view_h) return;
    render::Mat4 mvp = camera_.control.view_proj(aspect);
    Control ctrl = make_control(mvp, in.view_w, in.view_h, cfg_.human_player);
    ctrl.set_order_fn([this](std::uint32_t id, const sim::Order& o, bool q) { return order_unit(id, o, q); });
    if (route_action())
        ctrl.set_gather_fn([this](std::uint32_t id, std::uint32_t node) {
            ClientAction a;
            a.kind = ActionKind::Gather;
            a.units = {id};
            a.target = node;
            return act(std::move(a));
        });
    update_cursor(in, ctrl);

    ensure_console_texture(in.view_w, in.view_h);
    refresh_hud_layout(in.view_w, in.view_h);
    const ConsolePanel console = console_view();
    refresh_hud_buttons(in.view_w, in.view_h);
    const PointerFrame f = pointer_frame(in, ctrl, console);

    fixed_order_keys(f);
    aim_build_ghost(f);
    aim_warp_ghost(f);
    aim_land_ghost(f);
    aim_root_ghost(f);
    aim_cast_cue(f);

    if (drag_minimap_view(f)) return;
    if (const std::optional<HudPress> hp = hud_buttons_.route(in)) {
        on_hud_button(*hp);
        pointer_.dragging = false;
        return;
    }
    if (ping_click(f)) return;
    if (on_minimap(f)) {
        static const bool kMinimapKeysOld = std::getenv("OMC_MINIMAP_KEYS_OLD") != nullptr;
        if (f.hot_slot >= 0 && !kMinimapKeysOld && !in.left_pressed && !in.right_pressed) press_panel(f);
        else minimap_click(f);
        return;
    }
    if (in.right_pressed && f.over_bar && cast_policy_ && cat_ && !selection_.empty()) {
        mission_view_.hooks.menu_items.off(campaign::CommandKind::Buttons) ? say_forbidden() : toggle_autocast_at(f);
        return;
    }
    if (f.hot_slot >= 0 || (in.left_pressed && f.over_bar)) {
        if (press_panel(f)) return;
    } else if (in.left_pressed) {
        click_ground(f);
    }
    if (in.left_released && pointer_.dragging) release_drag(f);

    const bool right_cancelled = in.right_pressed && cancel_armed_by_right(f);
    if (in.right_pressed && !right_cancelled && !f.over_bar && selection_controlled()) mission_view_.hooks.menu_items.off(campaign::CommandKind::SmartClick) ? say_forbidden() : smart_click(f);

    const std::uint32_t lead = human_lead_caster();
    sound_.play_selection(ctx_, camera_, lead, pointer_.select_click);
    pointer_.select_click = false;
}

}
