#include "match_internal.hpp"
#include "omc/app/cast_refusal.hpp"
#include "omc/sim/set_down.hpp"

namespace omc::app {

void MeleeGame::click_ground(const PointerFrame& f) {
    const render::InputState& in = f.in;
    const bool ordering = armed_.moving() && !selection_.empty();
    if (!armed_.warp && !armed_.build && !armed_.refinery && !armed_.root && !armed_.defender && !armed_.land &&
        !armed_.unload && !ordering && !has_pending_ability_cast()) {
        pointer_.begin_drag(in.mouse_x, in.mouse_y);
        return;
    }
    pointer_.dragging = false;
    if (armed_.warp) click_warp(f);
    else if (armed_.build) click_build(f);
    else if (armed_.refinery) click_refinery(f);
    else if (armed_.root) click_root(f);
    else if (armed_.defender) click_defender(f);
    else if (armed_.land) click_land(f);
    else if (armed_.unload) click_unload(f);
    else if (ordering) click_order(f);
    else click_cast(f);
}

void MeleeGame::click_warp(const PointerFrame& f) {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    sim::Fixed wx, wy;
    if (ctrl.ground_point(world_, f.at(), wx, wy))
        human_warp_train(armed_warp_gate(), armed_.warp_unit, wx, wy);
    if (!in.shift) {
        armed_.clear_warp();
    }
}

void MeleeGame::click_build(const PointerFrame& f) {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    sim::Fixed wx, wy;
    const bool have = ctrl.ground_point(world_, f.at(), wx, wy);
    place_pending_build(wx, wy, have, in.shift);
}

void MeleeGame::click_refinery(const PointerFrame& f) {
    const Control& ctrl = f.ctrl;
    std::uint32_t bw = sim::kNoTarget;
    for (std::uint32_t id : selection_)
        if (id < world_.units().size() && world_.unit(id).alive &&
            world_.unit(id).is_worker && world_.unit(id).player == cfg_.human_player) {
            bw = id;
            break;
        }
    sim::Fixed wx, wy;
    if (bw != sim::kNoTarget && cat_ &&
        ctrl.ground_point(world_, f.at(), wx, wy)) {
        std::uint32_t geyser = sim::kNoTarget;
        sim::Fixed best_d2;
        for (const Unit& u : world_.units()) {
            if (!u.alive || u.player >= 0 || !u.is_gas || u.resource_left <= 0) continue;
            const sim::Fixed r = u.radius + sim::Fixed::from_int(2);
            const sim::Fixed dx = u.x - wx, dy = u.y - wy, d2 = dx * dx + dy * dy;
            if (d2 > r * r) continue;
            if (geyser == sim::kNoTarget || d2 < best_d2) { geyser = u.id; best_d2 = d2; }
        }
        if (geyser != sim::kNoTarget) {
            if (route_action()) {
                ClientAction a;
                a.kind = ActionKind::GeyserBuild;
                a.units = {bw};
                a.target = geyser;
                act(std::move(a));
            } else {
                geyser_build(bw, geyser);
            }
        } else if (!build_site_old()) {
            world_.report_error(cfg_.human_player, sim::CmdError::CantBuildOnThat);
        }
    }
    armed_.refinery = false;
}

void MeleeGame::click_root(const PointerFrame& f) {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    sim::Fixed wx, wy;
    if (ctrl.ground_point(world_, f.at(), wx, wy)) root_order(wx, wy, in.shift);
}

void MeleeGame::click_defender(const PointerFrame& f) {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    sim::Fixed wx, wy;
    if (ctrl.ground_point(world_, f.at(), wx, wy))
        if (!defer_at(armed_.liberator, "defender:", wx, wy, in.shift))
            human_siege_defender(armed_.liberator, wx, wy);
    armed_.clear_defender();
}

void MeleeGame::click_land(const PointerFrame& f) {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    sim::Fixed wx, wy;
    static const bool kRelocateOld = std::getenv("OMC_ADDON_RELOCATE_OLD") != nullptr;
    if (!kRelocateOld && !armed_.land_addon.empty() && armed_.land_unit < world_.units().size() &&
        world_.unit(armed_.land_unit).alive && !world_.unit(armed_.land_unit).flying) {
        if (ctrl.ground_point(world_, f.at(), wx, wy))
            human_relocate_addon(armed_.land_unit, wx, wy, armed_.land_addon);
        armed_.clear_land();
    } else if (armed_.land_unit < world_.units().size() && world_.unit(armed_.land_unit).alive &&
        world_.unit(armed_.land_unit).flying &&
        ctrl.ground_point(world_, f.at(), wx, wy)) {
        if (!std::getenv("OMC_LAND_CARD_OLD")) land_site(armed_.land_unit, wx, wy);
        const std::string land_cmd = armed_.land_addon.empty() ? "land:" : "landaddon:" + armed_.land_addon;
        const bool in_bounds = wx.to_double() >= 0.0 && wy.to_double() >= 0.0 &&
                               wx.to_double() <= double(camera_.map_w) && wy.to_double() <= double(camera_.map_h);
        const bool ordered = in_bounds && world_.can_land(armed_.land_unit, wx, wy) &&
                                     defer_at(armed_.land_unit, land_cmd, wx, wy, in.shift)
                                 ? true
                             : !armed_.land_addon.empty()
                                 ? in_bounds && human_land_addon(armed_.land_unit, wx, wy, armed_.land_addon)
                                 : in_bounds && land_unit(armed_.land_unit, wx, wy);
        if (ordered) {
            armed_.clear_land();
        }
    } else {
        armed_.clear_land();
    }
}

void MeleeGame::click_unload(const PointerFrame& f) {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    sim::Fixed wx, wy;
    if (armed_.unload_unit < world_.units().size() && world_.unit(armed_.unload_unit).alive &&
        ctrl.ground_point(world_, f.at(), wx, wy)) {
        order_unit(armed_.unload_unit, sim::Order{sim::OrderType::Unload, wx, wy, sim::kNoTarget},
                   in.shift && !card_queue_rest_old());
    }
    armed_.clear_unload();
}

void MeleeGame::click_order(const PointerFrame& f) {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    sim::Fixed wx, wy;
    static const bool kAttackUnitOld = std::getenv("OMC_ATTACK_UNIT_CLICK_OLD") != nullptr;
    const std::uint32_t foe = armed_.attack && !kAttackUnitOld
                                  ? ctrl.pick_target(world_, f.at())
                                  : sim::kNoTarget;
    if (foe != sim::kNoTarget) {
        static const bool kRefuseOld = std::getenv("OMC_ATTACK_REFUSE_OLD") != nullptr;
        for (std::uint32_t id : selection_) {
            if (id >= world_.units().size() || id == foe) continue;
            if (!kRefuseOld && world_.attack_target_refused(world_.unit(id), world_.unit(foe))) continue;
            order_unit(id, sim::Order{sim::OrderType::Attack, sim::Fixed(), sim::Fixed(), foe}, in.shift);
        }
        cue_confirm_point(float(world_.unit(foe).x.to_double()), float(world_.unit(foe).y.to_double()), true);
        sound_.play_order(ctx_, camera_, human_lead_caster(), data::UnitEvent::AttackOrder, kUiCueTrim);
        if (in.shift) {
            armed_.modal_shift_kept = true;
        } else {
            armed_.clear_moves();
            armed_.modal_shift_kept = false;
        }
    } else if (ctrl.ground_point(world_, f.at(), wx, wy)) {
        consume_modal_target(wx, wy, in.shift);
    } else {
        sound_.play_order(ctx_, camera_, human_lead_caster(), data::UnitEvent::Confirm, kUiCueTrim);
        armed_.clear_moves();
    }
}

static std::uint32_t cast_target_at(const Control& ctrl, const sim::World& world, const ScreenPoint& p) {
    static const bool kAllyOld = std::getenv("OMC_CAST_ALLY_CLICK_OLD") != nullptr;
    std::uint32_t at = ctrl.pick_target(world, p);
    if (at == sim::kNoTarget) at = ctrl.pick_own(world, p);
    if (at == sim::kNoTarget && !kAllyOld) at = ctrl.pick_ally(world, p);
    return at;
}

void MeleeGame::click_cast(const PointerFrame& f) {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    static const bool kCardSmartOld = std::getenv("OMC_CARD_SMART_OLD") != nullptr;
    const data::Catalog::Entry* pce = cat_ ? cat_->find("CAbil", armed_.cast_abil) : nullptr;
    std::string ptag = pce ? pce->tag : std::string();
    if (ptag == "CAbilEffectTarget" && is_repair_ability(*cat_, armed_.cast_abil)) ptag = "CAbilRepair";
    if (!kCardSmartOld && (ptag == "CAbilHarvest" || ptag == "CAbilRepair" || ptag == "CAbilRally" ||
                           ptag == "CAbilTransport")) {
        if (card_smart_click(ptag, ctrl, f.at(), in.shift)) {
            if (ptag == "CAbilRally" && in.shift && !sim::SetDown::rally_queue_old()) armed_.cast_shift_kept = true;
            else cancel_ability_cast();
            sim::Fixed cwx, cwy;
            const bool cpt = ctrl.ground_point(world_, f.at(), cwx, cwy);
            cue_after_order(cpt, float(cwx.to_double()), float(cwy.to_double()), sim::kNoTarget);
            sound_.play_order(ctx_, camera_, human_lead_caster(), data::UnitEvent::Confirm, kUiCueTrim);
        }
    } else if (armed_.cast_mode == AbilTargetMode::Point || armed_.cast_mode == AbilTargetMode::UnitOrPoint) {
        if (armed_.cast_mode == AbilTargetMode::UnitOrPoint) {
            const std::uint32_t tgt = cast_target_at(ctrl, world_, f.at());
            if (tgt != sim::kNoTarget && cast_pending_at_target(tgt, in.shift)) return cue_confirm_target(tgt);
        }
        sim::Fixed wx, wy;
        if (ctrl.ground_point(world_, f.at(), wx, wy)) {
            const std::uint32_t caster = human_lead_caster();
            if (caster != sim::kNoTarget && is_nova_cast(caster, armed_.cast_abil)) {
                if (launch_nova(caster, wx, wy)) cancel_ability_cast();
            } else if (cast_pending_at_point(wx, wy, in.shift)) {
                cue_confirm_point(float(wx.to_double()), float(wy.to_double()), false);
            }
        }
    } else {
        const std::uint32_t tgt = cast_target_at(ctrl, world_, f.at());
        static const bool kRefusalOld = std::getenv("OMC_CAST_REFUSAL_OLD") != nullptr;
        if (tgt == sim::kNoTarget && !kRefusalOld) world_.report_error(cfg_.human_player, sim::CmdError::MustTargetUnit);
        if (tgt != sim::kNoTarget && cast_pending_at_target(tgt, in.shift)) cue_confirm_target(tgt);
    }
}

}
