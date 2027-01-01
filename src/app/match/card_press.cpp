#include "match_internal.hpp"
#include "omc/app/cast_refusal.hpp"

namespace omc::app {

bool runs_by_itself(const data::Catalog& cat, const sim::Unit& u, const std::string& unit_type, const std::string& ability) {
    static const bool old = std::getenv("OMC_CLOAK_OTHER_TOGGLES_OLD") != nullptr;
    const bool creeps = u.has_toggle_creep && u.creep_gen_on, veiled = u.cloaked && u.can_cloak();
    if (old || (!creeps && !veiled)) return creeps || veiled;
    const std::string creep = cat.unit_toggled_creep_source(unit_type);
    for (const std::string& b : cat.array_links("CAbil", ability, "BehaviorArray"))
        if ((creeps && b == creep) || (veiled && cat.cloak_drain(b))) return true;
    return false;
}

void MeleeGame::toggle_autocast_at(const PointerFrame& f) {
    if (f.card_off) return;
    const int cell = command_cell_at(f);
    if (cell < 0) return;
    const CardLayout layout = command_card_layout();
    for (const AbilityCardEntry& ab : layout.abilities) {
        if (ab.slot != cell) continue;
        if (toggle_hangar_auto_build(ab.ability)) return;
        if (!cat_->ability_autocast(ab.ability).offered) return;
        static const bool kToggleEachOld = std::getenv("OMC_AUTOCAST_TOGGLE_EACH_OLD") != nullptr;
        if (route_action()) {
            ClientAction aa;
            aa.kind = ActionKind::AutocastSet;
            aa.units = selection_;
            aa.abil = ab.ability;
            aa.flags = kToggleEachOld ? 4 : 0;
            act(aa);
        } else {
            set_autocast_units(selection_, ab.ability, kToggleEachOld);
        }
        sound_.play_order(ctx_, camera_, human_lead_caster(), data::UnitEvent::Confirm, kUiCueTrim);
        return;
    }
}

int MeleeGame::command_cell_at(const PointerFrame& f) const {
    const render::InputState& in = f.in;
    for (int i = 0; i < kCommandCols * kCommandRows && i < CommandCard::kSlots; ++i)
        if (f.over(hud_command_cell(in.view_w, in.view_h, i, &f.console))) return i;
    return -1;
}

bool MeleeGame::click_cargo(const PointerFrame& f) {
    const render::InputState& in = f.in;
    if (f.info_off || selection_.size() != 1 || !human_owns(selection_[0])) return false;
    const std::uint32_t carrier = selection_[0];
    const std::vector<std::uint32_t> hold = world_.passengers(carrier);
    for (std::size_t c = 0; c < hold.size(); ++c) {
        const HudRect s = hud_cargo_slot(in.view_w, in.view_h, int(c), &f.console);
        if (s.w() <= 0 || !f.over(s)) continue;
        if (route_action()) {
            ClientAction ua;
            ua.kind = ActionKind::Unload;
            ua.units = {carrier};
            ua.target = std::uint32_t(c);
            act(ua);
        } else {
            world_.unload_one(carrier, int(c));
        }
        return true;
    }
    return false;
}

bool MeleeGame::click_queue(const PointerFrame& f) {
    const render::InputState& in = f.in;
    if (selection_.size() != 1 || !human_owns(selection_[0])) return false;
    const std::uint32_t producer = selection_[0];
    const int queued = world_.queued_count(producer);
    for (int q = 0; q < queued; ++q) {
        const HudRect s = hud_queue_slot(in.view_w, in.view_h, q, &f.console);
        if (s.w() <= 0 || !f.over(s)) continue;
        if (route_action()) {
            ClientAction qa;
            qa.kind = ActionKind::CancelTrainSlot;
            qa.units = {producer};
            qa.target = std::uint32_t(q);
            act(qa);
        } else {
            world_.cancel_train_slot(producer, q);
        }
        return true;
    }
    return false;
}

bool MeleeGame::click_group_pane(const PointerFrame& f) {
    const render::InputState& in = f.in;
    if (hud_group_pane_ids_.empty()) return false;
    const auto pick_kind = [&](std::uint32_t id) {
        rebuild_subgroups();
        const std::vector<Subgroup>& kinds = armed_.groups.subgroups;
        std::size_t at = 0;
        while (at < kinds.size() && std::find(kinds[at].units.begin(), kinds[at].units.end(), id) == kinds[at].units.end()) ++at;
        if (at == kinds.size() || (!in.key_ctrl && (in.shift || at == armed_.groups.active))) return false;
        if (in.key_ctrl) set_selection(std::vector<std::uint32_t>(kinds[at].units));
        else armed_.groups.active = at;
        group_page_ = 0;
        return true;
    };
    for (const HudPageButton& pb : hud_page_buttons_)
        if (f.over(pb.rect)) {
            group_page_ = pb.page;
            return true;
        }
    for (std::size_t i = 0; i < hud_group_pane_ids_.size(); ++i) {
        const HudRect s = hud_group_slot(in.view_w, in.view_h, int(i), &f.console);
        if (s.w() <= 0 || !f.over(s)) continue;
        const std::uint32_t id = hud_group_pane_ids_[i];
        if (!touch_kind_old() && pick_kind(id)) return true;
        if (in.shift) {
            std::vector<std::uint32_t> rest;
            for (std::uint32_t k : selection_)
                if (k != id) rest.push_back(k);
            set_selection(rest);
        } else {
            set_selection({id});
        }
        return true;
    }
    return false;
}

bool MeleeGame::press_panel(const PointerFrame& f) {
    const render::InputState& in = f.in;
    pointer_.dragging = false;
    if (f.hot_slot < 0 && (click_cargo(f) || click_queue(f) || click_group_pane(f))) return true;
    const CardLayout layout = command_card_layout();
    const bool barred = f.hot_slot < 0 && !f.card_off && mission_view_.hooks.menu_items.off(campaign::CommandKind::Buttons);
    if (barred && command_cell_at(f) >= 0) say_forbidden();
    const int slot = f.hot_slot >= 0 ? f.hot_slot : f.card_off || barred ? -1 : command_cell_at(f);
    if (slot >= 0 && slot < kCommandCols * kCommandRows && slot < CommandCard::kSlots)
        press_card_slot(layout, slot, in.shift);
    return false;
}

void MeleeGame::press_card_slot(const CardLayout& layout, int slot, bool shift) {
    const PlayerView view(ctx_, cfg_.human_player);
    const CommandButton& cell = layout.card.slots[slot];
    if (cell.is_passive) return;
    tell_mission_of_button(slot, cell);
    if (cell.select_larva != sim::kNoTarget) {
        press_select_larva(cell.select_larva);
        return;
    }
    if (cell.select_builder != sim::kNoTarget) {
        press_select_builder(cell.select_builder);
        return;
    }
    if (cell.is_cancel && press_cancel()) return;
    if (press_ability(layout, slot, shift) || press_train(layout, slot)) return;
    if (press_submenu(layout, slot) || press_build(layout, slot)) return;
    cancel_ability_cast();
    press_order_button(cell.ability, shift);
}

void MeleeGame::disarm_orders() {
    cancel_ability_cast();
    armed_.clear_moves();
}

void MeleeGame::press_select_larva(std::uint32_t hall) {
    std::vector<std::uint32_t> brood;
    for (const sim::Unit& l : world_.units())
        if (l.alive && l.spawn_parent == hall) brood.push_back(l.id);
    if (brood.empty()) return;
    disarm_orders();
    set_selection(brood);
}

void MeleeGame::press_select_builder(std::uint32_t builder) {
    if (builder >= world_.units().size() || !world_.units()[builder].alive) return;
    disarm_orders();
    set_selection({builder});
}

bool MeleeGame::press_cancel() {
    const std::uint32_t building = selected_constructing_building();
    const std::uint32_t producer = selected_training_producer();
    if (building == sim::kNoTarget && producer == sim::kNoTarget && (cancel_eggs() || cancel_channels())) return true;
    if (building == sim::kNoTarget && producer != sim::kNoTarget) {
        disarm_orders();
        if (route_action()) act(ClientAction{ActionKind::CancelTrain, {producer}});
        else world_.cancel_train(producer);
        return true;
    }
    if (building != sim::kNoTarget && cat_) {
        cancel_sites(building);
        return true;
    }
    return cat_ && (cancel_rooting() || cancel_cocoons());
}

bool MeleeGame::cancel_eggs() {
    const std::vector<std::uint32_t> eggs = selected_cancel_eggs();
    if (eggs.empty()) return false;
    disarm_orders();
    if (route_action()) act(ClientAction{ActionKind::CancelEggs, eggs});
    else
        for (std::uint32_t egg : eggs) world_.cancel_egg(egg);
    return true;
}

bool MeleeGame::cancel_channels() {
    if (std::getenv("OMC_NO_CHANNEL_CANCEL")) return false;
    const bool channel = std::any_of(selection_.begin(), selection_.end(), [&](std::uint32_t id) {
        return id < world_.units().size() && world_.is_channelling(id);
    });
    if (!channel) return false;
    disarm_orders();
    if (route_action()) act(ClientAction{ActionKind::CancelChannel, selection_});
    else
        for (std::uint32_t id : selection_)
            if (id < world_.units().size()) world_.cancel_channel(id);
    return true;
}

void MeleeGame::cancel_sites(std::uint32_t building) {
    const PlayerView view(ctx_, cfg_.human_player);
    disarm_orders();
    static const bool kCancelOneOld = std::getenv("OMC_CANCEL_ALL_BUILDINGS_OLD") != nullptr;
    std::vector<std::uint32_t> sites{building};
    if (!kCancelOneOld)
        for (std::uint32_t id : selection_) {
            if (id == building || id >= world_.units().size()) continue;
            const sim::Unit& o = world_.units()[id];
            if (o.alive && o.player == cfg_.human_player && o.constructing && o.speed.raw() == 0) sites.push_back(id);
        }
    if (route_action()) {
        act(ClientAction{ActionKind::CancelConstruction, sites});
        return;
    }
    for (std::uint32_t site : sites) {
        const sim::Unit& b = world_.units()[site];
        const data::UnitCost bc = data::build_charge(*cat_, b.catalog_id);
        const auto rf = cat_->refund_fraction(cat_->build_ability_of(b.catalog_id), "Minerals");
        const sim::Fixed refund = rf ? sim::Fixed::from_double(*rf) : sim::Fixed::from_ratio(3, 4);
        if (world_.cancel_construction(site, bc.minerals, bc.gas, refund))
            selection_.erase(std::remove(selection_.begin(), selection_.end(), site), selection_.end());
    }
}

bool MeleeGame::cancel_rooting() {
    if (std::getenv("OMC_ROOT_PLACEMENT_OLD")) return false;
    std::vector<std::string> rooting;
    for (std::uint32_t id : selection_) {
        const auto ma = order_rules_.kept.morph_abil.find(id);
        if (ma == order_rules_.kept.morph_abil.end() || !world_.is_morphing(id)) continue;
        const data::Catalog::Entry* me = cat_->find("CAbil", ma->second);
        if (me && me->tag == "CAbilMorphPlacement") rooting.push_back(ma->second);
    }
    bool cancelled = false;
    for (const std::string& abil : rooting) cancelled = human_cancel_morph(abil) || cancelled;
    if (cancelled) disarm_orders();
    return cancelled;
}

bool MeleeGame::cancel_cocoons() {
    if (std::getenv("OMC_COCOON_CANCEL_OLD")) return false;
    std::vector<std::string> cocoons;
    for (std::uint32_t id : selection_)
        if (id < world_.units().size() && !cocoon_of(world_.unit(id)).empty())
            if (const auto ma = order_rules_.kept.morph_abil.find(id); ma != order_rules_.kept.morph_abil.end() &&
                std::find(cocoons.begin(), cocoons.end(), ma->second) == cocoons.end())
                cocoons.push_back(ma->second);
    bool cancelled = false;
    for (const std::string& abil : cocoons) cancelled = human_cancel_morph(abil) || cancelled;
    if (cancelled) disarm_orders();
    return cancelled;
}

bool MeleeGame::press_ability(const CardLayout& layout, int slot, bool shift) {
    const auto it = std::find_if(layout.abilities.begin(), layout.abilities.end(),
                                 [&](const AbilityCardEntry& e) { return e.slot == slot; });
    if (it == layout.abilities.end()) return false;
    const AbilityCardEntry& ab = *it;
    if (!ab.requirement_met && cat_ && !OMC_ENV_ONCE("OMC_REQUIREMENT_WORD_OLD"))
        if (const std::string word = data::unmet_requirement_text(*cat_, cat_->button_requirement(ab.ability, ab.command), human_tech_state(human_lead_caster())); !word.empty())
            messages_.emit(MsgZone::Error, word, hud_authored_ && hud_authored_->error_timing.ok() ? hud_authored_->error_timing.duration_ms / 1000.0f : 5.0f);
    if (!ab.requirement_met || !cat_ || refuse_ability_press(ab, layout.card.slots[slot].cooldown)) return true;
    if (ability_target_mode(*cat_, ab.ability) == AbilTargetMode::Instant) report_cast_refusal(world_, cat_, cfg_.human_player, selection_, ab.ability, {});
    disarm_orders();
    if (press_liberator(ab, shift) || press_verb(ab, shift)) return true;
    const data::Catalog::Entry* entry = cat_->find("CAbil", ab.ability);
    if (entry && entry->tag == "CAbilMorphPlacement" && !std::getenv("OMC_ROOT_PLACEMENT_OLD")) {
        armed_.root = true;
        armed_.root_abil = ab.ability;
    } else if (const auto ms = cat_->morph_spec(ab.ability); ms && !ms->target.empty()) {
        press_morph(ab.ability, shift);
    } else {
        press_cast(ab, shift);
    }
    return true;
}

bool MeleeGame::press_liberator(const AbilityCardEntry& ab, bool shift) {
    static const bool kLibOld = std::getenv("OMC_LIBERATOR_OPENER_OLD") != nullptr;
    if (kLibOld) return false;
    if (ab.ability == "LiberatorAGTarget" && selected_liberator() != sim::kNoTarget) {
        armed_.liberator = selected_liberator();
        armed_.defender = true;
        return true;
    }
    if (ab.ability == "LiberatorAATarget" && selected_liberator_ag() != sim::kNoTarget) {
        liberator_to_air(shift);
        return true;
    }
    return false;
}

void MeleeGame::liberator_to_air(bool shift) {
    if (!defer_at(selected_liberator_ag(), "body:LiberatorMorphtoAA", {}, {}, shift))
        human_morph(selected_liberator_ag(), "LiberatorMorphtoAA");
}

bool MeleeGame::press_verb(const AbilityCardEntry& ab, bool shift) {
    if (ab.command == "Halt" && human_halt_build(ab.ability)) return true;
    if (queue_card_ability(ab.ability, ab.command, shift)) return true;
    if (ab.command == "LoadAll" && human_load_all(ab.ability)) return true;
    if (human_toggle_cloak(ab.ability, ab.command) || human_toggle_weapon(ab.ability, ab.command)) return true;
    if (human_toggle_creep(ab.ability, ab.command) || human_salvage(ab.ability) || human_arm_hangar(ab.ability))
        return true;
    const data::Catalog::Entry* entry = cat_->find("CAbil", ab.ability);
    if (entry && entry->tag == "CAbilResearch") {
        for (const std::uint32_t pid : producers_by_queue(human_lead_caster()))
            if (human_research(ab.ability, ab.command, pid)) break;
        return true;
    }
    static const bool kPlainOld = std::getenv("OMC_CARD_BEHAVIOR_TOGGLE_OLD") != nullptr;
    if (!kPlainOld && entry && entry->tag == "CAbilBehavior" && (ab.command == "On" || ab.command == "Off")) return true;
    if (ab.command == "Return" && cat_->is_harvest_ability(ab.ability)) {
        human_return_cargo(human_lead_caster());
        return true;
    }
    if (ab.command != "Cancel") return false;
    return human_cancel_morph(ab.ability) ||
           (!std::getenv("OMC_EFFECT_CANCEL_IDLE_OLD") && human_cancel_effect(ab.ability));
}

void MeleeGame::press_morph(const std::string& ability, bool shift) {
    const std::vector<std::uint32_t> now = defer_busy(selection_, "morph:" + ability, shift);
    if (now.size() == selection_.size()) {
        human_morph_selection(ability);
    } else if (!now.empty()) {
        const std::vector<std::uint32_t> keep = selection_;
        selection_ = now;
        human_morph_selection(ability);
        selection_ = keep;
    }
}

void MeleeGame::press_cast(const AbilityCardEntry& ab, bool shift) {
    const AbilTargetMode m = ability_target_mode(*cat_, ab.ability);
    if (m == AbilTargetMode::Instant) {
        armed_.cast_queued = shift && !cast_queue_old();
        human_cast_instant(ab.ability);
        armed_.cast_queued = false;
    } else {
        begin_ability_cast(ab.ability, ab.command);
        armed_.cast_mode = m;
    }
}

bool MeleeGame::hire_spent(const TrainCardEntry& e) {
    static const bool old = std::getenv("OMC_HIRE_CHARGE_WORD_OLD") != nullptr;
    if (old || e.charges < 0 || e.charges >= world_.train_row(e.producer, e.unit).charge_use) return false;
    world_.report_error(cfg_.human_player, sim::CmdError::NotEnoughCharges);
    return true;
}

bool MeleeGame::press_train(const CardLayout& layout, int slot) {
    const auto it = std::find_if(layout.trains.begin(), layout.trains.end(),
                                 [&](const TrainCardEntry& e) { return e.slot == slot; });
    if (it == layout.trains.end()) return false;
    const TrainCardEntry& tr = *it;
    if (tr.requirement_met && tr.cooldown > 0.0f) {
        world_.report_error(cfg_.human_player, sim::CmdError::Cooldown);
        return true;
    }
    if (!tr.requirement_met && tr.tech_met && hire_spent(tr)) return true;
    if (!tr.requirement_met || refuse_cost(tr.minerals, tr.gas) || (!tr.warp && refuse_supply(tr.unit, tr.count))) return true;
    disarm_orders();
    if (tr.warp) {
        armed_.build = armed_.refinery = false;
        armed_.warp = true;
        armed_.warp_gate = tr.producer;
        armed_.warp_unit = tr.unit;
        return true;
    }
    for (const std::uint32_t pid : producers_by_queue(tr.producer))
        if (human_train(pid, tr.unit)) break;
    return true;
}

bool MeleeGame::press_submenu(const CardLayout& layout, int slot) {
    const auto it = std::find_if(layout.submenus.begin(), layout.submenus.end(),
                                 [&](const SubmenuCardEntry& e) { return e.slot == slot; });
    if (it == layout.submenus.end()) return false;
    const SubmenuCardEntry& sm = *it;
    disarm_orders();
    set_card_page(sm.target_page);
    return true;
}

bool MeleeGame::press_build(const CardLayout& layout, int slot) {
    const auto it = std::find_if(layout.builds.begin(), layout.builds.end(),
                                 [&](const BuildCardEntry& e) { return e.slot == slot; });
    if (it == layout.builds.end()) return false;
    const BuildCardEntry& bd = *it;
    if (bd.requirement_met && !refuse_cost(bd.minerals, bd.gas)) human_build(bd.worker, bd.unit);
    return true;
}

void MeleeGame::press_order_button(int ability, bool shift) {
    switch (ability) {
        case kMeleeAbilLiberatorDefender: press_defender(); break;
        case kMeleeAbilLiberatorFighter: liberator_to_air(shift); break;
        case kMeleeAbilMergeArchon: human_merge(); break;
        case kMeleeAbilBurrow: press_burrow(true, shift); break;
        case kMeleeAbilUnburrow: press_burrow(false, shift); break;
        case kMeleeAbilLiftOff: press_lift_off(shift); break;
        case kMeleeAbilLowerDepot: press_depot(true, shift); break;
        case kMeleeAbilRaiseDepot: press_depot(false, shift); break;
        case kMeleeAbilLand: press_land(); break;
        case kMeleeAbilUnloadAll: press_unload_all(shift); break;
        case kMeleeAbilStop:
            for (std::uint32_t id : selection_) stop_unit(id);
            armed_.attack = armed_.patrol = armed_.unload = false;
            break;
        case kMeleeAbilHold:
            for (std::uint32_t id : defer_busy(selection_, "hold", shift))
                order_unit(id, sim::Order{sim::OrderType::HoldPosition});
            armed_.attack = armed_.patrol = armed_.unload = false;
            break;
        case kMeleeAbilAttack:
            armed_.attack = true;
            armed_.move = armed_.patrol = armed_.unload = false;
            break;
        case kMeleeAbilMove:
            armed_.move = true;
            armed_.attack = armed_.patrol = false;
            break;
        case kMeleeAbilPatrol:
            armed_.patrol = true;
            armed_.move = armed_.attack = armed_.unload = false;
            break;
        default: break;
    }
}

void MeleeGame::press_defender() {
    armed_.liberator = selected_liberator();
    if (armed_.liberator != sim::kNoTarget) armed_.defender = true;
    armed_.clear_moves();
}

void MeleeGame::press_burrow(bool down, bool shift) {
    if (!cat_) return;
    for (std::uint32_t id : defer_busy(selected_burrowers(!down), down ? "burrow:down" : "burrow:up", shift))
        if (!down || burrow_command_allowed(id)) human_burrow(id, down);
}

void MeleeGame::press_lift_off(bool shift) {
    if (!cat_) return;
    const std::uint32_t id = selected_liftoff_structure(false);
    if (id == sim::kNoTarget || liftoff_busy(id) || defer_at(id, "lift:", {}, {}, shift)) return;
    if (route_action()) {
        act(ClientAction{ActionKind::LiftOff, {id}});
        return;
    }
    const auto ls = cat_->liftoff_spec(cat_->liftoff_ability(world_.units()[id].catalog_id));
    world_.lift_off(id, ls ? sim::Fixed::from_double(ls->lock) : sim::Fixed(),
                    ls ? sim::Fixed::from_double(ls->rise_delay) : sim::Fixed(),
                    ls ? sim::Fixed::from_double(ls->rise) : sim::Fixed());
}

void MeleeGame::press_depot(bool lower, bool shift) {
    if (!cat_) return;
    if (const std::uint32_t id = selected_depot(!lower); id != sim::kNoTarget)
        for (std::uint32_t d : defer_busy({id}, lower ? "depot:down" : "depot:up", shift)) human_depot(d, lower);
}

void MeleeGame::press_land() {
    armed_.land_unit = selected_liftoff_structure(true);
    if (armed_.land_unit != sim::kNoTarget) armed_.land = true;
    armed_.land_addon.clear();
    armed_.defender = false;
    armed_.clear_moves();
}

void MeleeGame::press_unload_all(bool shift) {
    armed_.unload_unit = selected_loaded_transport();
    static const bool kUnloadAllTargeted = std::getenv("OMC_UNLOAD_ALL_TARGETED") != nullptr;
    if (armed_.unload_unit != sim::kNoTarget && cat_ && !kUnloadAllTargeted &&
        !cat_->transport_unload_targeted(world_.unit(armed_.unload_unit).catalog_id)) {
        const sim::Unit& tu = world_.unit(armed_.unload_unit);
        if (!defer_at(armed_.unload_unit, "unload:", {}, {}, shift))
            order_unit(armed_.unload_unit, sim::Order{sim::OrderType::Unload, tu.x, tu.y,
                                                          sim::kNoTarget});
        armed_.unload_unit = sim::kNoTarget;
    }
    if (armed_.unload_unit != sim::kNoTarget) armed_.unload = true;
    armed_.defender = false;
    armed_.land = false;
    armed_.clear_moves();
}

}
