#include "omc/app/cast_policy.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app {

namespace {

constexpr int kSelfCastReach = 7;

struct Reading {
    bool harms = false, heals = false, nuke = false;
    sim::Fixed radius;
    bool spares_buildings = false;
};

bool weakens(const sim::EffectNode& n) {
    const std::int32_t whole = sim::Fixed::from_int(1).raw();
    return n.beh_root || n.beh_stun || n.beh_control_transfer || n.beh_suppress_attack || n.beh_disable_abils || n.beh_dmg_per_tick.raw() > 0 ||
           n.move_speed_mult.raw() < whole || n.attack_speed_mult.raw() < whole;
}

void read_node(const std::vector<sim::EffectNode>& tree, std::int32_t at, std::vector<char>& seen, Reading& out) {
    if (at < 0 || std::size_t(at) >= tree.size() || seen[std::size_t(at)]) return;
    seen[std::size_t(at)] = 1;
    const sim::EffectNode& n = tree[std::size_t(at)];
    out.harms = out.harms || n.kind == sim::EffectKind::Damage || (n.kind == sim::EffectKind::ApplyBehavior && weakens(n));
    out.heals = out.heals || n.kind == sim::EffectKind::Heal || n.kind == sim::EffectKind::CreateHealer;
    out.nuke = out.nuke || n.kind == sim::EffectKind::UseCalldown;
    if (out.radius.raw() <= 0 && n.radius.raw() > 0) {
        out.radius = n.radius;
        out.spares_buildings = n.search_exclude_structure || n.persist_excludes_structure || (n.search_exc_attr & sim::kAttrStructure) != 0;
    }
    for (const std::int32_t next : {std::int32_t(n.initial), std::int32_t(n.periodic), std::int32_t(n.impact), std::int32_t(n.expire), std::int32_t(n.final_effect)})
        read_node(tree, next, seen, out);
    for (const sim::EffectRef c : n.children) read_node(tree, std::int32_t(c), seen, out);
    for (const sim::EffectRef c : n.periodic_seq) read_node(tree, std::int32_t(c), seen, out);
}

Reading read_ability(const AbilityBuild& b) {
    Reading out;
    if (b.tree.empty()) {
        sim::EffectNode root;
        root.kind = b.def.kind;
        root.radius = b.def.radius;
        root.beh_root = b.def.beh_root;
        root.beh_stun = b.def.beh_stun;
        root.beh_control_transfer = b.def.beh_control_transfer;
        root.beh_suppress_attack = b.def.beh_suppress_attack;
        root.beh_disable_abils = b.def.beh_disable_abils;
        root.beh_dmg_per_tick = b.def.beh_dmg_per_tick;
        root.move_speed_mult = b.def.move_speed_mult;
        root.attack_speed_mult = b.def.attack_speed_mult;
        std::vector<char> seen(1, 0);
        read_node({root}, 0, seen, out);
        return out;
    }
    std::vector<char> seen(b.tree.size(), 0);
    read_node(b.tree, b.tree_root, seen, out);
    return out;
}

}

const std::vector<CastPolicy::Entry>& CastPolicy::choice_entries(sim::World& world, const std::string& unit_id) {
    const auto known = choice_cache_.find(unit_id);
    if (known != choice_cache_.end()) return known->second;
    std::vector<Entry> out;
    for (const std::string& abil : cat_->array_links("CUnit", unit_id, "AbilArray")) {
        const data::Catalog::Entry* te = abil.empty() ? nullptr : cat_->find("CAbil", abil);
        if (!te || (te->tag != "CAbilEffectTarget" && te->tag != "CAbilEffectInstant")) continue;
        const auto shape = make_ability(*cat_, abil);
        if (!shape) continue;
        const Reading r = read_ability(*shape);
        const AbilTargetMode aim = ability_target_mode(*cat_, abil);
        const sim::EffectKind root = shape->tree.empty() ? shape->def.kind : shape->tree[std::size_t(shape->tree_root)].kind;
        const bool at_self = aim == AbilTargetMode::Instant && root == sim::EffectKind::ApplyBehavior;
        if (r.nuke || (!r.harms && !r.heals && !at_self) || (aim == AbilTargetMode::Instant && !at_self && r.radius.raw() <= 0)) continue;
        if (!book_ability(world, unit_id, abil)) continue;
        Entry e = computer_entry(world, unit_id, abil, *shape);
        e.button_req = cat_->button_requirement(abil, "Execute");
        e.support = !r.harms && r.heals && aim != AbilTargetMode::Instant;
        e.self_cast = aim == AbilTargetMode::Instant;
        e.point_cast = !e.support && (aim == AbilTargetMode::Point || aim == AbilTargetMode::UnitOrPoint);
        e.engage_range = !e.self_cast ? e.range : r.radius.raw() > 0 ? r.radius : Fixed::from_int(kSelfCastReach);
        e.aoe_radius = r.radius;
        e.aoe_spares_buildings = r.spares_buildings;
        out.push_back(std::move(e));
    }
    return choice_cache_.emplace(unit_id, std::move(out)).first->second;
}

std::optional<CastPolicy::Choice> CastPolicy::choose(sim::World& world, std::uint32_t caster) {
    if (caster >= world.units().size() || world.units()[caster].catalog_id.empty() || pending_cast(world, caster)) return std::nullopt;
    const GateScope scope(*this);
    const std::vector<Entry>& all = choice_entries(world, world.units()[caster].catalog_id);
    for (const Entry& kept : all) {
        if (autocast_peek(world, caster, kept.abil_id) || !abils_.ready(world, caster, kept.slot) || !button_allows(caster, kept)) continue;
        if (sim::World::ability_off(world.units()[caster], behavior_id_hash(kept.abil_id))) continue;
        if (kept.charged && !charges_ready(world, world.units()[caster].player, charge_need(world, caster, kept.abil_id))) continue;
        Entry e = kept;
        if (const Entry* now = ensure_booked(world, caster, kept.abil_id)) {
            if (kept.engage_range == kept.range) e.engage_range = now->range;
            e.range = now->range;
            e.nearest = now->nearest;
        }
        const sim::Unit& u = world.units()[caster];
        Choice c;
        c.ability = e.abil_id;
        if (e.self_cast) {
            c.target = caster;
            if (!enemy_within(world, u, e.engage_range, true, e.aoe_spares_buildings)) continue;
        } else if (e.point_cast) {
            if (!best_point(world, u, e, c.x, c.y)) continue;
            c.at_point = true;
        } else {
            c.target = e.support ? wounded_ally(world, u, e.engage_range, e.heal_vital, &e) : best_target(world, u, e);
            if (c.target == sim::kNoTarget) continue;
        }
        if (abils_.castable(world, caster, e.slot, c.target)) return c;
    }
    return std::nullopt;
}

void wire_thinking(campaign::MissionScript& script, MeleeGame& game) {
    script.natives().player_catalogs.set_upgrades(game.cast_policy() ? game.cast_policy()->upgrades() : nullptr);
    script.natives().thinking.set_chooser([g = &game](std::uint32_t id, campaign::UnitThinking::Cast& out) {
        const auto c = g->catalog() && g->cast_policy() ? g->cast_policy()->choose(g->world(), id) : std::nullopt;
        if (c) out = {c->ability, c->target, c->at_point, c->x.to_double(), c->y.to_double()};
        return c.has_value();
    });
}

}
