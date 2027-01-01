#include <algorithm>
#include <cstdlib>
#include <string>
#include <utility>

#include "omc/app/script_refusal.hpp"
#include "match/match_internal.hpp"
#include "omc/app/melee_commands.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/data/economy.hpp"
#include "omc/data/requirements.hpp"
#include "omc/rules/command_gate.hpp"

namespace omc::app {

const char* CastPolicy::lacks(const sim::World& world, std::uint32_t caster_id, const std::string& abil_id) const {
    const sim::Unit& c = world.units()[caster_id];
    const auto booked = ondemand_.find(c.catalog_id + '\x1f' + abil_id);
    if (booked == ondemand_.end()) return nullptr;
    const sim::AbilitySpec* spec = abils_.spec(booked->second.slot);
    if (!abils_.ready(world, caster_id, booked->second.slot)) return "cooldown";
    if (abils_.energy_short(world, caster_id, booked->second.slot)) return "energy";
    if (spec && spec->life_cost.raw() > 0 && c.hp <= spec->life_cost) return "life";
    return charges_ready(world, c.player, charge_need(world, caster_id, abil_id)) ? nullptr : "charges";
}

bool MeleeGame::script_order_lacks(std::uint32_t id, const std::string& abil, int cmd) const {
    if (!cat_ || id >= world_.units().size()) return false;
    const data::Catalog::Entry* e = cat_->find("CAbil", abil);
    if (!e) return false;
    const sim::Unit& u = world_.units()[id];
    if (e->tag == "CAbilBehavior") {
        if (cmd != 0 || script_orders_.toggled.count({id, abil})) return false;
        if (u.cloaked)
            for (const std::string& behavior : cat_->array_links("CAbil", abil, "BehaviorArray"))
                if (cat_->cloak_drain(behavior)) return false;
        return u.energy < order_rules_.unit_energy_cost(ctx_, u, abil) || script_orders_.toggle_cooling(ctx_, id, abil);
    }
    return cast_policy_ && cmd == 0 && (e->tag == "CAbilEffectTarget" || e->tag == "CAbilEffectInstant") && cast_policy_->lacks(world_, id, abil);
}

std::string CastPolicy::why_not(const sim::World& world, std::uint32_t caster_id, const std::string& abil_id, std::uint32_t target_id, bool has_point,
                                Fixed px, Fixed py) const {
    const sim::Unit& c = world.units()[caster_id];
    const auto booked = ondemand_.find(c.catalog_id + '\x1f' + abil_id);
    if (booked == ondemand_.end()) return "the engine did not build this ability";
    const Entry* e = &booked->second;
    if (!button_allows(caster_id, *e)) return "requirement " + e->button_req + " is not met";
    if (!calldown_stocked(world, c.player, *e)) return "nothing is stored to call down";
    if (const char* what = lacks(world, caster_id, abil_id)) return what;
    const bool aimed = target_id < world.units().size() && target_id != caster_id;
    if (aimed) {
        const sim::Unit& t = world.units()[target_id];
        if (world.untargetable(t)) return "the target cannot be aimed at";
        if ((e->requires_ground && t.flying) || (e->requires_air && !t.flying)) return "the target is in the wrong plane";
        if (!autocast_filter_ok(world, c, t, e->target_filter)) return "the target filter";
        px = t.x;
        py = t.y;
    }
    if (!aimed && !has_point) return "the caster is no target of it";
    if (too_near(c, px, py, Fixed(), *e)) return "too near";
    const Fixed dx = px - c.x, dy = py - c.y, reach = e->range + c.radius;
    if (e->range.raw() > 0 && dx * dx + dy * dy > reach * reach) return "range, relation of the target or a condition on it";
    return "relation of the target or a condition on it";
}

std::string script_refusal(const MeleeGame& g, const campaign::OrderRefusals::Asked& a) {
    const data::Catalog* cat = g.catalog();
    const sim::World& world = g.world();
    if (!cat) return "the data are not read yet";
    if (!a.unit) return {};
    const sim::Unit& u = *a.unit;
    const std::uint32_t id = u.id;
    const std::string& abil = a.ability;
    const int cmd = a.command;
    const bool has_point = a.at_point;
    const sim::Fixed x = sim::Fixed::from_double(a.x), y = sim::Fixed::from_double(a.y);
    if (a.target && world.untargetable(*a.target)) return "the target cannot be aimed at";
    if (abil.empty()) return "the unit takes no such order now";
    const data::Catalog::Entry* e = cat->find("CAbil", abil);
    if (!e) return "no such ability";
    if (sim::World::ability_off(u, behavior_id_hash(abil))) return "the ability is switched off on this unit";
    if (u.constructing) return "the unit is under construction";
    if (world.is_morphing(id) || world.is_burrowing(id)) return "the unit is changing its form";
    const std::string& tag = e->tag;
    const bool warps = tag == "CAbilWarpTrain", trains = warps || tag == "CAbilTrain" || tag == "CAbilArmMagazine";
    if (trains || tag == "CAbilBuild" || tag == "CAbilResearch") {
        const char* row = tag == "CAbilBuild" ? "Build" : tag == "CAbilResearch" ? "Research" : tag == "CAbilArmMagazine" ? "Ammo" : "Train";
        const std::string index = row + std::to_string(cmd + 1);
        const auto info = cat->ability_info_row(abil, index);
        if (cmd < 0 || !info) return "no such command in the ability";
        if (!info->unit.empty() && u.player >= 0 && !world.unit_allowed(u.player, info->unit)) return info->unit + " is not allowed to the player";
        if (u.player >= 0 && !g.script_command_open(id, abil, index)) return "requirement " + cat->button_requirement(abil, index) + " is not met";
        if (warps && u.warp_cd.raw() > 0) return "cooldown";
        if (warps && !has_point) return "it needs a point";
        if (warps && !world.powered_at(x, y, u.player)) return "power";
        if (info->unit.empty()) return "the command makes no unit";
        if (u.player >= 0) {
            data::UnitCost c = data::unit_cost(*cat, info->unit);
            if (tag == "CAbilBuild") c = data::build_charge(*cat, info->unit, u.catalog_id, abil);
            if (const int n = squad_supply(info->unit_count); trains && !warps && n > 1) {
                c.minerals *= n;
                c.gas *= n;
            }
            static const bool kUnitPriceOld = std::getenv("OMC_REFUSAL_ROW_PRICE_OLD") != nullptr;
            if (trains && !warps && !kUnitPriceOld) {
                const sim::TrainRow extra = world.train_row(id, info->unit);
                c.minerals = std::max(0, c.minerals + extra.minerals);
                c.gas = std::max(0, c.gas + extra.gas);
                if (!world.train_row_ready(u.player, extra)) return "cooldown";
            }
            const sim::Player& p = world.player(u.player);
            if (p.minerals < c.minerals) return "minerals";
            if (p.gas < c.gas) return "gas";
            if (trains && !world.supply_room(u.player, make_unit(*cat, info->unit, u.player).supply_uses, squad_supply(warps ? 1 : info->unit_count))) return "supply";
        }
        if (tag == "CAbilBuild") return "the place or the builder";
        return trains ? "the queue is full or the producer is busy" : "already done or busy";
    }
    if (tag == "CAbilMorph" || tag == "CAbilMorphPlacement") {
        if (cmd != 0) return "no change of form is under way";
        if (u.player >= 0 && !rules::command_allowed(world, u.player, abil, "Execute")) return "the command is held back from the player";
        if (abil == cat->liftoff_ability(u.catalog_id) && u.flying) return "it is in the air already";
        if (u.land_early) return "it is still landing";
        if (world.morph_disabled(u)) return "a behavior holds its form";
        if (tag == "CAbilMorphPlacement" && !has_point) return "it needs a point";
        if (tag == "CAbilMorphPlacement") return "the place";
        const auto spec = g.player_morph_spec(u.player, abil);
        if (!spec || spec->target.empty()) return "the engine reads no form from this ability";
        if (u.player >= 0 && !world.unit_allowed(u.player, spec->target)) return spec->target + " is not allowed to the player";
        if (g.morph_start_blocked(id, abil)) return "the change cannot start now";
        if (u.player < 0) return "the change did not begin";
        const auto [minerals, gas] = morph_charge(*cat, u.catalog_id, abil);
        if (world.player(u.player).minerals < minerals) return "minerals";
        if (world.player(u.player).gas < gas) return "gas";
        const sim::Fixed more = make_unit(*cat, spec->target, u.player).supply_uses - u.supply_uses;
        return world.supply_room(u.player, more) ? "the change did not begin" : "supply";
    }
    if (tag == "CAbilBehavior") {
        if (cmd == 0 && u.player >= 0 && !g.script_command_open(id, abil, "On")) return "requirement " + cat->button_requirement(abil, "On") + " is not met";
        return cmd == 0 ? "energy or cooldown" : "it is not switched on";
    }
    if (tag == "CAbilHarvest" && cmd == 1) return u.carrying > 0 ? "no place takes what it carries" : "it carries nothing";
    if (tag == "CAbilTransport") return "the hold: room, size, owner or place";
    if (g.cast_policy() && (tag == "CAbilEffectTarget" || tag == "CAbilEffectInstant"))
        return g.cast_policy()->why_not(world, id, abil, a.target ? a.target->id : sim::kNoTarget, has_point, x, y);
    return "the engine does not serve command " + std::to_string(cmd) + " of " + tag;
}

}
