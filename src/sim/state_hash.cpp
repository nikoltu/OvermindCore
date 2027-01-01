#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/sim/weapon.hpp"

namespace omc::sim {

bool World::state_hash_wide_old() {
    static const bool kOld = std::getenv("OMC_STATE_HASH_WIDE_OLD") != nullptr;
    return kOld;
}

uint64_t World::state_hash() const { return state_hash_marked(nullptr); }

std::vector<HashMark> World::state_hash_sections() const {
    std::vector<HashMark> marks;
    state_hash_marked(&marks);
    return marks;
}

uint64_t World::state_hash_marked(std::vector<HashMark>* marks) const {
    auto mix = [](uint64_t h, uint64_t v) {
        h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
        return h;
    };
    uint64_t h = 1469598103934665603ull;
    auto mark = [&](uint32_t section, uint32_t unit) {
        if (marks) marks->push_back(HashMark{section, unit, h});
    };
    h = mix(h, uint64_t(tick_));
    h = mix(h, rng_.state());
    if (rules_.fog_acquire) h = mix(h, 0xF06Au);
    mark(kHashSectionHeader, kNoTarget);
    for (const StatModInstance& m : effect_state_.stat_mods) {
        h = mix(h, m.target);
        h = mix(h, uint32_t(m.stat));
        h = mix(h, uint32_t(m.delta.raw()));
        h = mix(h, uint32_t(m.timer.raw()));
    }
    for (const KnockImpulse& im : combat_.knockbacks) {
        h = mix(h, im.target);
        h = mix(h, uint32_t(im.remaining.raw()));
    }
    for (const ForceFieldInstance& ff : combat_.force_fields) {
        h = mix(h, uint32_t(ff.x.raw()));
        h = mix(h, uint32_t(ff.y.raw()));
        h = mix(h, uint32_t(ff.timer.raw()));
    }
    for (const ChargePool& p : effect_state_.charge_pools) {
        h = mix(h, uint32_t(p.player));
        h = mix(h, uint32_t(p.count));
        h = mix(h, uint32_t(p.next_tick));
        for (char ch : p.link) h = mix(h, uint32_t(static_cast<unsigned char>(ch)));
    }
    mark(kHashSectionEffects, kNoTarget);
    if (rules_.cooldown_paused_mask) h = mix(h, rules_.cooldown_paused_mask);
    if (rules_.unharmed_mask) h = mix(h, rules_.unharmed_mask);
    if (rules_.restrictions_off_mask) h = mix(h, rules_.restrictions_off_mask ^ 0x85ebca6bu);
    if (rules_.workers_last_mask) h = mix(h, rules_.workers_last_mask ^ 0xc2b2ae35u);
    if (rules_.charge_paused_mask) h = mix(h, rules_.charge_paused_mask ^ 0x9e3779b9u);
    if (!map_.script_revealers.empty()) {
        h = mix(h, uint32_t(map_.script_revealers.size()));
        for (const ScriptRevealer& r : map_.script_revealers) {
            h = mix(h, uint32_t(r.player));
            h = mix(h, uint32_t((r.enabled ? 1u : 0u) | (r.removed ? 2u : 0u)));
        }
    }
    if (!rules_.unit_disallowed.empty()) {
        std::vector<std::string> keys(rules_.unit_disallowed.begin(), rules_.unit_disallowed.end());
        std::sort(keys.begin(), keys.end());
        for (const std::string& k : keys) {
            for (char ch : k) h = mix(h, uint32_t(static_cast<unsigned char>(ch)));
            h = mix(h, 0x7cu);
        }
    }
    mark(kHashSectionScript, kNoTarget);
    for (const Carrier& c : production_.carriers) {
        h = mix(h, c.carrier);
        h = mix(h, uint32_t(c.count));
        h = mix(h, uint32_t(c.count_max));
        h = mix(h, uint32_t(c.build_timer.raw()));
        h = mix(h, uint32_t(c.queued));
        for (uint32_t id : c.wing) h = mix(h, id);
    }
    for (const Nova& n : production_.novas) {
        if (!n.active) continue;
        h = mix(h, uint32_t(n.x.raw()));
        h = mix(h, uint32_t(n.y.raw()));
        h = mix(h, uint32_t(n.remaining.raw()));
        h = mix(h, uint32_t(n.damage.raw()));
        h = mix(h, uint32_t(n.owner));
    }
    mark(kHashSectionCarriers, kNoTarget);
    if (!production_.researched.empty()) {
        std::vector<int32_t> players;
        players.reserve(production_.researched.size());
        for (const auto& kv : production_.researched) players.push_back(kv.first);
        std::sort(players.begin(), players.end());
        for (int32_t p : players) {
            h = mix(h, 0xE5EAu);
            h = mix(h, uint32_t(p));
            for (const std::string& id : production_.researched.at(p)) h = mix(h, type_identity(id));
        }
    }
    for (const PendingResearch& p : production_.research_pending) {
        h = mix(h, 0xE5EBu);
        h = mix(h, uint32_t(p.player));
        h = mix(h, type_identity(p.id));
        h = mix(h, uint32_t(p.timer.raw()));
    }
    mark(kHashSectionResearch, kNoTarget);
    auto mix_order_queue = [&](uint64_t& to, const Order& o) {
        if (o.walk_in) to = mix(to, 0x3A1Cu);
        if (o.pay_due && (o.pay.charge_use != 0 || o.pay.wait))
            to = mix(to, 0xC4A6u ^ (uint32_t(o.pay.charge_use) << 1) ^ (o.pay.wait ? 1u : 0u));
        if (o.type == OrderType::Deferred && o.ability < deferred_cmds_.size())
            for (char ch : deferred_cmds_[o.ability]) to = mix(to, uint32_t(static_cast<unsigned char>(ch)));
    };
    for (const Unit& u : units_) {
        h = mix(h, u.id);
        h = mix(h, uint32_t(u.player));
        h = mix(h, uint32_t(u.x.raw()));
        h = mix(h, uint32_t(u.y.raw()));
        h = mix(h, uint32_t(u.push_release));
        h = mix(h, uint32_t(u.has_anchor));
        h = mix(h, uint32_t(u.anchor_x.raw()));
        h = mix(h, uint32_t(u.anchor_y.raw()));
        h = mix(h, uint32_t(u.push_dir_x.raw()));
        h = mix(h, uint32_t(u.push_dir_y.raw()));
        h = mix(h, uint32_t(u.ever_ordered));
        if (u.fly_hdg_set) {
            h = mix(h, 0xF1D6u);
            h = mix(h, uint32_t(u.fly_hdg.raw()));
        }
        for (const Order& o : u.orders) {
            h = mix(h, uint32_t(o.type));
            h = mix(h, uint32_t(o.tx.raw()));
            h = mix(h, uint32_t(o.ty.raw()));
            h = mix(h, o.target);
            h = mix(h, o.ability);
            h = mix(h, uint32_t(o.px.raw()));
            h = mix(h, uint32_t(o.py.raw()));
            if (o.phase != 0) {
                h = mix(h, 0xFA5Eu ^ o.phase);
                h = mix(h, uint32_t(o.phase_left.raw()));
            }
            if (o.pay_due) {
                h = mix(h, 0xCA57u);
                h = mix(h, uint32_t(o.pay.energy.raw()));
                h = mix(h, uint32_t(o.pay.life.raw()));
                h = mix(h, uint32_t(o.pay.cooldown.raw()));
                h = mix(h, uint32_t(o.pay.charge));
            }
            if (!state_hash_wide_old()) mix_order_queue(h, o);
        }
        if (!u.after_build.empty() && !state_hash_wide_old()) {
            h = mix(h, 0xAF7Bu ^ uint32_t(u.after_build.size()));
            for (const Order& o : u.after_build) {
                h = mix(h, uint32_t(o.type));
                h = mix(h, uint32_t(o.tx.raw()));
                h = mix(h, uint32_t(o.ty.raw()));
                h = mix(h, o.target);
                h = mix(h, o.ability);
                h = mix(h, uint32_t(o.px.raw()));
                h = mix(h, uint32_t(o.py.raw()));
                mix_order_queue(h, o);
            }
        }
        if (u.orders_held && !state_hash_wide_old() && !queue_behind_land_old()) h = mix(h, 0x401Du);
        if (u.land_wait && !state_hash_wide_old()) {
            h = mix(h, 0x1A4Eu);
            h = mix(h, uint32_t(u.land_x.raw()));
            h = mix(h, uint32_t(u.land_y.raw()));
            if (u.land_addon != 0) h = mix(h, 0xADD0u + uint32_t(u.land_addon));
        }
        if (!u.catalog_id.empty()) h = mix(h, type_identity(u.catalog_id));
        if (u.type_id != 0) h = mix(h, uint32_t(u.type_id));
        if (u.addon != kAddonNone) h = mix(h, uint32_t(u.addon) ^ 0xADD0u);
        if (u.addon_body != kNoTarget) h = mix(h, u.addon_body ^ 0xADDB0D1Eu);
        if (u.addon_body_kind != 0) h = mix(h, u.addon_host ^ (uint32_t(u.addon_body_kind) << 28));
        if (u.has_rally) {
            h = mix(h, uint32_t(u.rally_x.raw()));
            h = mix(h, uint32_t(u.rally_y.raw()));
            for (const Order& leg : u.rally_path) h = mix(mix(mix(h, leg.target), uint32_t(leg.tx.raw())), uint32_t(leg.ty.raw()));
        }
        if (u.has_worker_rally) {
            h = mix(h, 0xA17Au ^ uint32_t(u.worker_rally_x.raw()));
            h = mix(h, uint32_t(u.worker_rally_y.raw()));
            for (const Order& leg : u.worker_rally_path) h = mix(mix(mix(h, leg.target), uint32_t(leg.tx.raw())), uint32_t(leg.ty.raw()));
        }
        if (u.air_expand) { h = mix(h, 0xA13Eu); h = mix(h, uint32_t(u.air_expand)); }
        h = mix(h, uint32_t(u.hp.raw()));
        h = mix(h, uint32_t(u.shields.raw()));
        h = mix(h, uint32_t(u.cooldown.raw()));
        if (u.split_fire) h = mix(h, uint32_t(u.wpn2_cooldown.raw()) ^ 0x5F17u);
        h = mix(h, u.target);
        h = mix(h, u.alive ? 1u : 0u);
        h = mix(h, u.flying ? 2u : 0u);
        if (u.lowered) h = mix(h, 0x10ED0u);
        if (u.land_pending) {
            h = mix(h, 0x1A4Du);
            h = mix(h, uint32_t(u.land_x.raw()));
            h = mix(h, uint32_t(u.land_y.raw()));
            h = mix(h, uint32_t(u.land_timer.raw()));
            if (u.land_addon != 0) h = mix(h, 0xADD0u + uint32_t(u.land_addon));
        }
        h = mix(h, uint32_t(u.resource_left));
        h = mix(h, uint32_t(u.carrying));
        h = mix(h, uint32_t(u.mine_cd.raw()));
        if (u.return_cd.raw() != 0) h = mix(h, uint32_t(u.return_cd.raw()));
        h = mix(h, u.gather_target);
        if (u.is_gas) h = mix(h, 0x6A5Eu);
        if (u.gathers_gas) h = mix(h, 0x6A5Fu);
        if (u.resource_kind != 0) h = mix(h, u.resource_kind ^ 0x6A60u);
        if (u.gathers_kind != 0) h = mix(h, u.gathers_kind ^ 0x6A61u);
        if (u.carry_kind != 0) h = mix(h, u.carry_kind ^ 0x6A62u);
        if (u.extract_from != kNoTarget) h = mix(h, u.extract_from ^ 0x6A630000u);
        if (u.supply_uses.raw() != 0) h = mix(h, uint32_t(u.supply_uses.raw()) ^ 0x50F1u);
        if (u.supply_provides.raw() != 0) h = mix(h, uint32_t(u.supply_provides.raw()) ^ 0x50F2u);
        h = mix(h, uint64_t(u.xp));
        h = mix(h, uint32_t(u.level));
        h = mix(h, uint32_t(u.hp_max.raw()));
        if (u.barrier_max.raw() > 0) {
            h = mix(h, uint32_t(u.barrier.raw()));
            h = mix(h, uint32_t(u.barrier_cd.raw()));
            if (u.barrier_t.raw() > 0) h = mix(h, uint32_t(u.barrier_t.raw()) ^ 0xBA11u);
        }
        if (u.buff_timer.raw() != 0) {
            h = mix(h, uint32_t(u.buff_timer.raw()));
            h = mix(h, uint32_t(u.buff_damage.raw()));
        }
        if (rules_.turn_limit) h = mix(h, uint32_t(u.facing.raw()));
        if (rules_.acceleration) h = mix(h, uint32_t(u.cur_speed.raw()));
        if (rules_.leash) {
            h = mix(h, uint32_t(u.guard_x.raw()));
            h = mix(h, uint32_t(u.guard_y.raw()));
            h = mix(h, u.guarding ? 1u : 0u);
            if (u.guard_set) h = mix(h, 2u);
        }
        if (u.chase.target != kNoTarget) h = mix(mix(h, u.chase.target), uint32_t(u.chase.since));
        if (u.chase.shunned != kNoTarget) h = mix(mix(h, u.chase.shunned), uint32_t(u.chase.until));
        if (u.reveal_timer.raw() > 0) {
            h = mix(h, uint32_t(u.reveal_timer.raw()));
            h = mix(h, uint32_t(u.reveal_to));
        }
        if (u.help_cd.raw() > 0) h = mix(h, uint32_t(u.help_cd.raw()));
        if (u.repair_life.raw() > 0) {
            h = mix(h, uint32_t(u.repair_life.raw()));
            h = mix(h, uint32_t(u.repair_paid_m));
            h = mix(h, uint32_t(u.repair_paid_g));
        }
        if (u.unload_ring >= 0) {
            h = mix(h, uint32_t(u.unload_ring));
            h = mix(h, uint32_t(u.unload_timer.raw()));
        }
        if (u.cast_prep.raw() > 0) {
            h = mix(h, uint32_t(u.cast_prep.raw()));
            h = mix(h, uint32_t(u.cast_prep_ability));
        }
        for (const Unit::DeferredCooldown& d : u.defer_cd) {
            h = mix(h, 0xDEFC0DEu);
            h = mix(h, uint32_t(d.slot));
            h = mix(h, uint32_t(d.duration.raw()));
        }
        if (u.windup_timer.raw() > 0) {
            h = mix(h, uint32_t(u.windup_timer.raw()));
            h = mix(h, u.windup_target);
            h = mix(h, uint32_t(u.windup_dmg.raw()));
            h = mix(h, u.windup_battr);
            h = mix(h, uint32_t(u.windup_bamt.raw()));
            h = mix(h, uint32_t(u.windup_ps.raw()));
            h = mix(h, uint32_t(u.windup_ar.raw()));
            h = mix(h, uint32_t(u.windup_hits));
        }
        if (u.backswing_timer.raw() > 0) h = mix(h, uint32_t(u.backswing_timer.raw()));
        if (rules_.turret_aim && u.turret_set) h = mix(h, uint32_t(u.turret_facing.raw()));
        for (const BehaviorInstance& b : u.behaviors)
            if (b.scan_bonus.raw() != 0) h = mix(h, uint32_t(b.scan_bonus.raw()));
        if (u.constructing) {
            h = mix(h, uint32_t(u.build_progress.raw()));
            h = mix(h, uint32_t(u.build_time.raw()));
            if (rules_.exact_build_progress) h = mix(h, uint32_t(u.build_elapsed.raw()));
            if (u.needs_builder) h = mix(h, u.builder);
        }
        if (u.construct_target != kNoTarget) h = mix(h, u.construct_target);
        if (u.addon_building != 0) {
            h = mix(h, uint32_t(u.addon_building));
            h = mix(h, uint32_t(u.addon_build_left.raw()));
        }
        if (u.flee_from != kNoTarget) h = mix(h, u.flee_from);
        if (u.energy_max.raw() != 0) h = mix(h, uint32_t(u.energy.raw()));
        for (const auto& cd : u.ability_cd) {
            h = mix(h, uint32_t(cd.first));
            h = mix(h, uint32_t(cd.second.raw()));
        }
        for (std::uint32_t t : u.abils_off) h = mix(h, t ^ 0x0FFAu);
        if (u.cloaked) h = mix(h, 0xC10Au);
        if (u.hold_fire) h = mix(h, 0x40F1u);
        if (u.channel_lock.raw() > 0) h = mix(h, uint32_t(u.channel_lock.raw()) ^ 0x6C0Cu);
        if (u.chrono_timer.raw() != 0) h = mix(h, uint32_t(u.chrono_timer.raw()));
        if (u.shields_max.raw() != 0) h = mix(h, uint32_t(u.shields_max.raw()));
        if (u.shield_regen_rate.raw() > 0 && u.shields_max.raw() > 0)
            h = mix(h, uint32_t(u.shield_since_hit.raw()));
        if (u.life_regen_delay.raw() > 0) h = mix(h, uint32_t(u.life_since_hit.raw()));
        if (u.stall_ticks != 0) h = mix(h, 0x7033u ^ (uint32_t(u.stall_ticks) << 16) ^ uint32_t(u.stall_dist.raw()));
        if (u.chain_ticks != 0) h = mix(h, 0x7034u ^ (uint32_t(u.chain_ticks) << 16) ^ uint32_t(u.chain_best.raw()));
        if (u.leg_ticks != 0) h = mix(h, 0x7035u ^ (uint32_t(u.leg_ticks) << 16) ^ uint32_t(u.leg_best.raw()));
        if (u.atk_speed_mult.raw() != Fixed::from_int(1).raw())
            h = mix(h, uint32_t(u.atk_speed_mult.raw()));
        if (u.damage_reduction.raw() != 0) h = mix(h, uint32_t(u.damage_reduction.raw()));
        if (u.armor.raw() != 0) { h = mix(h, 0xA401u); h = mix(h, uint32_t(u.armor.raw())); }
        if (u.shield_armor.raw() != 0) { h = mix(h, 0xA402u); h = mix(h, uint32_t(u.shield_armor.raw())); }
        if (u.speed.raw() != 0) { h = mix(h, 0xA403u); h = mix(h, uint32_t(u.speed.raw())); }
        if (u.wpn_damage.raw() != 0) { h = mix(h, 0xA404u); h = mix(h, uint32_t(u.wpn_damage.raw())); }
        if (u.wpn_range.raw() != 0) { h = mix(h, 0xA405u); h = mix(h, uint32_t(u.wpn_range.raw())); }
        if (u.wpn_period.raw() != 0) { h = mix(h, 0xA406u); h = mix(h, uint32_t(u.wpn_period.raw())); }
        if (u.wpn2_damage.raw() != 0) { h = mix(h, 0xA407u); h = mix(h, uint32_t(u.wpn2_damage.raw())); }
        if (u.wpn2_range.raw() != 0) { h = mix(h, 0xA408u); h = mix(h, uint32_t(u.wpn2_range.raw())); }
        if (u.wpn2_period.raw() != 0) { h = mix(h, 0xA409u); h = mix(h, uint32_t(u.wpn2_period.raw())); }
        if (u.energy_max.raw() != 0) { h = mix(h, 0xA40Au); h = mix(h, uint32_t(u.energy_max.raw())); }
        if (u.wpn_bonus_attr != 0) { h = mix(h, 0xA40Bu); h = mix(h, uint32_t(u.wpn_bonus_attr)); }
        if (u.wpn_bonus_amount.raw() != 0) { h = mix(h, 0xA40Cu); h = mix(h, uint32_t(u.wpn_bonus_amount.raw())); }
        if (u.dmg_fraction.raw() != Fixed::from_int(1).raw()) h = mix(h, uint32_t(u.dmg_fraction.raw()));
        if (u.kills != 0) h = mix(h, uint32_t(u.kills) ^ 0x4B11u);
        if (u.deals_no_damage) h = mix(h, 0x11A11Fu);
        if (u.dmg_clamp_max.raw() != 0) h = mix(h, uint32_t(u.dmg_clamp_max.raw()));
        if (u.dmg_minimum.raw() != 0) h = mix(h, uint32_t(u.dmg_minimum.raw()));
        if (u.aura_reduction.raw() != 0) h = mix(h, uint32_t(u.aura_reduction.raw()));
        if (u.needs_power) h = mix(h, u.powered ? 0x50E1u : 0x50E0u);
        if (u.burns_down && u.burn_timer.raw() > 0) h = mix(h, uint32_t(u.burn_timer.raw()));
        if (u.loaded) { h = mix(h, 0x10ADu); h = mix(h, u.transport_id); }
        if (u.burrowed) h = mix(h, 0xB020u);
        if (u.in_gas_structure) h = mix(h, 0x6A51u);
        if (u.burrowed_wpn_on) h = mix(h, 0xB021u);
        if (u.field_cloaked) h = mix(h, 0xC10Bu);
        if (u.time_life.raw() > 0) h = mix(h, uint32_t(u.time_life.raw()));
        if (u.phase_timer.raw() > 0) h = mix(h, uint32_t(u.phase_timer.raw()) ^ 0xADE7u);
        if (u.build_charges >= 0)
            h = mix(h, (uint32_t(u.build_charges) << 24) ^ uint32_t(u.build_cd.raw()) ^ 0xC4A6u);
        if (u.salvage_timer.raw() > 0) {
            h = mix(h, uint32_t(u.salvage_timer.raw()) ^ 0x5A17u);
            h = mix(h, uint32_t(u.salvage_minerals));
            h = mix(h, uint32_t(u.salvage_gas));
        }
        if (u.burrow_timer.raw() > 0) {
            h = mix(h, uint32_t(u.burrow_timer.raw()) ^ 0xB0E0u);
            h = mix(h, uint32_t(u.burrow_flag_in.raw()));
            h = mix(h, u.burrow_to ? 1u : 0u);
        }
        if (u.depot_timer.raw() > 0) {
            h = mix(h, uint32_t(u.depot_timer.raw()) ^ 0xD0E0u);
            h = mix(h, uint32_t(u.depot_flag_in.raw()));
            if (u.depot_queued) h = mix(h, 0xD0E1u ^ (uint32_t(u.depot_queued_to) << 1) ^ uint32_t(u.depot_queued_total.raw()));
            h = mix(h, u.depot_to ? 1u : 0u);
        }
        if (u.morph_proto >= 0) {
            h = mix(h, uint32_t(u.morph_timer.raw()));
            h = mix(h, uint32_t(u.morph_proto));
            h = mix(h, uint32_t(u.morph_heal_life_frac.raw()));
            h = mix(h, uint32_t(u.morph_heal_shield_frac.raw()));
            if (u.morph_pair) h = mix(h, 0x9A17u);
            if (u.morph_delay.raw() > 0) h = mix(h, uint32_t(u.morph_delay.raw()) ^ 0xDE1Au);
            for (uint32_t t : u.morph_beh_off) h = mix(h, t ^ 0xB0FFu);
            for (const MorphStep& s : u.morph_steps) {
                h = mix(h, uint32_t(s.at.raw()));
                h = mix(h, uint32_t(s.proto));
                h = mix(h, uint32_t(s.type) | (uint32_t(s.vitals) << 1));
            }
        }
        if (u.zone_radius.raw() > 0) {
            h = mix(h, uint32_t(u.zone_x.raw()));
            h = mix(h, uint32_t(u.zone_y.raw()));
            h = mix(h, uint32_t(u.zone_radius.raw()) ^ 0x71B3u);
        }
        if (u.spawner_proto >= 0) {
            h = mix(h, uint32_t(u.spawner_timer.raw()));
            h = mix(h, uint32_t(u.spawner_cap));
        }
        if (u.spawn_parent != kNoTarget) {
            h = mix(h, u.spawn_parent);
            if (u.larva_injected) h = mix(h, 0x1A79Au);
        }
        if (u.inject_proto >= 0) {
            h = mix(h, uint32_t(u.inject_timer.raw()));
            h = mix(h, uint32_t(u.inject_count));
            if (u.inject_stack > 0) h = mix(h, uint32_t(u.inject_stack) ^ 0x1B5Cu);
        }
        if (u.warp_cd.raw() > 0) h = mix(h, uint32_t(u.warp_cd.raw()));
        for (const BehaviorInstance& b : u.behaviors) {
            if (b.innate) continue;
            h = mix(h, b.kind);
            h = mix(h, uint32_t(b.timer.raw()));
            if (b.permanent) h = mix(h, b.src);
            h = mix(h, uint32_t(b.speed_mult.raw()));
            h = mix(h, uint32_t((b.root ? 1u : 0u) | (b.stun ? 2u : 0u) | (b.lift ? 4u : 0u)));
        }
        mark(kHashSectionUnit, u.id);
    }
    for (const Player& p : players_) {
        h = mix(h, uint32_t(p.minerals));
        h = mix(h, uint32_t(p.gas));
        if (p.team != -1) h = mix(h, uint32_t(p.team));
    }
    mark(kHashSectionPlayers, kNoTarget);
    for (const Pending& pd : production_.pending) {
        h = mix(h, pd.producer);
        h = mix(h, uint32_t(pd.timer.raw()));
        if (!pd.proto.catalog_id.empty()) h = mix(h, type_identity(pd.proto.catalog_id));
        if (pd.proto.type_id != 0) h = mix(h, uint32_t(pd.proto.type_id));
        if (pd.effect != kNoEffect) h = mix(h, 0x7d20u);
        if (pd.at_rally) h = mix(h, 0x7a11u);
        if (pd.count != 1) h = mix(h, uint32_t(pd.count));
        if (pd.has_pos) {
            h = mix(h, uint32_t(pd.px.raw()));
            h = mix(h, uint32_t(pd.py.raw()));
        }
    }
    for (const WorkerBuild& wb : production_.worker_builds) {
        h = mix(h, wb.builder);
        h = mix(h, uint32_t(wb.x.raw()));
        h = mix(h, uint32_t(wb.y.raw()));
        if (!wb.proto.catalog_id.empty()) h = mix(h, type_identity(wb.proto.catalog_id));
        if (wb.proto.type_id != 0) h = mix(h, uint32_t(wb.proto.type_id));
        h = mix(h, uint32_t(wb.build_time.raw()));
        h = mix(h, uint32_t(wb.arrive.raw()));
        if (wb.verb != BuildVerb::Committed) h = mix(h, uint32_t(wb.verb) ^ 0xB1DEu);
    }
    mark(kHashSectionProduction, kNoTarget);
    for (const PersistentInstance& p : effect_state_.persistents) {
        h = mix(h, uint32_t(p.x.raw()));
        h = mix(h, uint32_t(p.y.raw()));
        h = mix(h, uint32_t(p.timer.raw()));
        h = mix(h, uint32_t(p.count));
    }
    for (const HealerInstance& hb : effect_state_.healers) {
        h = mix(h, hb.caster);
        h = mix(h, hb.target);
        if (hb.vital != HealVital::Life) h = mix(h, uint32_t(hb.vital));
    }
    mark(kHashSectionPersistents, kNoTarget);
    for (const Restock& r : production_.restocks) {
        h = mix(h, r.unit ^ 0x5e70u);
        h = mix(h, r.ability);
        h = mix(h, uint32_t(r.timer.raw()));
    }
    for (const PendingHit& p : combat_.pending_hits) {
        h = mix(h, p.attacker);
        h = mix(h, p.target);
        h = mix(h, uint32_t(p.px.raw()));
        h = mix(h, uint32_t(p.py.raw()));
        h = mix(h, uint32_t(p.speed.raw()));
        h = mix(h, uint32_t(p.dmg.raw()));
        h = mix(h, p.battr);
        h = mix(h, uint32_t(p.bamt.raw()));
        h = mix(h, uint32_t(p.life.raw()));
        h = mix(h, uint32_t(p.ar.raw()));
        h = mix(h, uint32_t(p.hits));
        if (rules_.accelerating_movers) {
            h = mix(h, uint32_t(p.accel.raw()));
            h = mix(h, uint32_t(p.vmax.raw()));
        }
        if (p.pre.raw() > 0) h = mix(h, uint32_t(p.pre.raw()));
    }
    mark(kHashSectionShots, kNoTarget);
    if (!state_hash_wide_old()) {
        for (const TurretAim& a : combat_.turret_aims) {
            h = mix(h, 0x7A12u);
            h = mix(h, a.unit);
            h = mix(h, a.target);
            h = mix(h, uint32_t(a.complete) ^ (a.done ? 0x80000000u : 0u));
        }
        for (const PendingEffect& e : combat_.pending_effects) {
            h = mix(h, 0xEFF0u);
            h = mix(h, e.id);
            h = mix(h, uint32_t(e.remaining.raw()));
            h = mix(h, uint32_t(e.impact));
            h = mix(h, uint32_t(e.interrupt));
            h = mix(h, e.carry);
            h = mix(h, uint32_t((e.hold ? 1u : 0u) | (e.home ? 2u : 0u)));
        }
        for (const PendingStrike& s : combat_.pending_strikes) {
            h = mix(h, 0x57A1u);
            h = mix(h, s.attacker);
            h = mix(h, s.target);
            h = mix(h, uint32_t(s.wait.raw()));
            h = mix(h, uint32_t(s.dmg.raw()));
            h = mix(h, uint32_t(s.hits));
        }
        for (const std::vector<PendingSpawn>* list : {&effect_state_.pending_spawns, &effect_state_.delayed_spawns})
            for (const PendingSpawn& s : *list) {
                h = mix(h, 0x5BA7u);
                h = mix(h, uint32_t(s.proto));
                h = mix(h, uint32_t(s.count));
                h = mix(h, uint32_t(s.x.raw()));
                h = mix(h, uint32_t(s.y.raw()));
                h = mix(h, uint32_t(s.owner));
                h = mix(h, uint32_t(s.delay.raw()));
            }
        if (combat_.next_missile_id != 0) h = mix(h, combat_.next_missile_id ^ 0x3155u);
        for (const Unit& u : units_)
            for (const BehaviorInstance& b : u.behaviors) {
                if (!b.disabled && b.fx_timer.raw() == 0 && b.dmg_timer.raw() == 0) continue;
                h = mix(h, u.id ^ 0xB4D0u);
                h = mix(h, uint32_t(b.kind) | (b.disabled ? 0x10000u : 0u));
                h = mix(h, uint32_t(b.fx_timer.raw()));
                h = mix(h, uint32_t(b.dmg_timer.raw()));
            }
        h = state_hash_state(h);
    }
    mark(kHashSectionPendingWork, kNoTarget);
    h = mix(h, creep_.checksum());
    mark(kHashSectionCreep, kNoTarget);
    return h;
}

}
