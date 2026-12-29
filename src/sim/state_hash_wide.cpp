#include "omc/sim/world.hpp"

namespace omc::sim {

namespace {

struct WideHash {
    std::uint64_t h;
    std::uint32_t at = 0;

    void mix(std::uint64_t v) { h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2); }
    void put(std::int64_t v, std::int64_t usual = 0) {
        ++at;
        if (v == usual) return;
        mix(at);
        mix(std::uint64_t(v));
    }
    void put(Fixed v, Fixed usual = Fixed()) { put(std::int64_t(v.raw()), std::int64_t(usual.raw())); }
    void begin(std::uint32_t section) { at = section << 16; }
    void item(std::uint32_t section, std::uint64_t key) {
        begin(section);
        mix(at);
        mix(key);
    }

    void frame(const EffectFrame& f) {
        put(f.tag);
        put(f.unit, kNoTarget);
        put(f.x);
        put(f.y);
        put(f.caster, kNoTarget);
    }
    void context(const EffectContext& c) {
        put(c.source, kNoTarget);
        put(c.target, kNoTarget);
        put(c.holder, kNoTarget);
        for (const EffectFrame& f : c.frames) frame(f);
        put(c.sx);
        put(c.sy);
        put(c.tx);
        put(c.ty);
        put(c.origin, -1);
        put(c.range);
        put(c.has_weapon);
        put(c.wpn_amount);
        put(c.wpn_bonus_attr);
        put(c.wpn_bonus_amount);
        put(c.wpn_armor_reduction, Fixed::from_int(1));
        put(c.recall_index, -1);
        put(c.cast_x);
        put(c.cast_y);
        put(c.has_cast_point);
        put(c.missile);
        put(c.marker);
        put(c.virtual_unit);
        put(c.period_index);
    }
    void order_flags(const Order& o) {
        put((o.exact_arrival ? 1 : 0) | (o.on_point ? 2 : 0) | (o.lone ? 4 : 0) | (o.contact ? 8 : 0) | (o.walk_in ? 16 : 0) |
            (o.evict ? 32 : 0) | (o.approach_braked ? 64 : 0) | (o.pay.wait ? 128 : 0));
        put(o.pay.charge_use);
    }
    void order(const Order& o) {
        put(int(o.type), int(OrderType::Idle));
        put(o.tx);
        put(o.ty);
        put(o.target, kNoTarget);
        put(o.ability, kNoAbility);
        put(o.px);
        put(o.py);
        put(o.phase);
        put(o.phase_left);
        put(o.pay_due);
        put(o.pay.energy);
        put(o.pay.life);
        put(o.pay.cooldown);
        put(o.pay.charge, -1);
        order_flags(o);
    }
    void behavior(const BehaviorInstance& b) {
        const Fixed one = Fixed::from_int(1);
        put(b.kind);
        put(b.src);
        put(b.caster, kNoTarget);
        put(b.timer);
        put(b.born, -1);
        put(b.stamped, -1);
        put(b.permanent);
        put(b.innate);
        put(b.disabled);
        put(b.stripped);
        put(b.speed_mult, one);
        put(b.accel_mult, one);
        put(b.atk_speed_mult, one);
        put(b.innate_atk_speed, one);
        put(b.food);
        put(b.life_max);
        put(b.innate_food);
        put(b.innate_life);
        put(b.ctrl_orig_owner, -2);
        put(b.ctrl_caster, kNoTarget);
        put(b.fx_caster, kNoTarget);
        put(b.fx_origin, -1);
        put(b.fx_px);
        put(b.fx_py);
        put(b.fx_has_point);
        put(b.fx_frame_tag);
        for (const EffectFrame& f : b.rv_frames) frame(f);
        put(b.rate_mult, one);
    }
};

}

