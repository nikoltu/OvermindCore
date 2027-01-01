#pragma once

#include <array>
#include <cstddef>
#include <type_traits>
#include <utility>
#include <vector>

#include "omc/core/env_once.hpp"
#include "omc/sim/state_bytes.hpp"
#include "omc/sim/state_io.hpp"
#include "omc/sim/world.hpp"

namespace omc::sim {

struct AnyField {
    template <class T>
    operator T() const;
};

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-braces"
template <class T, class B, std::size_t... I>
auto takes_fields(std::index_sequence<I...>) -> decltype(T{std::declval<B>(), (void(I), AnyField{})...}, std::true_type{});
#pragma GCC diagnostic pop
template <class T, class B>
std::false_type takes_fields(...);
template <class T, class B, std::size_t N>
inline constexpr bool kTakesFields = decltype(takes_fields<T, B>(std::make_index_sequence<N>{}))::value;

template <class From, class To>
using LikeConst = std::conditional_t<std::is_const_v<From>, const To, To>;

#define OMC_STATE_FIELDS(...) \
    auto& [__VA_ARGS__] = v;  \
    all(io, __VA_ARGS__);

struct StateBytes::Fields {
    struct FieldBytes {
        std::vector<std::vector<std::uint8_t>> fields;
        template <class T>
        void value(const T& v) {
            StateOut<Fields> out;
            out.value(v);
            fields.push_back(std::move(out.bytes));
        }
    };

    template <class IO>
    struct FieldPicker {
        IO& in;
        std::uint64_t next = 0, at = 0;
        template <class T>
        void value(T& v) {
            if (++at != next) return;
            in.value(v);
            next = in.number();
        }
    };

    template <class IO, class... T>
    static void all(IO& io, T&... v) {
        const int order[] = {(io.value(v), 0)...};
        (void)order;
    }

    template <class... T>
    static void kept(const T&...) {}

    template <class... F>
    static constexpr std::size_t places() {
        const std::size_t each_one[] = {(std::is_array_v<F> ? std::extent_v<F> : 1)...};
        std::size_t n = 0;
        for (const std::size_t k : each_one) n += k;
        return n;
    }

    template <class T, class B, class IO, class... F>
    static void after_base(IO& io, F&... v) {
        constexpr std::size_t kFields = places<F...>();
        static_assert(kTakesFields<T, B, kFields> && !kTakesFields<T, B, kFields + 1>, "a member is not in this list");
        all(io, v...);
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Unit::Mark*) {
        OMC_STATE_FIELDS(cast, until, link)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Unit::WeaponMover*) {
        OMC_STATE_FIELDS(range_lte, speed, accel, max_speed, pre)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const VitalGate*) {
        OMC_STATE_FIELDS(vital, cmp, value, fraction, on_caster)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const ValidatorOp*) {
        OMC_STATE_FIELDS(kind, on_source, area_radius, area_count, area_cmp, area_extend, loc_source, exc_worker, exc_constructing, negate,
            on_caster, kids, vital, req_attr, exc_attr, req_plane, exc_plane, exc_rel, exc_invulnerable, unit_type, behavior, order_mask, find,
            cmp, range, loc_a_target, loc_b_target, requirement, count_value, field, value, abil_tag, want_fly, frame_tag, exc_dead, exc_stunned,
            exc_hidden, exc_warping, req_cloaked, req_buried, req_visible, req_constructing, conjoined, loc_which, other_which, player_target,
            order_target_which, point_kid, unit_kid, marker_count, marker_link, owner_need)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const FreeShot*) {
        OMC_STATE_FIELDS(timer, total, damage, bonus, armor, speed, reach, backswing, target, attr, hits, slot)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const CastCost*) {
        OMC_STATE_FIELDS(energy, life, cooldown, charge, charge_use, wait)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Order*) {
        OMC_STATE_FIELDS(type, tx, ty, target, ability, px, py, exact_arrival, on_point, lone, contact, walk_in, evict, pay_due, approach_braked,
            insists, called, pay, phase, phase_left)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Chase*) {
        OMC_STATE_FIELDS(target, shunned, from_x, from_y, seen_x, seen_y, since, until, walled)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const MorphStep*) {
        OMC_STATE_FIELDS(at, proto, type, vitals)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const BehaviorExtras*) {
        OMC_STATE_FIELDS(life_regen, sight_cap, speed_floor, time_scale, shields_max, sight_bonus, energy_cost, regen_life, regen_shields,
            regen_energy, queue_rate, progress_rate, detected)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const EffectFrame*) {
        OMC_STATE_FIELDS(tag, unit, x, y, caster)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const BehaviorInstance*) {
        all(io, static_cast<LikeConst<V, BehaviorExtras>&>(v));
        after_base<BehaviorInstance, BehaviorExtras>(io, v.kind, v.src, v.present_src, v.caster, v.timer, v.born, v.stamped, v.permanent,
            v.speed_mult, v.atk_speed_mult, v.root, v.stun, v.suppress_attack, v.invulnerable, v.uncommandable, v.untargetable, v.suppress_cloak,
            v.benign, v.passive, v.summoned, v.stasis, v.disable_abils, v.reveal, v.no_draw, v.disable_production, v.disable_spawner,
            v.disable_research, v.disable_morph, v.disable_transport, v.disabled_abils, v.weapon_range, v.speed_cap, v.disabled_weapons,
            v.decel_mult, v.accel_mult, v.speed_bonus, v.accel_bonus, v.decel_bonus, v.suppress_collision, v.suppress_passenger,
            v.remove_when_firing, v.life_armor_bonus, v.shield_armor_bonus, v.max_stack, v.max_stack_caster, v.refresh_stack, v.lift,
            v.dmg_per_tick, v.resp_amount, v.resp_fraction, v.resp_kinds, v.resp_min, v.resp_clamp_min, v.resp_clamp_max, v.dmg_period,
            v.dmg_timer, v.wpn_bonus_attr, v.wpn_bonus_amount, v.ctrl_orig_owner, v.ctrl_caster, v.fx_periodic, v.fx_final, v.fx_resp_handled,
            v.fx_expire, v.stripped, v.fx_px, v.fx_py, v.fx_has_point, v.rv_ops, v.rv_roots, v.dis_ops, v.dis_roots, v.update_disabled,
            v.disabled, v.no_detect, v.ranged_range, v.fx_frame_tag, v.fx_marker, v.fx_period, v.fx_timer, v.fx_caster, v.fx_origin, v.food, v.life_max,
            v.no_life_regen, v.no_shield_regen, v.no_energy_regen, v.scan_bonus, v.resp_fatal, v.resp_missed, v.resp_chance, v.queue_count,
            v.queue_size, v.rv_frames, v.innate, v.innate_full, v.innate_atk_speed, v.innate_food, v.innate_life, v.rate_mult, v.cloak,
            v.fx_death, v.death_off, v.off_constructing, v.checks_lost, v.switched_off, v.cargo_given);
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Unit::BurrowWeapon*) {
        OMC_STATE_FIELDS(damage, period, range, min_range, damage_point, projectile_speed, backswing, bonus_amount, acquire, fire_arc,
            random_delay_min, random_delay_max, hits, target_filter, bonus_attr, area, id, side_fx, whole_tree)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Unit::WeaponArea*) {
        OMC_STATE_FIELDS(splash_inner, splash_mid, splash_outer, no_splash_radius, splash_inner_frac, splash_mid_frac, splash_outer_frac,
            splash_affiliation, splash_planes, splash_excludes_structure, splash_offset_by_radius, splash_same_cliff, splash_line_count,
            splash_line_first, splash_line_step, splash_line_radius, splash_line_from_source, arc_radius, arc_cos, arc_frac, bounce_count,
            bounce_range, bounce_amount)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Unit::DeferredCooldown*) {
        OMC_STATE_FIELDS(slot, duration, wait)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Waypoint*) {
        OMC_STATE_FIELDS(x, y)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Unit*) {
        if constexpr (std::is_const_v<V>) {
            const bool dead = !v.alive && !OMC_ENV_ONCE("OMC_SAVE_DEAD_WHOLE_OLD");
            io.value(dead);
            if (!dead) return unit(io, v);
            FieldBytes now;
            unit(now, v);
            static const FieldBytes empty = [] {
                FieldBytes b;
                const Unit none;
                unit(b, none);
                return b;
            }();
            for (std::size_t k = 0; k < now.fields.size(); ++k) {
                if (now.fields[k] == empty.fields[k]) continue;
                io.number(k + 1);
                io.bytes.insert(io.bytes.end(), now.fields[k].begin(), now.fields[k].end());
            }
            io.number(0);
        } else {
            bool dead = false;
            io.value(dead);
            if (!dead) return unit(io, v);
            v = Unit{};
            FieldPicker<IO> picker{io, io.number()};
            unit(picker, v);
            if (picker.next != 0) io.fail();
        }
    }