std::uint64_t World::state_hash_state(std::uint64_t h) const {
    WideHash w{h};
    const Fixed one = Fixed::from_int(1);

    w.begin(1);
    if (stance_any_)
        for (const Stance s : stance_) w.put(int(s));
    w.begin(2);
    w.put(effect_state_.marker_seq);
    w.put(last_progress_tick_);
    for (const ScanSweep::Scan& s : map_.scan_sweep.all()) {
        w.item(3, std::uint32_t(s.player));
        w.put(s.x);
        w.put(s.y);
        w.put(s.radius);
        w.put(s.remaining);
        w.put(s.detect);
        w.put(s.follow, kNoTarget);
    }
    for (const DeathReveal::Reveal& r : map_.death_reveal.all()) {
        w.item(4, std::uint32_t(r.player));
        w.put(r.x);
        w.put(r.y);
        w.put(r.radius);
        w.put(r.remaining);
    }
    for (std::size_t i = 0; i < players_.size(); ++i) {
        w.begin(5);
        w.at += std::uint32_t(i) << 4;
        w.put(players_[i].last_combat_tick);
        w.put(players_[i].defeated);
    }
    w.begin(6);
    for (const Fixed c : supply_ceiling_) w.put(c, Fixed::from_int(200));
    for (const auto& [key, m] : effect_state_.behavior_upgrade_mods) {
        w.item(7, (std::uint64_t(std::uint32_t(key.first)) << 32) | key.second);
        w.put(m.move_speed_mult);
        w.put(m.accel_mult);
    }
    for (const Watchtower& t : map_.watchtowers) {
        w.item(8, t.tower_id);
        w.put(t.owner, -1);
    }
    for (const Destructible& d : map_.destructibles) {
        w.item(9, d.id);
        w.put(d.cleared);
    }
    for (std::size_t i = 0; i < map_.conjoined.size(); ++i) {
        w.item(10, i);
        w.put(map_.conjoined[i].collapsed);
    }

    for (std::size_t i = 0; i < combat_.knockbacks.size(); ++i) {
        w.item(11, i);
        w.put(combat_.knockbacks[i].dx);
        w.put(combat_.knockbacks[i].dy);
        w.put(combat_.knockbacks[i].speed);
    }
    for (std::size_t i = 0; i < combat_.force_fields.size(); ++i) {
        w.item(12, i);
        w.put(combat_.force_fields[i].radius);
        w.put(combat_.force_fields[i].unit_tag);
    }
    for (std::size_t i = 0; i < effect_state_.charge_pools.size(); ++i) {
        w.item(13, i);
        w.put(effect_state_.charge_pools[i].max);
        w.put(effect_state_.charge_pools[i].use_ticks);
    }
    for (const Carrier& c : production_.carriers) {
        w.item(14, c.carrier);
        w.put(c.launch_idx);
        w.put(c.launch_timer);
        w.put(c.auto_build);
    }
    for (std::size_t i = 0; i < production_.novas.size(); ++i) {
        const Nova& n = production_.novas[i];
        if (!n.active) continue;
        w.item(15, i);
        w.put(n.tx);
        w.put(n.ty);
        w.put(n.speed);
        w.put(n.radius);
        w.put(n.shield_bonus);
        w.put(n.duration);
        w.put(n.caster, kNoTarget);
    }
    for (const PendingResearch& p : production_.research_pending) {
        w.item(16, p.producer);
        w.put(p.minerals);
        w.put(p.gas);
    }
    for (const Pending& p : production_.pending) {
        w.item(17, p.producer);
        w.put(p.proto.player);
        w.put(p.mineral_cost);
        w.put(p.gas_cost);
        w.put(p.consumed_larva, kNoTarget);
        w.put(p.rally_from, kNoTarget);
        w.put(p.egg, kNoTarget);
    }
    for (const WorkerBuild& b : production_.worker_builds) {
        w.item(18, b.builder);
        w.put(b.proto.player);
        w.put(b.mineral_cost);
        w.put(b.gas_cost);
    }

    for (std::size_t i = 0; i < effect_state_.persistents.size(); ++i) {
        const PersistentInstance& p = effect_state_.persistents[i];
        w.item(19, i);
        w.put(p.radius);
        w.put(p.period);
        w.put(p.amount);
        w.put(p.owner, -1);
        w.put(p.allies);
        w.put(p.affiliation);
        w.put(p.excludes_structure);
        w.put(p.follow, kNoTarget);
        w.put(p.face_x, one);
        w.put(p.face_y);
        w.put(p.applied);
        w.put(p.periodic, kNoEffect);
        w.put(p.expire, kNoEffect);
        w.put(p.final_effect, kNoEffect);
        w.put(p.initial_deferred, kNoEffect);
        w.put(p.src);
        w.put(p.expire_delay);
        w.put(p.expire_done);
        w.put(p.source, kNoTarget);
        w.put(p.target, kNoTarget);
        w.put(p.missile);
        w.put(p.channeled);
        w.put(p.marker);
        w.put(p.radius_bonus);
        w.put(p.first_index, -1);
        for (const EffectFrame& f : p.frames) w.frame(f);
        w.behavior(p.on_hit);
    }
    for (std::size_t i = 0; i < effect_state_.healers.size(); ++i) {
        w.item(20, i);
        w.put(effect_state_.healers[i].heal_rate);
        w.put(effect_state_.healers[i].drain_factor);
        w.put(effect_state_.healers[i].range);
    }
    for (std::size_t i = 0; i < combat_.pending_hits.size(); ++i) {
        w.item(21, i);
        w.put(combat_.pending_hits[i].slot);
        w.put(combat_.pending_hits[i].born);
        w.put(combat_.pending_hits[i].launch_x);
        w.put(combat_.pending_hits[i].launch_y);
    }
    for (const TurretAim& a : combat_.turret_aims) {
        w.item(22, a.unit);
        w.context(a.ctx);
    }
    for (const PendingEffect& e : combat_.pending_effects) {
        w.item(23, e.id);
        w.put(e.lx);
        w.put(e.ly);
        w.put(e.flight);
        w.put(e.born);
        w.context(e.ctx);
    }
    for (const PendingStrike& s : combat_.pending_strikes) {
        w.item(24, s.attacker);
        w.put(s.bamt);
        w.put(s.ar, one);
        w.put(s.battr);
        w.put(s.slot);
    }
    for (const std::vector<PendingSpawn>* list : {&effect_state_.pending_spawns, &effect_state_.delayed_spawns})
        for (std::size_t i = 0; i < list->size(); ++i) {
            const PendingSpawn& s = (*list)[i];
            w.item(25, i);
            w.put(s.parent, kNoTarget);
            w.put(s.injected);
            w.put(s.range);
            w.put(s.phase_link, kNoTarget);
            w.put(s.move_x);
            w.put(s.move_y);
            w.put(s.gather_node, kNoTarget);
            w.put(s.depot, kNoTarget);
            w.put(s.exact_point);
            w.put(s.fx, kNoEffect);
            w.put(s.fx_source, kNoTarget);
            w.put(s.cast_x);
            w.put(s.cast_y);
            w.put(s.has_cast_point);
            w.frame(s.frame0);
            w.frame(s.frame1);
            w.put(s.face_source);
            w.put(s.facing);
        }
    for (const BehaviorFx& f : effect_state_.behavior_fx) {
        w.item(26, f.holder);
        w.put(f.ref, kNoEffect);
        w.put(f.caster, kNoTarget);
        w.put(f.origin, -1);
        w.put(f.px);
        w.put(f.py);
        w.put(f.has_point);
        w.put(f.frame_tag);
        w.put(f.holder_dead);
        w.frame(f.f0);
        w.frame(f.f1);
    }

    for (const Unit& u : units_) {
        w.item(32, u.id);
        w.put(u.commandable, true);
        w.put(u.hidden);
        w.put(u.script_paused);
        w.put(u.mimic_player, -1);
        w.put(u.vision_player, -1);
        w.put(u.death_code);
        w.put(u.death_finals_fired);
        w.put(u.upgrades_folded);
        w.put(u.cargo_at_death);
        w.put(u.life_last_hp);
        w.put(u.shield_last_total);
        w.put(u.cd_carry);
        w.put(u.chrono_mult, Fixed::from_ratio(3, 2));
        w.put(u.channel_target, kNoTarget);
        w.put(u.toggle_wpn_on);

        w.put(u.windup_total);
        w.put(u.windup_slot);
        w.put(u.windup_bs);
        w.put(u.windup_reach);
        w.put(u.phase_shade, kNoTarget);
        w.put(u.phase_caster_tag);
        w.put(u.phase_cancel_tag);
        w.put(u.morph_total);
        w.put(u.morph_finish_beh);
        w.put(u.morph_keep_orders);
        w.put(u.morph_staged);
        w.put(u.morph_delay_loops);
        w.put(u.burrow_total);
        w.put(u.depot_queued_flag);
        w.put(u.lift_lock);
        w.put(u.lift_rise_delay);
        w.put(u.lift_rise);
        w.put(u.lift_t);
        w.put(u.lift_h);
        w.put(u.lift_up);
        w.put(u.lift_down);
        w.put(u.lift_ramp);
        w.put(u.lift_hold_t);
        w.put(u.lift_held);
        w.put(u.land_early);
        w.put(u.land_addon_time);
        w.put(u.land_addon_minerals);
        w.put(u.land_addon_gas);
        w.put(u.relocate_addon);
        w.put(u.relocate_x);
        w.put(u.relocate_y);
        w.put(u.relocate_time);
        w.put(u.relocate_minerals);
        w.put(u.relocate_gas);

        w.put(u.spawner_hard_cap);
        w.put(u.spawner_period);
        w.put(u.spawn_slot, -1);
        w.put(u.inject_stack_count);
        w.put(u.inject_stack_period);
        w.put(u.creep_gen_on);
        w.put(u.toggle_creep_wait);
        w.put(u.toggle_creep_radius);
        w.put(u.creep_source_idx, -1);
        w.put(u.build_hp0);
        w.put(u.build_sh0);
        w.put(u.build_hp_acc);
        w.put(u.build_sh_acc);
        w.put(u.build_sh_grows);
        w.put(u.warp_forming);
        w.put(u.fidget_timer);
        w.put(u.fidget_x);
        w.put(u.fidget_y);
        w.put(u.fidget_site, kNoTarget);
        w.put(u.fidget_going);
        w.put(u.offcreep_timer);
        w.put(u.wander_timer);
        w.put(u.wander_ox);
        w.put(u.wander_oy);
        w.put(u.wander_home_set);

        w.put(u.carry_source, kNoTarget);
        w.put(u.carry_amount, 5);
        w.put(u.carry_override);
        w.put(u.home_depot, kNoTarget);
        w.put(u.gather_stall_ticks);
        w.put(u.wall_replanned);
        w.put(u.block_ticks);
        w.put(u.train_slots);
        w.put(u.last_target_pending);
        w.put(u.has_last_target);
        w.order(u.last_target_order);
        w.put(u.idle_seen, -2);
        w.put(u.air_onset_tick);
        w.put(u.prev_moved);
        w.put(u.stop_slide);
        w.put(u.from_rest);
        w.put(u.turret_set);
        w.put(u.arrived);
        w.put(u.arrive_x);
        w.put(u.arrive_y);
        w.put(u.lone_best);
        w.put(u.lone_ticks);
        w.put(u.stall_gx);
        w.put(u.stall_gy);
        w.put(std::int64_t(u.path_next));
        w.put(u.path_gx, INT32_MIN);
        w.put(u.path_gy, INT32_MIN);
        w.put(u.path_partial);
        w.put(u.lift_raised);

        for (const Unit::DeferredCooldown& d : u.defer_cd) w.item(33, std::uint32_t(d.wait));
        for (const std::uint32_t m : u.markers) w.item(34, m);
        for (const auto& t : u.tracked_units) w.item(35, (std::uint64_t(t.first) << 32) | t.second);
        for (const Waypoint& p : u.path) w.item(36, (std::uint64_t(std::uint32_t(p.x.raw())) << 32) | std::uint32_t(p.y.raw()));
        for (std::size_t i = 0; i < u.orders.size(); ++i) {
            w.begin(37);
            w.at += std::uint32_t(i) << 4;
            w.order_flags(u.orders[i]);
        }
        for (std::size_t i = 0; i < u.after_build.size(); ++i) {
            w.item(38, i);
            w.order(u.after_build[i]);
        }
        for (std::size_t i = 0; i < u.behaviors.size(); ++i) {
            w.item(39, i);
            w.behavior(u.behaviors[i]);
        }
    }
    return w.h;
}

}