    template <class IO, class V>
    static void unit(IO& io, V& v) {
        OMC_STATE_FIELDS(id, player, type_id, catalog_id, wpn_id, wpn2_id, burrow_catalog_id, markers, commandable, x, y, hp, hp_max, shields,
            armor, life_paid, shields_max, shields_added, shield_regen_rate, shield_regen_delay, shield_since_hit, shield_last_total,
            shield_armor, armor_level, wpn_damage, wpn_period, wpn_range, wpn_min_range, wpn_damage_point, wpn_fire_arc, wpn_armor_reduction,
            wpn_projectile_speed, wpn_movers, wpn_mover_count, wpn2_movers, wpn2_mover_count, wpn_backswing, wpn_random_delay_min,
            wpn_random_delay_max, wpn_hits, backswing_timer, wpn_bonus_attr, wpn_bonus_amount, wpn_effect, wpn_side_fx, wpn2_side_fx, wpn_strikes,
            wpn2_strikes, wpn_delay, wpn2_delay, wpn_whole_tree, wpn2_whole_tree, speed, radius, sep_radius, inner_radius, collide_flags,
            push_priority, allied_push_priority, sight, death_reveal_radius, minimap_radius, vision_height, fly_height, vision_player,
            speed_mult_creep, can_jump, jump_range, jump_dh_min, jump_dh_max, walks_cliffs, glides, crushes_ff, creep_radius, has_toggle_creep,
            creep_gen_on, toggle_creep_radius, toggle_creep_period, toggle_creep_delay, toggle_creep_wait, toggle_creep_ops, toggle_creep_roots,
            creep_source_idx, creep_grow_period, creep_cell_interval_x64, creep_birth_radius, creep_starts_grown, footprint_offsets,
            footprint_cut, footprint_inset, footprint_cuts4, requires_creep, dead_print_done, creep_check_offsets, near_resources_offsets,
            near_resources_check_offsets, nobuild_offsets, nospawn_offsets, mover_requires_creep, mover_avoids_nospawn, train_morphs_self,
            fog_visibility, requires_vespene, atk_speed_mult, damage_reduction, aura_dmg_reduction, aura_radius, aura_reduction, dmg_fraction,
            deals_no_damage, dmg_clamp_max, dmg_minimum, barrier, barrier_max, barrier_cd, barrier_cd_max, barrier_dur, barrier_t,
            barrier_beh_tag, cooldown, cd_carry, split_fire, wpn2_cooldown, wpn_switched, free_shot, target, alive, orders, supply_provides,
            supply_uses, resource_left, miners_max, yield_amount, harvest_time, carrying, carry_source, carry_amount, carry_override,
            saturation_exempt, mine_time_mult, is_gas, resource_raw, gathers_gas, resource_kind, resource_buff, gathers_kind, carry_kind,
            extract_from, in_gas_structure, build_verb, build_range_to_centre, is_worker, mine_time, acquire_radius, mine_cd, return_delay,
            return_cd, gather_stall_ticks, wall_replanned, block_ticks, gather_target, home_depot, train_slots, queue_size, queue_bonus_reactor,
            reactor_slots, addon, addon_slot_host, addon_dx, addon_dy, addon_body, addon_host, addon_body_kind, addon_building, addon_build_left,
            has_rally, rally_x, rally_y, rally_path, dual_rally, has_worker_rally, rally_exempt, worker_rally_x, worker_rally_y,
            worker_rally_path, rally_abil_tag, hold_fire, channel_lock, channel_target, fire_while_moving, fire_slowing, chrono_timer,
            chrono_mult, life_regen, life_regen_delay, life_since_hit, life_last_hp, time_life, time_life_max, burrow_regen, burns_down, burn_src,
            burn_timer, burn_period, burn_amount, flees_when_attacked, idle_hold, flee_from, phase_timer, phase_shade, phase_caster_tag,
            phase_cancel_tag, windup_timer, windup_total, windup_target, windup_dmg, windup_battr, windup_bamt, windup_slot, wpn_range_slop,
            wpn2_range_slop, wpn_tag, wpn2_tag, wpn_melee, wpn2_melee, death_finals_fired, windup_bs, windup_reach, windup_ps, windup_ar,
            windup_hits, crush_damage, crush_radius, buff_timer, buff_damage, morph_timer, morph_total, lift_lock, lift_rise_delay, lift_rise,
            lift_t, lift_h, lift_up, lift_down, lift_ramp, lift_hold_t, lift_held, lift_raised, morph_finish_beh, morph_proto, morph_keep_orders,
            burrow_timer, burrow_flag_in, burrow_total, burrow_to, depot_timer, depot_flag_in, depot_to, depot_queued, depot_queued_to,
            depot_queued_flag, depot_queued_total, salvage_timer, salvage_total, salvage_minerals, salvage_gas, spawner_proto, spawner_cap,
            spawner_hard_cap, spawner_period, spawner_timer, spawn_parent, spawn_slot, inject_timer, inject_proto, inject_count, inject_stack,
            inject_stack_count, inject_stack_period, larva_injected, warp_cd, cargo_space, cargo_count, load_range, board_ring, cargo_size, unload_period,
            unload_initial_delay, max_cargo_size, unload_timer, unload_ring, cargo_death, cargo_at_death, transport_id, cargo_ride, player_hold,
            repair_time, cost_minerals, cost_gas, repair_life, repair_paid_m, repair_paid_g, attack_relay, relay_range_bonus, power_radius,
            power_level, power_boost_level, power_boost_min, enabler_level, enabler_radius, power_reaches_higher, needs_power, powered,
            power_managed, morph_heal_life_frac, morph_heal_shield_frac, morph_pair, morph_staged, morph_steps, morph_delay, morph_delay_loops,
            upgrades_named, upgrades_owed, morph_beh_off, upgrades_folded, upgrades_held, whole_life, lowered_life, whole_shields, lowered_shields, script_values, zone_x, zone_y, zone_radius, constructing,
            armor_disabled_constructing, turn_before_move, town_alert, load_require_race, load_require_types, load_exclude_types,
            load_block_behaviors, race_index, build_charges, charge_augment, charge_range, charge_min, charge_speed_mult, charge_duration,
            charge_cd, charge_requirement, offcreep_amount, offcreep_period, offcreep_timer, death_off_creep, wander_range, wander_delay,
            wander_timer, wander_ox, wander_oy, wander_leash, wander_home_set, hall_trained, build_cd, build_cd_use, build_range, build_time,
            build_progress, build_elapsed, build_hp0, build_sh0, build_hp_acc, build_sh_acc, build_sh_grows, warp_forming, needs_builder, builder,
            construct_target, fidget_min, fidget_max, fidget_timer, fidget_x, fidget_y, fidget_site, fidget_going, after_build, orders_held,
            facing_random, energy, energy_max, energy_regen, behaviors, tracked_units, cloaked, detector, prevent_defeat, destructible,
            unselectable, no_aim, invulnerable_flag, magazine_ammo, detect_range, cloak_drain, cloak_free, cloak_field_radius, field_cloaked,
            cloak_field_self, loaded, hidden, script_paused, script_states, burrowed, can_burrow_move, last_target_order, has_last_target,
            last_target_pending, burrow_speed, can_burrow_attack, has_burrowed_wpn, burrowed_wpn_on, burrowed_wpn, has_toggle_wpn, toggle_wpn_on,
            toggle_wpn_drain, toggle_wpn, attack_spawn_proto, attack_spawn_count, flying, drop_off_ground, drop_off_air, speed_air, lowered,
            land_time, land_desc_delay, land_desc, land_pending, land_wait, land_early, idle_seen, land_x, land_y, land_timer, land_addon,
            relocate_addon, relocate_x, relocate_y, relocate_time, relocate_minerals, relocate_gas, land_addon_time, land_addon_minerals,
            land_addon_gas, attributes, wpn_target_filter, target_sort, acquire_sort, wpn_acquire_no_structure, wpn2_acquire_no_structure,
            wpn_target_no_structure, wpn2_target_no_structure, wpn_teleport_reset, wpn2_teleport_reset, target_priority, wpn2_damage, wpn2_period,
            wpn2_range, wpn_kind, wpn2_kind, wpn_death, wpn2_death, death_code, wpn2_min_range, wpn2_close_range, wpn2_target_filter,
            wpn2_bonus_attr, wpn2_bonus_amount, wpn2_damage_point, wpn2_fire_arc, wpn2_backswing, wpn2_random_delay_min, wpn2_random_delay_max,
            wpn2_hits, wpn2_armor_reduction, wpn2_projectile_speed, splash_inner, splash_mid, splash_outer, no_splash_radius, splash_inner_frac,
            splash_mid_frac, splash_outer_frac, splash_affiliation, splash_planes, splash_excludes_structure, splash_offset_by_radius,
            splash_same_cliff, splash_line_count, splash_line_first, splash_line_step, splash_line_radius, splash_line_from_source, arc_radius,
            arc_cos, arc_frac, bounce_count, bounce_range, bounce_amount, wpn2_area, point_defense_radius, point_defense_max, acquire_range,
            turn_rate, stationary_turn_rate, turret_rate, turret_facing, turret_start, turret_set, accel, decel, lateral_accel, cur_speed,
            moving_now, stop_slide, from_rest, fly_hdg, fly_hdg_set, moved_this_tick, crawl_lag, crawl_due, stall_gx, stall_gy, stall_dist,
            stall_ticks, lone_best, lone_ticks, chain_best, chain_ticks, leg_best, leg_ticks, path_partial, move_target_x, move_target_y,
            loco_moved, prev_moved, loco_x0, loco_y0, arrived, arrive_x, arrive_y, pushed_this_tick, push_release, push_dir_x, push_dir_y,
            has_anchor, anchor_x, anchor_y, air_expand, air_onset_tick, ever_ordered, cast_count, cast_prep, cast_prep_ability, facing,
            mimic_player, race_code, guard_x, guard_y, guarding, guard_set, chase, reveal_to, reveal_timer, help_cd, vet_index, xp, level, kill_xp,
            kills, heroic, hero_ui, ability_cd, defer_cd, abils_off, orders_off, path, path_next, path_gx, path_gy, path_rev)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Player*) {
        OMC_STATE_FIELDS(last_combat_tick, minerals, gas, minerals_collected, gas_collected, team, defeated)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const VeterancyDef*) {
        OMC_STATE_FIELDS(xp_threshold, cum_life, cum_damage, xp_fraction)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const AbilityDef*) {
        OMC_STATE_FIELDS(kind, amount, duration, range, place_radius, reveal_detect, energy_fraction, energy_change, energy_change_frac,
            move_speed_mult, attack_speed_mult, beh_root, beh_stun, beh_suppress_attack, beh_invulnerable, beh_uncommandable, beh_untargetable,
            beh_suppress_cloak, beh_benign, beh_passive, beh_summoned, beh_stasis, beh_disable_abils, beh_disable_production, beh_disable_spawner,
            beh_disable_research, beh_disable_morph, beh_disable_transport, beh_disabled_abils, beh_weapon_range, beh_speed_cap,
            beh_disabled_weapons, beh_decel_mult, beh_accel_mult, beh_speed_bonus, beh_accel_bonus, beh_decel_bonus, beh_wpn_bonus_attr,
            beh_wpn_bonus_amount, beh_suppress_collision, beh_suppress_passenger, beh_life_armor, beh_shield_armor, beh_lift, lift_height,
            lift_up, lift_down, fx_hold, beh_control_transfer, beh_dmg_per_tick, beh_rate_mult, beh_dmg_period, radius, period, period_count,
            persist_affiliation, persist_excludes_structure, persist_rocks, spawn_proto, spawn_count, inject_stack_max, inject_stack_delay, spawn_range,
            spawn_snap_resource, spawn_delay, spawn_snap_unit_only, spawn_neutral, spawn_blocks_ground, spawn_unit_tag, fx_tag, fx_spawn_tags,
            mineral_cost, gas_cost, morph_heal_life_frac, morph_heal_shield_frac, behavior_tag, phase_cancel_tag, root, prep_time, cast_intro,
            cast_outro, cast_finish, face_arc, transient, transient_preferred, defer_cooldown, range_slop, uninterruptible, cancel_effect_prep,
            cooldown, abil_tag, cooldown_tag, redirect_tag, redirect_order, passenger_life_cost, beh_no_life_regen, beh_no_shield_regen,
            beh_no_energy_regen)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const EffectExtras*) {
        OMC_STATE_FIELDS(charge_delta, search_min_count, dmg_weapon_tag, dmg_folded, beh_life_regen, persist_offsets_repeat,
            persist_initial_shift, persist_expire_shift, beh_sight_cap, beh_time_scale, beh_speed_floor, force_by_amount, force_from_source,
            beh_shields_max, beh_sight_bonus, beh_energy_cost, beh_regen_life, beh_regen_shields, beh_regen_energy, beh_queue_rate, beh_progress_rate, beh_detected, area_exclude,
            area_at_point, area_on_unit, area_spares_own, leech_life, leech_shields, leech_energy, area_exclude_frames, ctx_frame_point,
            persist_keeps_frames, dmg_frac_max_life, dmg_frac_max_shields, dmg_frac_max_energy, other_bonuses)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const EffectNode::SearchSort*) {
        OMC_STATE_FIELDS(kind, descending, root)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const EffectNode*) {
        all(io, static_cast<LikeConst<V, EffectExtras>&>(v));
        after_base<EffectNode, EffectExtras>(io, v.kind, v.amount, v.duration, v.energy_fraction, v.radius, v.period, v.heal_drain_factor,
            v.heal_vital, v.shield_bonus, v.armor_reduction, v.damage_kind, v.damage_hidden, v.move_speed_mult, v.attack_speed_mult, v.beh_root,
            v.beh_stun, v.beh_suppress_attack, v.beh_invulnerable, v.beh_uncommandable, v.beh_untargetable, v.beh_suppress_cloak, v.beh_benign,
            v.beh_passive, v.beh_summoned, v.beh_stasis, v.beh_reveal, v.beh_no_draw, v.reveal_detect, v.reveal_follow, v.beh_disable_abils,
            v.beh_disable_production, v.beh_disable_spawner, v.beh_disable_research, v.beh_disable_morph, v.beh_disable_transport,
            v.beh_disabled_abils, v.beh_weapon_range, v.redirect_tag, v.redirect_order, v.beh_speed_cap, v.beh_disabled_weapons, v.beh_decel_mult,
            v.beh_accel_mult, v.beh_speed_bonus, v.beh_accel_bonus, v.beh_decel_bonus, v.beh_wpn_bonus_attr, v.beh_wpn_bonus_amount,
            v.beh_suppress_collision, v.beh_suppress_passenger, v.beh_life_armor, v.beh_shield_armor, v.beh_max_stack, v.beh_apply_count,
            v.beh_max_stack_caster, v.beh_refresh_stack, v.beh_lift, v.lift_height, v.lift_up, v.lift_down, v.fx_hold, v.beh_control_transfer,
            v.beh_dmg_per_tick, v.beh_dmg_period, v.beh_rate_mult, v.beh_resp_amount, v.beh_resp_fraction, v.beh_resp_kinds, v.beh_resp_min,
            v.beh_resp_clamp_min, v.beh_resp_clamp_max, v.persist_allies, v.persist_affiliation, v.persist_excludes_structure, v.persist_rocks,
            v.persist_follow_source, v.persist_channeled, v.persist_of_weapon, v.weapon_hold, v.reaches_shielded, v.persist_initial_delay, v.area_ring_r, v.area_ring_frac, v.area_ring_count,
            v.area_affiliation, v.area_same_cliff, v.track_max, v.track_replace_oldest, v.mag_on_caster, v.damage_kill, v.death_code,
            v.calldown_unit, v.calldown_count, v.wpn_cd_weapon, v.wpn_cd_fraction, v.period_count, v.spawn_proto, v.spawn_count,
            v.inject_stack_max, v.inject_stack_delay, v.spawn_range, v.spawn_snap_resource, v.spawn_delay, v.spawn_snap_unit_only,
            v.spawn_neutral, v.spawn_blocks_ground, v.spawn_unit_tag, v.mineral_cost, v.gas_cost, v.morph_heal_life_frac,
            v.morph_heal_shield_frac, v.wpn_bonus_attr, v.wpn_bonus_amount, v.behavior_tag, v.beh_on_caster, v.phase_cancel_tag, v.remove_count,
            v.persist_src, v.destroy_src, v.destroy_count, v.destroy_at_source, v.destroy_own_only, v.cancel_kind, v.issue_queued,
            v.issue_preempt, v.cancel_active, v.cancel_queued, v.transfer_from_caster, v.transfer_to_caster, v.transfer_copy,
            v.transfer_from_frame, v.frame_tag, v.frame_saved, v.issue_effect, v.issue_frame, v.issue_range, v.ctx_frame, v.ctx_frame_caster,
            v.issue_morph, v.issue_autocast, v.issue_autocast_on, v.issue_on_source, v.missile_flight, v.res_minerals, v.res_gas, v.circle_radius,
            v.circle_edge, v.missile_interrupt, v.missile_launch, v.missile_launch_fx, v.missile_carry_source, v.issue_keep_target,
            v.issue_frame_point, v.area_at_holder, v.beh_self_caster, v.beh_update_disabled, v.beh_no_detect, v.beh_ranged_range,
            v.beh_disable_ops, v.beh_disable_roots, v.vit_life, v.vit_life_frac, v.vit_shields, v.vit_shields_frac, v.vit_energy,
            v.vit_energy_frac, v.cd_abil_tag, v.cd_op, v.cd_time, v.missile_speed, v.missile_accel, v.missile_launch_z, v.missile_impact_z,
            v.missile_launch_loc, v.missile_impact_loc, v.persist_expire_delay, v.children, v.initial, v.periodic, v.expire, v.impact,
            v.resp_handled, v.death_resp, v.refresh, v.death_resp_off, v.beh_off_constructing, v.beh_innate_full, v.beh_checks_lost, v.beh_cloak,
            v.periodic_validator_roots, v.beh_permanent, v.beh_remove_ops, v.beh_remove_roots, v.final_effect, v.search_affiliation,
            v.search_max_count, v.search_exclude_structure, v.search_exclude_target, v.gates, v.validators, v.validator_roots, v.search_sorts,
            v.sort_ops, v.switch_ops, v.switch_case_roots, v.issue_order, v.teleport_to_source, v.teleport_to_cast_point, v.teleport_range,
            v.teleport_place_range, v.teleport_clear_orders, v.teleport_delay, v.dmg_frac_cur_life, v.dmg_frac_cur_shields, v.dmg_frac_cur_energy,
            v.area_at_source, v.kill_source, v.search_req_attr, v.search_exc_attr, v.search_req_plane, v.search_exc_plane, v.search_visible,
            v.persist_follow_target, v.salvage_mineral_frac, v.salvage_gas_frac, v.beh_food, v.beh_life_max, v.spawn_exact, v.spawn_off_x,
            v.spawn_off_y, v.missile_never_instant, v.missile_drop, v.missile_tag, v.fx_tag, v.fx_beh_tag, v.fx_spawn_tags, v.beh_no_life_regen,
            v.beh_no_shield_regen, v.beh_no_energy_regen, v.beh_scan_bonus, v.beh_resp_fatal, v.beh_resp_chance, v.beh_queue_count,
            v.beh_queue_size, v.turret_clear, v.persist_wait_first, v.persist_caster_point, v.missile_start_speed, v.missile_pre, v.periodic_seq,
            v.period_seq, v.persist_offsets, v.search_include_frames, v.spawn_transient, v.adds_marker, v.marker_ticks, v.marker_link, v.marks_ticks, v.dmg_weapon_amount,
            v.mod_owner, v.mod_mimic, v.copy_orders, v.spawn_owner_target, v.spawn_face_source, v.spawn_select_caster, v.spawn_select_groups,
            v.kill_holder, v.radius_bonus, v.persist_marks);
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const CreepGrid*) {
        OMC_STATE_FIELDS(w_, h_, cell_, ox_, oy_, cover_)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const CreepGrowthFit*) {
        OMC_STATE_FIELDS(jitter_x256, cells_per_event)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const CreepSource*) {
        OMC_STATE_FIELDS(cx, cy, radius, max_radius, period_ticks, timer, alive, mask, cellwise, interval_x64, acc_x64, cells_per_event, base,
            order, next)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const CreepSystem*) {
        OMC_STATE_FIELDS(grid_, fit_, sources_, growth_percent_, decay_percent_, growth_left_, decay_left_)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const NavCell*) {
        OMC_STATE_FIELDS(x, y)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const NavGrid*) {
        auto& [w_, h_, cell_, ox_, oy_, blocked_, clearance_, clearance_rev_, changed_, whole_, watched_, lost_, noted_, blocked_count_, revision_, edits_, levels_,
            ramps_, cliff_, ff_, cuts_, insets_, cuts4_, cut_count_, gap_slack_, jump_lo_, jump_hi_, level_h_, level_count_, cliff_count_,
            ff_count_] = v;
        all(io, w_, h_, cell_, ox_, oy_, blocked_, clearance_, clearance_rev_, changed_, whole_, blocked_count_, revision_, edits_, levels_,
            ramps_, cliff_, ff_, cuts_, insets_, cuts4_, cut_count_, gap_slack_, jump_lo_, jump_hi_, level_count_, cliff_count_, ff_count_);
        kept(level_h_, watched_, lost_, noted_);
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const TerrainMap*) {
        OMC_STATE_FIELDS(w_, h_, cell_, ox_, oy_, level_, flags_)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Rng*) {
        OMC_STATE_FIELDS(state_)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const World::OwnerNeed*) {
        OMC_STATE_FIELDS(player, requirement, met)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const MoveScratch*) {
        auto& [sep_budget, sep_allowance, sep_x0, sep_y0, sep_grid, sep_all, sep_cands, sep_ids, path, ahead, nav_plans, nav_plan_failures,
            sep_ax, sep_ay, sep_in_x, sep_in_y, sep_held, sep_list, sep_px, sep_py, sep_pr, crowd_max_radius, crowd_max_tick, dropoffs,
            dropoffs_tick, dropoffs_n] = v;
        all(io, nav_plans, nav_plan_failures, crowd_max_radius, crowd_max_tick, dropoffs, dropoffs_tick, dropoffs_n);
        kept(sep_budget, sep_allowance, sep_x0, sep_y0, sep_grid, sep_all, sep_cands, sep_ids, path, ahead, sep_ax, sep_ay, sep_in_x, sep_in_y,
            sep_held, sep_list, sep_px, sep_py, sep_pr);
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const HitEvent*) {
        OMC_STATE_FIELDS(attacker, target, slot, x, y, amount, on_shields)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const TapOrder*) {
        OMC_STATE_FIELDS(id, order)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const TapDamage*) {
        OMC_STATE_FIELDS(attacker, target, player, effect, amount, attempted, kind, slot, fatal)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const TapCast*) {
        OMC_STATE_FIELDS(id, ability, target)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const TapDeath*) {
        OMC_STATE_FIELDS(victim, killer, player)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const TapStage*) {
        OMC_STATE_FIELDS(id, ability, target, command, stage, from, to, name)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const TapShot*) {
        OMC_STATE_FIELDS(shooter, holder, target)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const TapCreated*) {
        OMC_STATE_FIELDS(creator, unit, by, node)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const ResourceEmptyEvent*) {
        OMC_STATE_FIELDS(player, node, x, y, is_gas)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const LaunchEvent*) {
        OMC_STATE_FIELDS(attacker, target, slot)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const PresentationEvent*) {
        OMC_STATE_FIELDS(seq, instance, fx_tag, stop, abil, source, target, src_x, src_y, tx, ty, player)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const DelayedPresentation*) {
        OMC_STATE_FIELDS(left, e)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const SelectionHandoff*) {
        OMC_STATE_FIELDS(from, to, groups, lost_by)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const EventLog*) {
        OMC_STATE_FIELDS(hit_log, event_tap, tap_orders, tap_hits, tap_damages, tap_casts, tap_deaths, tap_stages, shot_tap, tap_shots,
            tap_creations, resource_empty_log, launch_log, presentation_log, presentation_events, presentation_seq, presentation_delayed,
            selection_handoffs, track_creations, created, track_landings, landed)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const CastChargeSpec*) {
        OMC_STATE_FIELDS(link, start, max, start_ticks, use_ticks)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const UnitCharge*) {
        OMC_STATE_FIELDS(ability, spec, per_unit)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const BehaviorSwitch*) {
        OMC_STATE_FIELDS(class_off, link_off, link_on)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const BehaviorSwitches*) {
        OMC_STATE_FIELDS(rules, classes)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const WorldRules*) {
        OMC_STATE_FIELDS(wall_corner, wall_fit, wall_gap_slack, wall_contour, wall_fit_tol, crowd_chain_wait, defeat_rule_authored,
            larva_egg_morph, inject_release, gas_arrive_old, sep_respects_nav, pull_with_radius, acquire_skips_neutral, raise_evicts,
            exit_open_spot, spawn_open_spot, return_dock_footprint, gather_bounce, cargo_idle_without_dropoff, unstick_bodies, disc_slide,
            rest_push_collide, sep_push_rules, level_guard, closed_step_replan, path_lookahead, wall_minor_slide, gather_even,
            builder_orphan_cancel, addon_body_factory, addon_kind_of, unit_refold, weapon_fit, weapon_switches, worker_research, cast_cd_fold, cast_energy_fold, cast_variant, upgrade_change,
            autocast_first, autocast_holds, morph_keep_behaviors, weapon_executor, turret_aim, scan_phase, accelerating_movers,
            exact_build_progress, gather_dock_footprint, gas_worker_inside, gas_harvest_ordered, cargo_hidden, cliff_leap, morph_vital_fraction,
            path_nearest_fallback, stall_unreachable, stall_path_progress, stall_engaged_hold, smart_structure_contact, smart_lowered_open,
            smart_board, research_queue, research_dies_with_host, death_reveal_enabled, effect_fold, effect_fold_tags, building_burndown_enabled,
            flee_response_enabled, multi_hit_armor, target_priority, order_morph, order_autocast, separation, fog_acquire, target_sort,
            attack_windup, projectile_travel, point_defense_enabled, reserve_supply, train_affordability, tech_reqs, techlab_gated, turn_limit,
            acceleration, train_gate, train_row, restock, unit_charges, death_unload, behavior_switches, cargo_behavior, requirement_gate,
            unit_disallowed, cooldown_paused_mask, unharmed_mask, workers_last_mask, charge_paused_mask, restrictions_off_mask, leash, leash_radius, leash_reset,
            help_radius, help_period, attack_reveal_time, arc_movement, backswing, fwm)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const DamageSource*) {
        OMC_STATE_FIELDS(effect, slot)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const PendingStrike*) {
        OMC_STATE_FIELDS(attacker, target, dmg, bamt, ar, wait, battr, slot, hits)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const PendingHit*) {
        OMC_STATE_FIELDS(attacker, target, px, py, speed, dmg, battr, bamt, life, ar, hits, slot, launch_x, launch_y, accel, vmax, born, pre)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const EffectContext*) {
        OMC_STATE_FIELDS(source, target, holder, frames, sx, sy, tx, ty, origin, range, has_weapon, wpn_amount, wpn_bonus_attr, wpn_bonus_amount,
            wpn_armor_reduction, recall_index, cast_x, cast_y, has_cast_point, missile, marker, virtual_unit, period_index)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const PendingEffect*) {
        OMC_STATE_FIELDS(interrupt, impact, ctx, remaining, home, missile_tag, lx, ly, flight, id, born, hold, carry)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const TurretAim*) {
        OMC_STATE_FIELDS(unit, target, complete, ctx, done, seq)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const KnockImpulse*) {
        OMC_STATE_FIELDS(target, dx, dy, speed, remaining)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const ForceFieldInstance*) {
        OMC_STATE_FIELDS(x, y, radius, timer, duration, cells, unit_tag)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const CombatState*) {
        OMC_STATE_FIELDS(hit_kind, firing_death, damage_owner, damage_source, reaches_shielded, weapon_side_fx, whole_weapon_trees, strike_tables, strike_index,
            weapon_delay, pending_strikes, pending_hits, pending_effects, next_missile_id, turret_aims, turret_aim_seq, weapon_effect, knockbacks,
            force_fields)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const PersistentInstance*) {
        OMC_STATE_FIELDS(x, y, radius, period, timer, amount, count, owner, allies, affiliation, excludes_structure, rocks, follow, on_hit, periodic,
            offsets, offsets_repeat, keeps_frames, face_x, face_y, applied, expire, final_effect, src, present_id, present_tag, initial_deferred,
            expire_delay, initial_shift, expire_shift, expire_done, source, target, missile, channeled, of_weapon, weapon_hold, pval, pval_roots, frames, periodic_seq,
            period_seq, marker, radius_bonus, first_index, silent_end)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const HealerInstance*) {
        OMC_STATE_FIELDS(caster, target, heal_rate, drain_factor, range, vital)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const StatModInstance*) {
        OMC_STATE_FIELDS(target, stat, delta, timer)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const BehaviorFx*) {
        OMC_STATE_FIELDS(ref, holder, caster, origin, px, py, has_point, frame_tag, holder_dead, f0, f1, marker)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const BehaviorUpgradeMod*) {
        OMC_STATE_FIELDS(move_speed_mult, accel_mult)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const ChargePool*) {
        OMC_STATE_FIELDS(player, link, count, max, next_tick, cooldown, use_ticks, unit)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const PendingSpawn*) {
        OMC_STATE_FIELDS(proto, count, x, y, owner, parent, injected, range, phase_link, move_x, move_y, gather_node, depot, exact_point, fx,
            fx_source, cast_x, cast_y, has_cast_point, frame0, frame1, delay, face_source, facing, select_from, select_groups, creator, node)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const SpawnerType*) {
        OMC_STATE_FIELDS(proto, cap, period, hard_cap)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const EffectState*) {
        OMC_STATE_FIELDS(persistents, apply_persistent_now, persist_step_depth, persist_overflow, healers, stat_mods, behavior_fx,
            innate_behaviors, carry_behaviors, behavior_upgrade_mods, marker_seq, power_sources, charge_pools, cast_charges, charge_index,
            cast_charge_index, pending_spawns, delayed_spawns, spawn_offsets, spawner_type_reg, attack_spawn_reg)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Pending*) {
        OMC_STATE_FIELDS(producer, proto, timer, total, has_pos, px, py, count, mineral_cost, gas_cost, consumed_larva, rally_from, egg, effect,
            at_rally, charge, charge_use)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Restock*) {
        OMC_STATE_FIELDS(unit, ability, timer, total, effect, minerals, gas, charge, charge_use)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const WorkerBuild*) {
        OMC_STATE_FIELDS(builder, x, y, proto, build_time, arrive, verb, mineral_cost, gas_cost, before, forgotten)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const PendingResearch*) {
        OMC_STATE_FIELDS(player, id, timer, total, producer, minerals, gas)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const LostResearch*) {
        OMC_STATE_FIELDS(player, id, producer)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Carrier*) {
        OMC_STATE_FIELDS(carrier, count, count_max, leash, build_time, build_timer, proto_idx, wing, queue_size, queued, minerals, gas,
            auto_build, show_status, refill_only, switched_from, switched_tick, count_start, ext_angles, launch_periods, launch_periods_up,
            launch_up, launch_count, launch_idx, launch_timer)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const InterceptorArm*) {
        OMC_STATE_FIELDS(proto_idx, count, count_max, leash, build_time, ext_angles, queue_size, minerals, gas, auto_build, auto_build_on,
            show_status, launch_range, launch_scan, launch_periods, launch_periods_up, launch_up, launch_count, limit_ups, limit_counts)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const NovaArm*) {
        OMC_STATE_FIELDS(speed, radius, damage, shield_bonus, duration, cooldown)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Nova*) {
        OMC_STATE_FIELDS(x, y, tx, ty, speed, radius, damage, shield_bonus, remaining, duration, owner, caster, active)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const ProductionState*) {
        OMC_STATE_FIELDS(pending, restocks, wreck_survivors, carrier_killers, worker_builds, pending_addon_bodies, prod_rank, prod_done,
            morph_founder, morph_origin, researched, written_tags, researched_place, research_pending, research_done, research_lost, carriers,
            interceptor_arm_reg, nova_launch_reg, novas)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const DeadFootprint*) {
        OMC_STATE_FIELDS(no_walking, no_building, lasting, time)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const DeadPrint*) {
        OMC_STATE_FIELDS(unit, no_walking, no_building, lasting, left)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Watchtower*) {
        OMC_STATE_FIELDS(tower_id, capture_r2, owner, same_cliff, skip_uncommandable)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Destructible*) {
        OMC_STATE_FIELDS(id, cells, cleared)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Conjoined*) {
        OMC_STATE_FIELDS(members, collapsed, debris_proto)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const ScriptRevealer*) {
        OMC_STATE_FIELDS(player, enabled, removed, w, h, cells)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const ScanSweep::Scan*) {
        OMC_STATE_FIELDS(x, y, radius, remaining, player, detect, follow)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const ScanSweep*) {
        OMC_STATE_FIELDS(scans_)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const DeathReveal::Reveal*) {
        OMC_STATE_FIELDS(x, y, radius, remaining, player)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const DeathReveal*) {
        OMC_STATE_FIELDS(reveals_)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const MapObjects*) {
        OMC_STATE_FIELDS(dead_footprints, dead_prints, watchtowers, destructibles, nav_claims, conjoined, script_revealers, scan_sweep,
            death_reveal)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const World*) {
        auto& [units_, scan_ids_, grid_on_, grid_live_, grid_audit_, grid_queries_, grid_stale_, grid_, grid_max_radius_, grid_max_sight_,
            grid_max_detect_, grid_cands_, players_, no_bank_, supply_ceiling_, spawn_protos_, egg_proto_, stance_, stance_any_, last_error_,
            last_error_player_, vet_defs_, abilities_, effects_, creep_, creep_masks_, nav_, level_heights_, placement_, rng_, deferred_cmds_,
            deferred_fired_, order_morph_failures_, seed_, tick_, order_sink_, train_sink_, stat_sink_, in_step_, owner_needs_, owner_needs_tick_,
            last_progress_tick_, scratch_, events_, rules_, combat_, effect_state_, production_, map_] = v;
        all(io, units_, grid_max_radius_, grid_max_sight_, grid_max_detect_, players_, no_bank_, supply_ceiling_, spawn_protos_, egg_proto_,
            stance_, stance_any_, last_error_, last_error_player_, vet_defs_, abilities_, effects_, creep_, creep_masks_, nav_, level_heights_,
            placement_, rng_, deferred_cmds_, deferred_fired_, order_morph_failures_, seed_, tick_, owner_needs_, owner_needs_tick_,
            last_progress_tick_, scratch_, events_, rules_, combat_, effect_state_, production_, map_);
        kept(scan_ids_, grid_on_, grid_live_, grid_audit_, grid_queries_, grid_stale_, grid_, grid_cands_, order_sink_, train_sink_, stat_sink_,
            in_step_);
    }
};


}
