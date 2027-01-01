#include "omc/sim/rule_access.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/sim/custom_resource.hpp"
#include "omc/sim/fixed_math.hpp"
#include "omc/sim/script_access.hpp"
#include "omc/sim/transport.hpp"
#include "omc/sim/script_access.hpp"
#include "omc/sim/weapon.hpp"
#include "world_internal.hpp"

namespace omc::sim {

bool World::default_gas_worker_inside() {
    static const bool kInside = std::getenv("OMC_GAS_WORKER_OUTSIDE") == nullptr;
    return kInside;
}

bool World::default_gas_harvest_ordered() {
    static const bool kOrdered = std::getenv("OMC_GAS_HARVEST_ANY") == nullptr;
    return kOrdered;
}

bool World::default_cargo_hidden() {
    static const bool kHidden = std::getenv("OMC_CARGO_SHOWN") == nullptr;
    return kHidden;
}

bool World::default_cliff_leap() {
    static const bool kLeap = std::getenv("OMC_REAPER_ONE_CELL_LEAP") == nullptr;
    return kLeap;
}

bool World::default_morph_vital_fraction() {
    static const bool kFraction = std::getenv("OMC_MORPH_HP_ABSOLUTE") == nullptr;
    return kFraction;
}

bool World::default_path_nearest_fallback() {
    static const bool kNearest = std::getenv("OMC_PATH_STRAIGHT_FALLBACK") == nullptr;
    return kNearest;
}

WorldRules World::start_rules() {
    WorldRules r;
    r.gas_worker_inside = default_gas_worker_inside();
    r.gas_harvest_ordered = default_gas_harvest_ordered();
    r.cargo_hidden = default_cargo_hidden();
    r.cliff_leap = default_cliff_leap();
    r.morph_vital_fraction = default_morph_vital_fraction();
    r.path_nearest_fallback = default_path_nearest_fallback();
    return r;
}

int World::refresh_defeats() {
    int latched = 0;
    for (std::size_t p = 0; p < players_.size(); ++p) {
        if (players_[p].defeated || defeat_holders(int(p)) > 0) continue;
        players_[p].defeated = true;
        ++latched;
    }
    return latched;
}

bool World::spatial_grid_default() {
    static const bool kOld = std::getenv("OMC_SPATIAL_GRID_OLD") != nullptr;
    return !kOld;
}

void World::grid_build() {
    grid_max_radius_ = Fixed();
    grid_max_sight_ = Fixed();
    grid_max_detect_ = Fixed();
    Fixed lo_x, lo_y, hi_x, hi_y;
    bool first = true;
    for (const uint32_t id : scan_ids_) {
        const Unit& u = units_[id];
        if (first || u.x < lo_x) lo_x = u.x;
        if (first || u.y < lo_y) lo_y = u.y;
        if (first || u.x > hi_x) hi_x = u.x;
        if (first || u.y > hi_y) hi_y = u.y;
        first = false;
    }
    grid_.reset(lo_x, lo_y, hi_x, hi_y, units_.size());
    for (const uint32_t id : scan_ids_) {
        const Unit& u = units_[id];
        grid_.insert(id, u.x, u.y);
        grid_bounds(u);
    }
}

void World::grid_audit() const {
    ++grid_queries_;
    if (grid_.size() != scan_ids_.size()) ++grid_stale_;
    for (const uint32_t id : scan_ids_) {
        const Unit& u = units_[id];
        if (!grid_.placed_at(id, u.x, u.y)) ++grid_stale_;
        if (u.radius > grid_max_radius_ || unit_sight(u, u.sight) > grid_max_sight_ || u.detect_range > grid_max_detect_) ++grid_stale_;
    }
    for (const Unit& u : units_)
        if (u.alive && !grid_.contains(u.id)) ++grid_stale_;
}

void World::update_watchtowers() {
    for (Watchtower& wt : map_.watchtowers) {
        if (wt.tower_id >= units_.size()) continue;
        Unit& tower = units_[wt.tower_id];
        if (!tower.alive) {
            tower.vision_player = -1;
            wt.owner = -1;
            continue;
        }
        bool incumbent_present = false;
        int32_t first = -1;
        const int tower_level = wt.same_cliff ? cliff_level_at(tower.x, tower.y) : -1;
        for (size_t k_u = 0, n_u = scan_count(); k_u < n_u; ++k_u) {
            const Unit& u = units_[scan_id(k_u)];
            if (!u.alive || u.flying || u.loaded || u.burrowed || u.player < 0 ||
                u.speed.raw() <= 0)
                continue;
            if (wt.skip_uncommandable && uncommandable(u)) continue;
            if (tower_level >= 0 && cliff_level_at(u.x, u.y) != tower_level) continue;
            const Fixed dx = u.x - tower.x, dy = u.y - tower.y;
            if (dx * dx + dy * dy > wt.capture_r2) continue;
            if (u.player == wt.owner) incumbent_present = true;
            if (first < 0 || u.player < first) first = u.player;
        }
        const int32_t new_owner = incumbent_present ? wt.owner : first;
        wt.owner = new_owner;
        tower.vision_player = new_owner;
    }
}

void World::release_dead_creep_sources() {
    for (Unit& u : units_) {
        if (u.alive || u.creep_source_idx < 0) continue;
        creep_.kill_source(u.creep_source_idx);
        u.creep_source_idx = -1;
    }
}

void World::update_destructibles() {
    static const bool kUprootOld = std::getenv("OMC_UPROOT_RELEASE_OLD") != nullptr;
    for (Destructible& d : map_.destructibles) {
        if (d.cleared) continue;
        if (d.id < units_.size() && units_[d.id].alive && !units_[d.id].flying &&
            !units_[d.id].lowered &&
            (kUprootOld || units_[d.id].speed.raw() == 0 || units_[d.id].constructing || is_morphing(d.id)))
            continue;
        for (const auto& c : d.cells) release_nav_cell(c.first, c.second);
        d.cleared = true;
    }
    map_.destructibles.erase(std::remove_if(map_.destructibles.begin(), map_.destructibles.end(),
                                        [](const Destructible& d) { return d.cleared; }),
                         map_.destructibles.end());
    for (auto it = production_.morph_founder.begin(); it != production_.morph_founder.end();) {
        const bool live = it->first < units_.size() && units_[it->first].alive && units_[it->first].constructing;
        it = live ? std::next(it) : production_.morph_founder.erase(it);
    }
    for (auto it = production_.morph_origin.begin(); it != production_.morph_origin.end();) {
        const bool live = it->first < units_.size() && units_[it->first].alive && units_[it->first].morph_proto >= 0;
        it = live ? std::next(it) : production_.morph_origin.erase(it);
    }
}

namespace {
constexpr Fixed kLarvaReleaseFlight = Fixed::from_ratio(3, 2);

void drain(Fixed& vital, Fixed rate, Fixed dt) {
    vital = vital + rate * dt;
    if (vital.raw() < 0) vital = Fixed();
}
}

static bool change_waits(const Unit& u) {
    static const bool kOld = std::getenv("OMC_PAUSED_MORPH_OLD") != nullptr;
    return u.script_paused && !kOld;
}

bool World::step_unit_life(Unit& u, Fixed dt) {
    if (!unit_timers_old()) step_unit_timers(u, dt);

    if (u.in_gas_structure) {
        const bool stay = !u.orders.empty() && u.orders.front().type == OrderType::Gather &&
                          u.mine_cd.raw() > 0 && u.gather_target < units_.size() &&
                          units_[u.gather_target].alive && units_[u.gather_target].is_gas;
        if (!stay) u.in_gas_structure = false;
    }
    if (rules_.gather_bounce && u.mine_cd.raw() > 0 && (u.orders.empty() || u.orders.front().type != OrderType::Gather))
        u.mine_cd = Fixed();
    if (u.extract_from != kNoTarget && (u.orders.empty() || u.orders.front().type != OrderType::Gather)) {
        u.mine_cd = Fixed();
        if (!harvest_cancel_old()) ScriptAccess::tap_stage(*this, {u.id, kNoAbility, u.extract_from, kGatherCommand, kStageCancel});
        u.extract_from = kNoTarget;
    }

    const Fixed regen = behavior_scaled(u, &BehaviorExtras::regen_life, ((u.burrowed && u.burrow_regen.raw() > 0) ? u.burrow_regen : u.life_regen) +
                        behavior_life_regen(u));
    bool regen_held = false;
    if (u.life_regen_delay.raw() > 0) {
        if (u.hp < u.life_last_hp) u.life_since_hit = Fixed();
        if (u.life_since_hit < u.life_regen_delay) {
            u.life_since_hit = u.life_since_hit + dt;
            regen_held = true;
        }
    }
    if (u.constructing) regen_held = true;
    if (!regen_held && regen.raw() > 0 && u.hp.raw() > 0 && u.hp < u.hp_max && !regen_off(u, &BehaviorInstance::no_life_regen)) {
        u.hp = u.hp + regen * dt;
        if (u.hp > u.hp_max) u.hp = u.hp_max;
    }
    if (u.life_regen_delay.raw() > 0) u.life_last_hp = u.hp;
    if (u.shield_regen_rate.raw() > 0 && u.shields_max.raw() > 0) {
        const Fixed total = u.hp + u.shields;
        if (shield_delay_any_drop() && total < u.shield_last_total) u.shield_since_hit = Fixed();
        if (u.shield_since_hit < u.shield_regen_delay) {
            u.shield_since_hit = u.shield_since_hit + dt;
        } else if (u.shields < u.shields_max && !u.build_sh_grows && !regen_off(u, &BehaviorInstance::no_shield_regen)) {
            u.shields = u.shields + behavior_scaled(u, &BehaviorExtras::regen_shields, u.shield_regen_rate) * dt;
            if (u.shields > u.shields_max) u.shields = u.shields_max;
        }
        u.shield_last_total = u.hp + u.shields;
    } else if (u.shield_regen_rate.raw() < 0 && u.shields.raw() > 0 && !regen_off(u, &BehaviorInstance::no_shield_regen)) {
        drain(u.shields, u.shield_regen_rate, dt);
    }
    if (u.barrier_t.raw() > 0) {
        static const bool kBarrierExpireOld = std::getenv("OMC_BARRIER_EXPIRE_OLD") != nullptr;
        if (!kBarrierExpireOld) {
            u.barrier_t = u.barrier_t - dt;
            if (u.barrier_t.raw() <= 0) {
                u.barrier_t = Fixed();
                u.barrier = Fixed();
            }
        }
    }
    if (u.barrier.raw() == 0 && u.barrier_t.raw() > 0) u.barrier_t = Fixed();
    if (u.barrier_cd.raw() > 0) {
        u.barrier_cd = u.barrier_cd - dt;
        if (u.barrier_cd.raw() < 0) u.barrier_cd = Fixed();
    }
    if (u.time_life.raw() > 0) {
        u.time_life = u.time_life - dt;
        if (u.time_life.raw() <= 0) {
            u.time_life = Fixed();
            u.alive = false;
            return false;
        }
    }
    if (rules_.building_burndown_enabled && u.burns_down && u.hp.raw() > 0) {
        bool burning = u.hp * Fixed::from_int(3) < u.hp_max;
        {
            const BehaviorInstance* fire = nullptr;
            for (const BehaviorInstance& b : u.behaviors)
                if (b.innate && b.src == u.burn_src) { fire = &b; break; }
            const bool own_limits = fire && std::any_of(fire->dis_roots.begin(), fire->dis_roots.end(), [&](std::uint16_t r) {
                return fire->dis_ops[r].owner_need < 0;
            });
            burning = own_limits ? innate_enabled(u, *fire)
                                 : burning && !u.constructing && (!fire || !fire->switched_off) && (!fire || owner_needs_met(u, *fire));
        }
        if (burning) {
            u.burn_timer = u.burn_timer + dt;
            if (u.burn_timer >= u.burn_period) {
                u.burn_timer = u.burn_timer - u.burn_period;
                u.hp = u.hp - u.burn_amount;
                if (u.hp.raw() <= 0) { u.hp = Fixed(); u.alive = false; return false; }
            }
        } else {
            u.burn_timer = Fixed();
        }
    }
    if (u.phase_timer.raw() > 0) {
        u.phase_timer = u.phase_timer - dt;
        if (u.phase_timer.raw() <= 0) {
            if (u.phase_shade < units_.size() && units_[u.phase_shade].alive) {
                static const bool kSwapOld = std::getenv("OMC_SHADE_SWAP_OLD") != nullptr;
                if (kSwapOld) {
                    u.x = units_[u.phase_shade].x;
                    u.y = units_[u.phase_shade].y;
                    grid_touch(u);
                } else {
                    teleport_unit(uint32_t(&u - units_.data()), units_[u.phase_shade].x, units_[u.phase_shade].y);
                }
                units_[u.phase_shade].alive = false;
            }
            end_phase(u);
        }
    }
    if (u.chrono_timer.raw() > 0) {
        u.chrono_timer = u.chrono_timer - dt;
        if (u.chrono_timer.raw() < 0) u.chrono_timer = Fixed();
    }
    if (u.warp_cd.raw() > 0 && !cooldowns_paused(u.player)) {
        u.warp_cd = u.warp_cd - chrono_dt(u, dt);
        if (u.warp_cd.raw() < 0) u.warp_cd = Fixed();
    }
    if (u.cloaked && u.cloak_drain.raw() > 0) {
        u.energy = u.energy - u.cloak_drain * dt;
        if (u.energy.raw() <= 0) {
            u.energy = Fixed();
            u.cloaked = false;
        }
    }
    if (u.toggle_wpn_on && u.toggle_wpn_drain.raw() > 0) {
        u.energy = u.energy - u.toggle_wpn_drain * dt;
        if (u.energy.raw() <= 0) {
            u.energy = Fixed();
            u.swap_weapon_block(u.toggle_wpn);
            u.toggle_wpn_on = false;
        }
    }

    if (u.salvage_timer.raw() > 0) {
        u.salvage_timer = u.salvage_timer - dt;
        if (u.salvage_timer.raw() <= 0) {
            u.salvage_timer = Fixed();
            if (u.player >= 0) {
                Player& p = player(u.player);
                p.minerals += u.salvage_minerals;
                p.gas += u.salvage_gas;
            }
            u.alive = false;
            return false;
        }
    }
    if (u.depot_timer.raw() > 0 && !change_waits(u)) {
        if (u.depot_flag_in.raw() > 0) {
            u.depot_flag_in = u.depot_flag_in - dt;
            if (u.depot_flag_in.raw() <= 0) {
                u.depot_flag_in = Fixed();
                if (u.depot_to) lower(u.id);
                else raise(u.id);
            }
        }
        u.depot_timer = u.depot_timer - dt;
        if (u.depot_timer.raw() <= 0) {
            u.depot_timer = Fixed();
            if (u.depot_queued) {
                u.depot_queued = false;
                const bool to = u.depot_queued_to;
                const Fixed qf = u.depot_queued_flag, qt = u.depot_queued_total;
                const uint32_t uid = u.id;
                begin_depot_morph(uid, to, qf, qt);
            }
        }
    }
    return true;
}

bool World::step_unit_morph(Unit& u, Fixed dt) {
    if (change_waits(u) && (u.burrow_timer.raw() > 0 || u.morph_proto >= 0)) return false;
    if (u.burrow_timer.raw() > 0) {
        if (u.burrow_flag_in.raw() > 0) {
            u.burrow_flag_in = u.burrow_flag_in - dt;
            if (u.burrow_flag_in.raw() <= 0) {
                u.burrow_flag_in = Fixed();
                set_burrowed(*this, u.id, u.burrow_to);
            }
        }
        u.burrow_timer = u.burrow_timer - dt;
        if (u.burrow_timer.raw() <= 0) {
            u.burrow_timer = Fixed();
            u.burrow_total = Fixed();
            ScriptAccess::tap_burrow_end(*this, u.id);
            if (u.last_target_pending) {
                u.last_target_pending = false;
                const Order& o = u.last_target_order;
                if (u.has_last_target && o.target != kNoTarget && (o.target >= units_.size() || !units_[o.target].alive))
                    u.has_last_target = false;
                const bool moves = o.type == OrderType::Move;
                if (u.has_last_target && (!u.burrowed || (moves ? u.can_burrow_move : u.can_burrow_attack)))
                    u.orders.assign(1, o);
            }
        }
        return false;
    }
    if (u.morph_proto >= 0) {
        if (!u.behaviors.empty()) {
            refresh_morph_behaviors(u);
            for (BehaviorInstance& b : u.behaviors) {
                if (b.permanent || (b.disabled && !b.update_disabled) || b.ctrl_orig_owner != -2) continue;
                if (b.stamped == tick_ && b.timer.raw() > 1) continue;
                b.timer = b.timer - dt;
                if (b.timer.raw() > 0) continue;
                if (b.atk_speed_mult.raw() > 0 && b.atk_speed_mult.raw() != Fixed::from_int(1).raw()) {
                    u.atk_speed_mult = u.atk_speed_mult / b.atk_speed_mult;
                    b.atk_speed_mult = Fixed::from_int(1);
                }
                if (b.lift && u.alive) lift_expired(u, b);
                if (b.fx_expire != kNoEffect)
                    effect_state_.behavior_fx.push_back({b.fx_expire, u.id, b.fx_caster, b.fx_origin, b.fx_px, b.fx_py, b.fx_has_point});
                behavior_stats_end(u, b);
                queue_behavior_final(u, b);
            }
            u.behaviors.erase(std::remove_if(u.behaviors.begin(), u.behaviors.end(),
                                             [](const BehaviorInstance& b) {
                                                 return !b.permanent && b.timer.raw() <= 0 && b.ctrl_orig_owner == -2;
                                             }),
                              u.behaviors.end());
        }
        Fixed run = chrono_dt(u, dt);
        if (u.morph_delay.raw() > 0) {
            if (u.morph_delay >= dt) {
                u.morph_delay = u.morph_delay - dt;
                if (!u.morph_delay_loops || u.morph_delay.raw() > 0) return false;
                u.morph_delay = Fixed();
                u.morph_delay_loops = false;
                run = Fixed();
            } else {
                run = dt - u.morph_delay;
                u.morph_delay = Fixed();
            }
        }
        u.morph_timer = u.morph_timer - run;
        const bool done = u.morph_timer.raw() <= 0;
        const Fixed elapsed = u.morph_total - u.morph_timer;
        while (!u.morph_steps.empty() && (done || u.morph_steps.front().at <= elapsed)) {
            const MorphStep s = u.morph_steps.front();
            u.morph_steps.erase(u.morph_steps.begin());
            if (s.type && production_.morph_origin.find(u.id) == production_.morph_origin.end()) production_.morph_origin.emplace(u.id, u);
            if (s.type || s.vitals) ScriptAccess::change_form(*this, u, s.proto, s.type, s.vitals);
        }
        if (done && u.morph_proto < int32_t(spawn_protos_.size())) morph_finish(u);
        return false;
    }

    if (u.loaded && u.transport_id != kNoTarget) {
        const uint32_t t = u.transport_id;
        if (t >= units_.size() || !units_[t].alive) {
            static const bool kCargoDeathOld = std::getenv("OMC_CARGO_AT_DEATH_OLD") != nullptr;
            if (ScriptAccess::cargo_stays_in_hold(*this, u)) return false;
            if (!kCargoDeathOld && t < units_.size()) units_[t].cargo_at_death += u.cargo_size;
            if ((t < units_.size() && units_[t].cargo_death) || u.magazine_ammo) ScriptAccess::die_with_carrier(*this, u);
            else {
                static const bool kSpotOld = std::getenv("OMC_CARGO_SURVIVOR_SPOT_OLD") != nullptr;
                if (!kSpotOld && t < units_.size()) {
                    u.x = units_[t].x;
                    u.y = units_[t].y;
                    grid_touch(u);
                }
                u.loaded = false;
                u.transport_id = kNoTarget;
                if (rules_.death_unload && t < units_.size()) production_.wreck_survivors.emplace_back(u.id, t);
            }
            return false;
        }
    }

    if (u.loaded) return false;
    if (u.burrowed) {
        static const bool kBurrowCastOld = std::getenv("OMC_BURROW_CAST_OLD") != nullptr;
        if (!kBurrowCastOld && !u.can_burrow_attack && u.energy_regen.raw() < 0 && !regen_off(u, &BehaviorInstance::no_energy_regen))
            drain(u.energy, u.energy_regen, dt);
        else if (!kBurrowCastOld && !u.can_burrow_attack && u.energy_max.raw() > 0 && u.energy < u.energy_max && !regen_off(u, &BehaviorInstance::no_energy_regen)) {
            u.energy = u.energy + behavior_scaled(u, &BehaviorExtras::regen_energy, u.energy_regen) * dt;
            if (u.energy > u.energy_max) u.energy = u.energy_max;
        }
        if (!u.orders.empty() && u.orders.front().type == OrderType::Deferred) {
            deferred_fired_.emplace_back(u.id, u.orders.front());
            u.orders.erase(u.orders.begin());
            return false;
        }
        if (!kBurrowCastOld && !u.orders.empty() && u.orders.front().type == OrderType::Cast) {
            step_cast(u, dt);
            return false;
        }
        if (u.can_burrow_move && !u.orders.empty() && u.orders.front().type == OrderType::Move &&
            !behavior_rooted(u)) {
            const Order o = u.orders.front();
            const Fixed step = u.burrow_speed.raw() > 0 ? u.burrow_speed * dt : move_step(u, dt);
            if (move_unit_toward(u, o.tx, o.ty, step))
                u.orders.erase(u.orders.begin());
            return false;
        }
        if (!u.can_burrow_attack) return false;
    }

    if (u.constructing) {
        step_construction(u, dt);
        refresh_innate_disabled(u);
        return false;
    }

    if (u.addon_body != kNoTarget && (u.addon_body >= units_.size() || !units_[u.addon_body].alive || !u.alive)) {
        if (u.addon_body < units_.size()) units_[u.addon_body].addon_host = kNoTarget;
        u.addon_body = kNoTarget;
        u.addon = kAddonNone;
        u.train_slots = 1;
        if (u.addon_building != 0) {
            u.addon_building = 0;
            u.addon_build_left = Fixed();
        }
    }
    if (u.addon_building != 0) {
        u.addon_build_left = u.addon_build_left - dt;
        if (u.addon_build_left.raw() <= 0) {
            attach_addon(u.id, u.addon_building);
            u.addon_building = 0;
            u.addon_build_left = Fixed();
        }
    }

    if (u.energy_regen.raw() < 0 && u.energy.raw() > 0 && !regen_off(u, &BehaviorInstance::no_energy_regen)) {
        drain(u.energy, u.energy_regen, dt);
    } else if (u.energy_max.raw() > 0 && u.energy < u.energy_max && u.energy_regen.raw() >= 0 && !regen_off(u, &BehaviorInstance::no_energy_regen)) {
        u.energy = u.energy + behavior_scaled(u, &BehaviorExtras::regen_energy, u.energy_regen) * dt;
        if (u.energy > u.energy_max) u.energy = u.energy_max;
    }

    if (u.spawner_proto >= 0 && u.spawner_cap > 0 && u.spawner_period.raw() > 0 && !spawner_disabled(u)) {
        int natural = 0, total = 0;
        brood_counts(u.id, natural, total);
        const bool under_hard = u.spawner_hard_cap <= 0 || total < u.spawner_hard_cap;
        if (natural < u.spawner_cap && under_hard) {
            u.spawner_timer = u.spawner_timer - chrono_dt(u, dt);
            if (u.spawner_timer.raw() <= 0) {
                effect_state_.pending_spawns.push_back(
                    {u.spawner_proto, 1, u.x, u.y, u.player, u.id, false});
                u.spawner_timer = u.spawner_period;
            }
        }
    }

    if (u.inject_proto >= 0 && u.inject_count > 0) {
        u.inject_timer = u.inject_timer - chrono_dt(u, dt);
        if (u.inject_timer.raw() <= 0) {
            int n = u.inject_count;
            if (u.spawner_hard_cap > 0) {
                const int room = u.spawner_hard_cap - larva_total(u.id);
                n = room < n ? room : n;
            }
            if (n > 0 && rules_.inject_release.raw() > 0) {
                for (int i = 0; i < n; ++i) {
                    PendingSpawn ps{u.inject_proto, 1, u.x, u.y, u.player, u.id, true};
                    ps.delay = rules_.inject_release * Fixed::from_int(i + 1) + kLarvaReleaseFlight + dt;
                    effect_state_.delayed_spawns.push_back(ps);
                }
            } else if (n > 0)
                effect_state_.pending_spawns.push_back(
                    {u.inject_proto, n, u.x, u.y, u.player, u.id, true});
            if (u.inject_stack > 0 && u.spawner_proto >= 0) {
                --u.inject_stack;
                u.inject_proto = u.spawner_proto;
                u.inject_count = u.inject_stack_count;
                u.inject_timer = u.inject_timer + u.inject_stack_period;
            } else {
                u.inject_proto = -1;
                u.inject_count = 0;
            }
        }
    }
    return true;
}

bool World::step_unit_behaviors(Unit& u, Fixed dt) {
    if (!u.behaviors.empty()) {
        static const bool kPausedOld = std::getenv("OMC_PAUSED_BEHAVIOR_OLD") != nullptr;
        const bool held = u.script_paused && !kPausedOld;
        for (BehaviorInstance& b : u.behaviors) {
            if (b.innate && !b.innate_full) continue;
            const Fixed clock = held ? Fixed() : behavior_clock(b, dt, World::dt());
            const bool skip_duration = b.stamped == tick_ && !b.permanent && b.timer.raw() > 1;
            const bool skip_periodic = b.born == tick_ && !b.permanent && b.timer.raw() > 1;
            if (!b.dis_roots.empty()) {
                EffectContext dctx;
                dctx.source = b.fx_caster;
                dctx.target = u.id;
                dctx.holder = u.id;
                dctx.origin = b.fx_origin;
                dctx.sx = dctx.tx = u.x;
                dctx.sy = dctx.ty = u.y;
                b.disabled = false;
                for (const std::uint16_t r : b.dis_roots)
                    if (b.dis_ops[r].owner_need >= 0 ? !owner_need_met(u, b.dis_ops[r]) : !validator_passes(b.dis_ops, r, dctx))
                        b.disabled = true;
            }
            b.disabled = b.disabled || b.switched_off;
            if (!b.permanent && !(b.disabled && !b.update_disabled) && !skip_duration) b.timer = b.timer - clock;
            if (b.ctrl_orig_owner != -2) {
                if (b.ctrl_caster >= units_.size() || !units_[b.ctrl_caster].alive) b.timer = Fixed();
                if (b.timer.raw() <= 0 && u.alive) ScriptAccess::change_owner(*this, u, b.ctrl_orig_owner, true);
            }
            if (b.lift && b.timer.raw() <= 0 && u.alive) lift_expired(u, b);
            if (!b.permanent && b.timer.raw() <= 0 && b.atk_speed_mult.raw() > 0 &&
                b.atk_speed_mult.raw() != Fixed::from_int(1).raw()) {
                u.atk_speed_mult = u.atk_speed_mult / b.atk_speed_mult;
                b.atk_speed_mult = Fixed::from_int(1);
            }
            if (!b.permanent && b.timer.raw() <= 0) behavior_stats_end(u, b);
            if (b.dmg_per_tick.raw() > 0 && b.dmg_period.raw() > 0 && u.alive && b.fx_periodic == kNoEffect && !skip_periodic && !b.switched_off) {
                b.dmg_timer = b.dmg_timer - clock;
                if (b.dmg_timer.raw() <= 0) {
                    b.dmg_timer = b.dmg_period;
                    apply_spell_damage(u.id, b.dmg_per_tick, kNoTarget, Fixed::from_int(1));
                }
            }
            const bool expiry_tick = !b.permanent && b.ctrl_orig_owner == -2;
            static const bool kBlindTickOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
            if (!b.disabled && b.fx_periodic != kNoEffect && b.fx_period.raw() > 0 && u.alive && !skip_periodic &&
                (b.timer.raw() > 0 || expiry_tick || (b.permanent && !kBlindTickOld))) {
                b.fx_timer = b.fx_timer - clock;
                if (b.fx_timer.raw() <= 0) {
                    b.fx_timer = b.fx_timer + b.fx_period;
                    effect_state_.behavior_fx.push_back({b.fx_periodic, u.id, b.fx_caster, b.fx_origin, b.fx_px, b.fx_py, b.fx_has_point, b.fx_frame_tag, false, {}, {}, b.fx_marker});
                }
            }
            if (!b.rv_roots.empty() && (b.permanent || b.timer.raw() > 0)) {
                EffectContext rctx;
                rctx.source = b.fx_caster;
                rctx.target = u.id;
                rctx.origin = b.fx_origin;
                rctx.sx = rctx.tx = u.x;
                rctx.sy = rctx.ty = u.y;
                rctx.frames[0] = b.rv_frames[0];
                rctx.frames[1] = b.rv_frames[1];
                for (const std::uint16_t r : b.rv_roots)
                    if (!validator_passes(b.rv_ops, r, rctx)) {
                        b.timer = Fixed();
                        b.permanent = false;
                        b.stripped = true;
                        static const bool kStripOld = std::getenv("OMC_REMOVE_VALIDATOR_END_OLD") != nullptr;
                        if (!kStripOld) end_behavior(u, b);
                        break;
                    }
            }
            if (!b.permanent && b.timer.raw() <= 0 && !b.stripped && b.fx_expire != kNoEffect)
                effect_state_.behavior_fx.push_back({b.fx_expire, u.id, b.fx_caster, b.fx_origin, b.fx_px, b.fx_py, b.fx_has_point});
            if (!b.permanent && b.timer.raw() <= 0) behavior_stats_end(u, b);
            if (!b.permanent && b.timer.raw() <= 0) queue_behavior_final(u, b);
        }
        u.behaviors.erase(
            std::remove_if(u.behaviors.begin(), u.behaviors.end(),
                           [](const BehaviorInstance& b) {
                               return !b.permanent && b.timer.raw() <= 0;
                           }),
            u.behaviors.end());
        sync_innate_stats(u);
        grid_touch(u);
    }
    sync_shields_max(u);

    if (u.buff_timer.raw() > 0) {
        u.buff_timer = u.buff_timer - dt;
        if (u.buff_timer.raw() <= 0) {
            u.buff_timer = Fixed();
            u.wpn_damage = u.wpn_damage - u.buff_damage;
            u.buff_damage = Fixed();
        }
    }

    if (u.lift_h.raw() > 0) {
        bool held = false;
        for (const BehaviorInstance& lb : u.behaviors)
            if (lb.lift && lb.timer.raw() > 0) held = true;
        u.lift_held = held && u.alive;
        if (held && u.alive) {
            u.lift_hold_t = u.lift_hold_t + dt;
            if (u.lift_up.raw() > 0) {
                u.lift_ramp = u.lift_ramp + dt / u.lift_up;
                if (u.lift_ramp > Fixed::from_int(1)) u.lift_ramp = Fixed::from_int(1);
            } else {
                u.lift_ramp = Fixed::from_int(1);
            }
        } else if (u.lift_ramp.raw() > 0 && u.lift_down.raw() > 0) {
            u.lift_ramp = u.lift_ramp - dt / u.lift_down;
            if (u.lift_ramp.raw() < 0) u.lift_ramp = Fixed();
        } else {
            u.lift_ramp = Fixed();
        }
        if (u.lift_ramp.raw() <= 0 && !held) u.lift_h = Fixed();
    }

    if (behavior_stunned(u) || u.script_paused) return false;
    return true;
}

struct World::UnitOrders {
    World& world;
    Unit& u;
    const Fixed dt;

    void drop() { u.orders.erase(u.orders.begin()); }

    void gather() {
        const Order& go = u.orders.front();
        const bool own_target_ok = u.gather_target < world.units_.size() &&
                                   world.units_[u.gather_target].alive &&
                                   world.units_[u.gather_target].resource_left > 0;
        if (!own_target_ok && go.target < world.units_.size() && world.units_[go.target].resource_left > 0)
            u.gather_target = go.target;
        world.step_gather(u, dt);
    }

    void unload() {
        if (u.speed.raw() > 0 && u.unload_ring < 0 && u.orders.front().target != u.id) {
            const Order& uo = u.orders.front();
            const Fixed ux = uo.tx - u.x, uy = uo.ty - u.y;
            if (ux * ux + uy * uy > Fixed::from_ratio(1, 64) && !world.move_unit_toward(u, uo.tx, uo.ty, world.move_step(u, dt)))
                return;
        }
        if (u.unload_period.raw() <= 0) {
            world.unload_all(u.id);
            return drop();
        }
        if (u.unload_ring < 0) {
            u.unload_ring = 0;
            u.unload_timer = u.unload_initial_delay + dt;
        }
        u.unload_timer = u.unload_timer - dt;
        if (u.unload_timer.raw() <= 0) {
            if (world.unload_next(u.id, u.unload_ring) != kNoTarget) {
                ++u.unload_ring;
                u.unload_timer = u.unload_timer + u.unload_period;
            }
            if (world.cargo_used(u.id) <= 0) {
                u.unload_ring = -1;
                u.unload_timer = Fixed();
                drop();
            }
        }
    }

    void take_aboard(Unit& p) {
        static const bool kLoadBrakeOld = std::getenv("OMC_LOAD_BRAKE_OLD") != nullptr;
        const Fixed reach = u.radius + p.radius + u.load_range;
        if (p.loaded || p.cargo_size <= 0) {
            drop();
        } else if (in_board_reach(u, p)) {
            world.load_unit(u.id, p.id);
            if (p.loaded) p.orders.clear();
            drop();
        } else {
            Fixed brake = Fixed::from_raw(-1);
            if (!kLoadBrakeOld) {
                const Fixed gap = isqrt(dist2(u, p)) - reach;
                brake = gap.raw() > 0 ? gap : Fixed();
            }
            world.move_unit_toward(u, p.x, p.y, world.move_step(u, dt, brake));
        }
    }

    void go_aboard(const Unit& t) {
        if (in_board_reach(t, u) || within_reach(world.nav_, u, t, Fixed())) {
            world.load_unit(t.id, u.id);
            drop();
        } else {
            world.move_unit_toward(u, t.x, t.y, world.move_step(u, dt));
        }
    }

    void load() {
        static const bool kLoadGuardOld = std::getenv("OMC_LOAD_GUARD_OLD") != nullptr;
        if (world.rules_.leash && !kLoadGuardOld) u.guarding = false;
        const uint32_t tid = u.orders.front().target;
        if (tid >= world.units_.size() || !world.units_[tid].alive) return drop();
        if (world.units_[tid].cargo_space > 0) return go_aboard(world.units_[tid]);
        if (u.cargo_space > 0) return take_aboard(world.units_[tid]);
        drop();
    }

    void end_repair() {
        drop();
        u.repair_life = Fixed();
        u.repair_paid_m = u.repair_paid_g = 0;
    }

    void repair() {
        const uint32_t tid = u.orders.front().target;
        if (!world.repair_target_ok(u.id, tid)) return end_repair();
        Unit& t = world.units_[tid];
        const Fixed reach = u.radius + t.radius + Fixed::from_ratio(1, 4);
        if (!within_reach(world.nav_, u, t, reach)) {
            world.move_unit_toward(u, t.x, t.y, world.move_step(u, dt));
            return;
        }
        const Fixed quicker = world.worker_research(u).repair_time;
        Fixed heal = (t.hp_max / (quicker == Fixed::from_int(1) ? t.repair_time : t.repair_time * quicker)) * dt;
        if (heal > t.hp_max - t.hp) heal = t.hp_max - t.hp;
        const Fixed life = u.repair_life + heal;
        auto owed = [&](int32_t cost) {
            const int64_t num = int64_t(life.raw()) * cost, den = int64_t(t.hp_max.raw()) * 4;
            return den > 0 ? int32_t((num + den - 1) / den) : 0;
        };
        const int32_t need_m = owed(t.cost_minerals) - u.repair_paid_m, need_g = owed(t.cost_gas) - u.repair_paid_g;
        Player& pl = world.player(u.player);
        if (need_m > pl.minerals || need_g > pl.gas) return;
        pl.minerals -= need_m;
        pl.gas -= need_g;
        u.repair_paid_m += need_m;
        u.repair_paid_g += need_g;
        u.repair_life = life;
        world.last_progress_tick_ = world.tick_;
        t.hp = t.hp + heal;
        if (t.hp >= t.hp_max) {
            t.hp = t.hp_max;
            end_repair();
        }
    }

    bool obey() {
        if (!u.orders.empty() && u.orders.front().type == OrderType::Deferred) {
            world.deferred_fired_.emplace_back(u.id, u.orders.front());
            drop();
            return true;
        }
        if (!u.orders.empty() && u.orders.front().type == OrderType::Gather) {
            gather();
            return true;
        }
        if (!u.orders.empty() && u.orders.front().type == OrderType::Cast) {
            world.step_cast(u, dt);
            return true;
        }
        if (!u.orders.empty() && u.orders.front().type == OrderType::Unload) {
            unload();
            return true;
        }
        if (u.unload_ring >= 0) {
            u.unload_ring = -1;
            u.unload_timer = Fixed();
        }
        if (!u.orders.empty() && u.orders.front().type == OrderType::Load) {
            load();
            return true;
        }
        if (!u.orders.empty() && u.orders.front().type == OrderType::Repair) {
            repair();
            return true;
        }
        return false;
    }

    void wander() {
        if (u.wander_timer.raw() > 0) {
            u.wander_timer = u.wander_timer - dt;
        } else {
            if (!u.wander_home_set || !u.wander_leash) {
                u.wander_ox = u.x;
                u.wander_oy = u.y;
                u.wander_home_set = true;
            }
            Fixed dx, dy;
            for (int tries = 0; tries < 8; ++tries) {
                dx = u.wander_range * Fixed::from_ratio(int(world.rng_.below(2001)) - 1000, 1000);
                dy = u.wander_range * Fixed::from_ratio(int(world.rng_.below(2001)) - 1000, 1000);
                if (dx * dx + dy * dy <= u.wander_range * u.wander_range) break;
                if (tries == 7) { dx = dx * Fixed::from_ratio(7, 10); dy = dy * Fixed::from_ratio(7, 10); }
            }
            if (!u.mover_requires_creep || !world.creep_.has_sources() ||
                world.creep_.is_creep(u.wander_ox + dx, u.wander_oy + dy))
                world.issue(u.id, Order{OrderType::Move, u.wander_ox + dx, u.wander_oy + dy}, false, false);
            u.wander_timer = u.wander_delay;
        }
    }

    void wither_off_creep() {
        if (world.creep_.creep_near(u.x, u.y, u.radius)) {
            u.offcreep_timer = u.offcreep_period;
        } else if ((u.offcreep_timer = u.offcreep_timer - dt).raw() <= 0) {
            u.offcreep_timer = u.offcreep_timer + u.offcreep_period;
            u.hp = u.hp - u.offcreep_amount;
            if (u.hp.raw() <= 0) {
                u.hp = Fixed();
                u.alive = false;
            }
        }
    }

    void cool_down() {
        if (u.cooldown.raw() > 0) {
            u.cooldown = u.cooldown - dt;
            u.cd_carry = Fixed();
            if (u.cooldown.raw() < 0) {
                u.cd_carry = Fixed() - u.cooldown;
                u.cooldown = Fixed();
            }
        } else {
            u.cd_carry = Fixed();
        }
        if (u.wpn2_cooldown.raw() > 0) {
            u.wpn2_cooldown = u.wpn2_cooldown - dt;
            if (u.wpn2_cooldown.raw() < 0) u.wpn2_cooldown = Fixed();
        }
        if (u.backswing_timer.raw() > 0) {
            u.backswing_timer = u.backswing_timer - dt;
            if (u.backswing_timer.raw() < 0) u.backswing_timer = Fixed();
        }
    }

    bool run() {
        if (obey()) return false;
        if (unit_timers_old()) world.step_unit_timers(u, dt);
        if (u.death_off_creep.raw() >= 0 && u.alive && world.creep_.has_sources() &&
            !world.creep_.creep_near(u.x, u.y, u.death_off_creep)) {
            u.hp = Fixed();
            u.alive = false;
        }
        if (u.lift_lock.raw() > 0) {
            u.lift_lock = u.lift_lock - dt;
            if (u.lift_lock.raw() < 0) u.lift_lock = Fixed();
        }
        if (u.relocate_addon != 0) world.step_relocate_addon(u);
        if (u.lift_t < u.lift_rise_delay + u.lift_rise) u.lift_t = u.lift_t + dt;
        if (u.wander_range.raw() > 0 && u.alive && u.orders.empty() && !u.constructing) {
            const bool conjoined = u.spawn_parent != kNoTarget && u.spawn_parent < world.units_.size() &&
                                   world.units_[u.spawn_parent].alive;
            if (!conjoined) wander();
        }
        if (u.offcreep_period.raw() > 0 && u.alive && !u.constructing && world.creep_.has_sources()) wither_off_creep();
        u.from_rest = u.cur_speed.raw() == 0;
        cool_down();
        return true;
    }
};

static bool walks_behind(const Unit& r, const Unit& u, const Order& o) {
    static const bool kCrowdBehindOld = std::getenv("OMC_LONE_CROWD_BEHIND_OLD") != nullptr;
    if (kCrowdBehindOld || r.radius >= u.radius) return false;
    const Fixed rx = o.tx - r.x, ry = o.ty - r.y, ux = o.tx - u.x, uy = o.ty - u.y;
    return rx * rx + ry * ry > ux * ux + uy * uy;
}

static bool walks_to_root(const Unit& u) {
    static const bool kRootCrowdOld = std::getenv("OMC_ROOT_CROWD_OLD") != nullptr;
    return !kRootCrowdOld && u.orders_held;
}

static bool goes_past(const Order& o, const Unit& u, const Unit& r) {
    return o.insists && r.radius < u.radius;
}

static bool passes_queued_point(const Unit& u, Fixed left, Fixed dt) {
    static const bool kQueuedPassOld = std::getenv("OMC_QUEUED_PASS_OLD") != nullptr;
    return !kQueuedPassOld && u.orders.size() > 1 && u.lone_ticks > 0 && left <= (u.cur_speed.raw() > 0 ? u.cur_speed : u.speed) * dt;
}

static int patience_at_point(const NavGrid& nav, const Unit& u, const Order& o) {
    static const bool kClosedPointOld = std::getenv("OMC_QUEUED_CLOSED_POINT_OLD") != nullptr;
    return !kClosedPointOld && u.orders.size() > 1 && nav.is_blocked(o.tx, o.ty) ? 2 : 8;
}

static int patience_of_stall(const NavGrid& nav, const Unit& u, const Order& o) {
    static const bool kQueuedStallOld = std::getenv("OMC_QUEUED_STALL_OLD") != nullptr;
    return !kQueuedStallOld && u.orders.size() > 1 && u.path_next >= u.path.size() && (u.path_partial || nav.is_blocked(o.tx, o.ty)) ? 2 : 16;
}

static bool jams_with_others(const std::vector<Unit>& units, const Unit& u, Fixed left) {
    static const bool kCrowdOld = std::getenv("OMC_STALL_IN_CROWD_OLD") != nullptr;
    if (kCrowdOld || u.flying || left <= u.radius * Fixed::from_int(10)) return false;
    return std::any_of(units.begin(), units.end(), [&](const Unit& r) {
        if (r.id == u.id || !r.alive || r.loaded || r.flying || r.burrowed || r.orders.empty() || r.orders.front().type == OrderType::HoldPosition || r.speed.raw() <= 0) return false;
        const Fixed dx = r.x - u.x, dy = r.y - u.y, touch = u.radius + r.radius + Fixed::from_ratio(4, 64);
        return dx * dx + dy * dy <= touch * touch;
    });
}

static bool has_way_left(const std::vector<Unit>& units, Unit& u, Fixed left) {
    static const bool kLongerWayOld = std::getenv("OMC_STALL_LONGER_WAY_OLD") != nullptr;
    if (u.path_next >= u.path.size()) return false;
    if ((kLongerWayOld || left <= u.stall_dist + Fixed::from_int(1)) && !jams_with_others(units, u, left)) return false;
    u.stall_dist = left;
    u.stall_ticks = 1;
    return true;
}

bool ScriptAccess::turn_in_place(World& world, Unit& u, Fixed x, Fixed y) {
    if (u.script_state(kScriptTurnSuppressed) || (x == u.x && y == u.y)) return true;
    const Fixed want = fixed_atan2(y - u.y, x - u.x), before = u.facing;
    world.advance_turn(u, x, y);
    if (!world.rules_.turn_limit || u.facing == before) u.facing = want;
    return u.facing == want;
}

bool ScriptAccess::turning_in_place(World& world, Unit& u) {
    while (!u.orders.empty() && u.orders.front().type == OrderType::Move && u.orders.front().phase == kTurnInPlace) {
        if (!turn_in_place(world, u, u.orders.front().tx, u.orders.front().ty)) return true;
        u.orders.erase(u.orders.begin());
    }
    return false;
}

void World::step_unit_queue(Unit& u, Fixed dt) {
    while (!ScriptAccess::turning_in_place(*this, u) && !u.orders.empty()) {
        Order& o = u.orders.front();
        bool done = false;
        if (o.type == OrderType::Attack)
            done = (o.target >= units_.size() || !units_[o.target].alive || RuleAccess::weapon_kept_off(*this, u, units_[o.target]) ||
                    units_[o.target].no_target());
        else if (o.type == OrderType::Move || o.type == OrderType::AttackMove) {
            Fixed dx = o.tx - u.x, dy = o.ty - u.y;
            const bool lone = !o.on_point && o.lone && o.type == OrderType::Move && !o.contact;
            const Fixed near = arrival_near(u);
            done = o.on_point ? (dx * dx + dy * dy) <= Fixed::from_ratio(1, 64) * Fixed::from_ratio(1, 64)
                   : lone ? (dx.raw() == 0 && dy.raw() == 0) : (dx * dx + dy * dy) <= near * near;
            static const bool kExactUnderflowOld = std::getenv("OMC_EXACT_ARRIVAL_UNDERFLOW_OLD") != nullptr;
            if (!done && !kExactUnderflowOld && o.exact_arrival && !o.on_point && !lone)
                done = isqrt(dx * dx + dy * dy) - near < Fixed::from_raw(3);
            if (lone && !done && rules_.separation && !u.flying && !u.burrowed && dx * dx + dy * dy <= near * near) {
                static const bool kLoneCrowdOld = std::getenv("OMC_LONE_CROWD_OLD") != nullptr;
                if (!kLoneCrowdOld)
                    for (const Unit& r : units_) {
                        if (r.id == u.id || !r.alive || r.flying || r.burrowed || r.orders.empty()) continue;
                        if (!are_allied(r.player, u.player)) continue;
                        const Order& ro = r.orders.front();
                        if (ro.type != o.type || !(ro.tx == o.tx) || !(ro.ty == o.ty) || walks_behind(r, u, o)) continue;
                        const Fixed cx = r.x - u.x, cy = r.y - u.y, touch = u.radius + r.radius + Fixed::from_ratio(4, 64);
                        if (cx * cx + cy * cy <= touch * touch) { done = true; break; }
                    }
            }
            if (lone && !done) {
                const Fixed d = isqrt(dx * dx + dy * dy);
                if (done = passes_queued_point(u, d, dt); d > near) {
                    u.lone_ticks = 0;
                } else if (u.lone_ticks == 0 || d + Fixed::from_ratio(1, 64) < u.lone_best) {
                    u.lone_best = d;
                    u.lone_ticks = 1;
                } else {
                    if (u.lone_ticks < 0xFFFF) ++u.lone_ticks;
                    if (u.lone_ticks >= patience_at_point(nav_, u, o)) done = true;
                }
            }
            if (o.contact && o.type == OrderType::Move)
                done = done || o.target >= units_.size() || !units_[o.target].alive ||
                       ((!rules_.smart_lowered_open || !units_[o.target].lowered) &&
                        footprint_gap(units_[o.target], u.x, u.y) <= u.radius);
            static const bool kStallAnyGrid = std::getenv("OMC_STALL_ANY_GRID_OLD") != nullptr;
            int ocx = 0, ocy = 0;
            if (rules_.stall_path_progress) nav_.to_cell(o.tx, o.ty, ocx, ocy);
            const bool planned = u.path_rev == nav_.revision() && u.path_gx == ocx && u.path_gy == ocy;
            const bool engaged = rules_.stall_engaged_hold && o.type == OrderType::AttackMove &&
                                 (u.target != kNoTarget || u.cooldown.raw() > 0 || u.backswing_timer.raw() > 0);
            if (engaged) u.stall_ticks = 0;
            if (!done && !engaged && nav_.configured() && (kStallAnyGrid || nav_.has_blocked()) && (!rules_.stall_path_progress || planned)) {
                Fixed d = isqrt(dx * dx + dy * dy);
                if (rules_.stall_path_progress && u.path_next < u.path.size()) {
                    Fixed px = u.x, py = u.y, left;
                    for (std::size_t k = u.path_next; k < u.path.size(); ++k) {
                        const Fixed sx = u.path[k].x - px, sy = u.path[k].y - py;
                        left = left + isqrt(sx * sx + sy * sy);
                        px = u.path[k].x;
                        py = u.path[k].y;
                    }
                    d = left;
                }
                if (u.stall_ticks == 0 || u.stall_gx != o.tx || u.stall_gy != o.ty) {
                    u.stall_gx = o.tx;
                    u.stall_gy = o.ty;
                    u.stall_dist = d;
                    u.stall_ticks = 1;
                } else if (d + Fixed::from_ratio(1, 64) < u.stall_dist) {
                    u.stall_dist = d;
                    u.stall_ticks = 1;
                } else {
                    if (u.stall_ticks < 0xFFFF) ++u.stall_ticks;
                    if (u.stall_ticks >= patience_of_stall(nav_, u, o) && (nav_.is_blocked(o.tx, o.ty) || (rules_.stall_unreachable && u.path_partial))) done = !has_way_left(units_, u, d);
                }
            }
            bool chain = false;
            const Fixed my_d2 = dx * dx + dy * dy;
            if (!done && !walks_to_root(u) && rules_.separation && !u.flying && !u.burrowed) {
                if (scratch_.crowd_max_tick != tick_) {
                    scratch_.crowd_max_radius = Fixed();
                    for (const Unit& r : units_)
                        if (r.alive && !r.flying && r.radius > scratch_.crowd_max_radius) scratch_.crowd_max_radius = r.radius;
                    scratch_.crowd_max_tick = tick_;
                }
                const Fixed pair = u.radius + scratch_.crowd_max_radius;
                const Fixed reach = pair * Fixed::from_int(5) + Fixed::from_ratio(8, 64);
                if (my_d2 <= reach * reach)
                for (const Unit& r : units_) {
                    if (r.id == u.id || !r.alive || r.flying || r.burrowed || r.speed.raw() == 0) continue;
                    if (!r.orders.empty() || r.moved_this_tick || !are_allied(r.player, u.player) || goes_past(o, u, r)) continue;
                    if (rules_.rest_push_collide && u.collide_flags != 0 && r.collide_flags != 0 && (u.collide_flags & r.collide_flags) == 0) continue;
                    if (!r.arrived || !(r.arrive_x == o.tx) || !(r.arrive_y == o.ty)) continue;
                    const Fixed rx = o.tx - r.x, ry = o.ty - r.y;
                    if (rx * rx + ry * ry >= my_d2) continue;
                    const Fixed blob = (u.radius + r.radius) * Fixed::from_int(4);
                    if (rx * rx + ry * ry > blob * blob) continue;
                    const Fixed cx = r.x - u.x, cy = r.y - u.y;
                    const Fixed touch = u.radius + r.radius + Fixed::from_ratio(4, 64);
                    if (cx * cx + cy * cy <= touch * touch) { chain = true; break; }
                }
            }
            if (!chain) {
                u.chain_ticks = 0;
            } else {
                bool tight = rules_.crowd_chain_wait > 0 && nav_.configured() && nav_.has_blocked();
                if (tight) {
                    int qx = 0, qy = 0;
                    nav_.to_cell(u.x, u.y, qx, qy);
                    tight = nav_.clearance(qx, qy) < u.radius * Fixed::from_int(2) + Fixed::from_int(1);
                }
                if (!tight) done = true;
            }
            if (chain && !done) {
                const Fixed d = isqrt(my_d2);
                if (u.chain_ticks == 0 || d + Fixed::from_ratio(1, 64) < u.chain_best) {
                    u.chain_best = d;
                    u.chain_ticks = 1;
                } else if (u.chain_ticks < 0xFFFF) {
                    ++u.chain_ticks;
                }
                if (u.chain_ticks >= rules_.crowd_chain_wait) done = true;
            }
            static const bool kGoalPressStop = std::getenv("OMC_SEP_NO_GOAL_PRESS") == nullptr;
            if (kGoalPressStop && !done && !walks_to_root(u) && rules_.separation && !u.flying && !u.burrowed && !collision_suppressed(u)) {
                const Fixed left = isqrt(dx * dx + dy * dy) - u.speed * dt;
                if (left <= arrival_near(u))
                    for (const Unit& r : units_) {
                        if (r.id == u.id || !r.alive || r.flying || r.burrowed || r.speed.raw() == 0) continue;
                            if (!r.orders.empty() || !are_allied(r.player, u.player) || collision_suppressed(r) || goes_past(o, u, r)) continue;
                        if (rules_.rest_push_collide && u.collide_flags != 0 && r.collide_flags != 0 && (u.collide_flags & r.collide_flags) == 0) continue;
                        if (r.arrived && r.arrive_x == o.tx && r.arrive_y == o.ty) continue;
                        const Fixed reach = u.radius + r.radius - kContactSlack;
                        const Fixed gx = o.tx - r.x, gy = o.ty - r.y;
                        if (gx * gx + gy * gy >= reach * reach) continue;
                        const Fixed cx = r.x - u.x, cy = r.y - u.y, touch = u.radius + r.radius + Fixed::from_ratio(4, 64);
                        if (cx * cx + cy * cy <= touch * touch) { done = true; break; }
                    }
            }
        }
        if (!done) break;
        u.stall_ticks = 0;
        u.chain_ticks = 0;
        u.lone_ticks = 0;
        if (o.type == OrderType::Move || o.type == OrderType::AttackMove) {
            u.arrived = true;
            u.arrive_x = o.tx;
            u.arrive_y = o.ty;
        }
        u.orders.erase(u.orders.begin());
    }
}

struct World::Engage {
    World& world;
    Unit& u;
    const Fixed dt;
    uint32_t atk = kNoTarget;
    bool can_move = true, has_dest = false, to_place = false;
    Fixed dx_dest{}, dy_dest{};

    struct Weapon {
        Fixed dmg, per, rng, min;
        uint32_t battr;
        Fixed bamt, dp, bs, ps;
        int hits;
        Fixed ar, arc, rd0, rd1;
        std::uint8_t slot;
        bool can_hit_plane;
    };

    void flee() {
        bool threat_ok = false;
        if (u.flee_from < world.units_.size()) {
            const Unit& e = world.units_[u.flee_from];
            if (e.alive && e.player >= 0 && e.player != u.player && e.hp.raw() > 0 && !e.loaded &&
                !e.burrowed && !e.cloaked_effective() &&
                (u.sight.raw() <= 0 || dist2(u, e) <= sq(unit_sight(u, u.sight))))
                threat_ok = true;
        }
        if (threat_ok) {
            const Unit& e = world.units_[u.flee_from];
            Fixed away_x = u.x - e.x, away_y = u.y - e.y;
            if (away_x.raw() == 0 && away_y.raw() == 0) away_x = Fixed::from_int(1);
            u.orders.push_back(Order{OrderType::Move, u.x + away_x, u.y + away_y, kNoTarget});
            u.ever_ordered = true;
        } else {
            u.flee_from = kNoTarget;
        }
    }

    void go_to(Fixed x, Fixed y) {
        has_dest = true;
        dx_dest = x;
        dy_dest = y;
    }

    void patrol() {
        atk = world.acquire_target(u, u.acquire_range);
        if (atk != kNoTarget) return;
        Order& o = u.orders.front();
        const Fixed ddx = o.tx - u.x, ddy = o.ty - u.y;
        const bool lone_turn = o.lone;
        Fixed near = lone_turn ? Fixed::from_raw(Fixed::kOne / 64) : u.radius + Fixed::from_ratio(1, 8);
        bool skip = false;
        static const bool kPatrolSkipOld = std::getenv("OMC_PATROL_SKIP_OLD") != nullptr;
        if (lone_turn && !kPatrolSkipOld) {
            Fixed v = world.top_speed(u);
            if (world.rules_.acceleration && u.accel.raw() > 0 && u.cur_speed + u.accel * dt < v) v = u.cur_speed + u.accel * dt;
            const Fixed reach = v * dt;
            if (reach > near) {
                near = reach;
                skip = true;
            }
        }
        if (skip ? ddx * ddx + ddy * ddy < near * near : ddx * ddx + ddy * ddy <= near * near) {
            const Fixed sx = o.tx, sy = o.ty;
            o.tx = o.px; o.ty = o.py;
            o.px = sx; o.py = sy;
            if (skip && !u.script_state(kScriptTurnSuppressed) && (o.tx != u.x || o.ty != u.y)) u.facing = fixed_atan2(o.ty - u.y, o.tx - u.x);
        }
        go_to(o.tx, o.ty);
    }

    void hold_guard_place() {
        if (!u.guarding) {
            bool keep = false;
            if (u.guard_set && world.rules_.leash_reset.raw() > 0) {
                const Fixed kx = u.x - u.guard_x, ky = u.y - u.guard_y;
                keep = kx * kx + ky * ky <= world.rules_.leash_reset * world.rules_.leash_reset;
            }
            if (!keep) { u.guard_x = u.x; u.guard_y = u.y; }
            u.guard_set = true;
            u.guarding = true;
        }
        if (u.stop_slide && u.cur_speed.raw() > 0 && !glide_guard_old()) {
            u.guard_x = u.x;
            u.guard_y = u.y;
        }
    }

    void leash() {
        if (atk != kNoTarget && beyond_leash(atk)) atk = kNoTarget;
        if (atk != kNoTarget || (u.land_pending && !guard_place_old())) return;
        const Fixed hx = u.guard_x - u.x, hy = u.guard_y - u.y;
        const Fixed slack = u.radius + Fixed::from_ratio(1, 8);
        const bool near = hx * hx + hy * hy <= slack * slack;
        if (near && ((!u.flying && u.cur_speed.raw() <= 0) || !guard_place_free())) return;
        to_place = near;
        static const bool kHealGuardOld = std::getenv("OMC_HEAL_GUARD_OLD") != nullptr;
        if (!kHealGuardOld && (world.is_healing(u.id) || (world.rules_.autocast_holds && world.rules_.autocast_holds(u.id)))) return;
        go_to(u.guard_x, u.guard_y);
    }

    static bool guard_place_old() {
        static const bool old = std::getenv("OMC_GUARD_PLACE_OLD") != nullptr;
        return old;
    }

    bool guard_place_free() const {
        if (guard_place_old() || !world.grid_live_ || (u.x == u.guard_x && u.y == u.guard_y)) return false;
        const Fixed half = sep_of(u) + world.grid_max_radius_;
        return !world.grid_.any_in(u.guard_x - half, u.guard_y - half, u.guard_x + half, u.guard_y + half, [&](uint32_t id) {
            const Unit& o = world.units_[id];
            if (id == u.id || !o.alive || o.hidden || o.loaded || o.flying != u.flying) return false;
            const Fixed dx = o.x - u.guard_x, dy = o.y - u.guard_y;
            return dx * dx + dy * dy < sq(sep_of(u) + sep_of(o));
        });
    }

    void idle() {
        static const bool kAcquireLevelOld = std::getenv("OMC_ACQUIRE_LEVEL_OLD") != nullptr;
        if (u.is_worker || u.flees_when_attacked || (u.idle_hold && !kAcquireLevelOld)) return;
        static const bool kIdleWakeOld = std::getenv("OMC_IDLE_WAKE_OLD") != nullptr;
        const bool woke = !kIdleWakeOld && u.idle_seen != world.tick_ - 1;
        u.idle_seen = world.tick_;
        static const bool kChoiceOld = std::getenv("OMC_PRIORITY_REACH_OLD") != nullptr;
        if (world.rules_.leash) hold_guard_place();
        atk = u.target == kNoTarget && !woke && !world.scan_due(u.id, world.tick_) ? kNoTarget : world.acquire_target(u, u.acquire_range, world.rules_.leash && !kChoiceOld);
        if (atk != kNoTarget && world.rules_.autocast_first && world.rules_.autocast_first(u.id)) atk = kNoTarget;
        if (world.rules_.leash) leash();
    }

    bool answers_call() const {
        static const bool old = std::getenv("OMC_HELP_LEASH_OLD") != nullptr;
        return !old && world.rules_.leash && u.guarding && u.guard_set && !u.orders.empty() && u.orders.front().type == OrderType::Attack && u.orders.front().called;
    }

    bool beyond_leash(uint32_t at) const { return RuleAccess::beyond_leash(world, u, world.units_[at]); }

    void choose_goal() {
        if (answers_call() && u.orders.front().target < world.units_.size() && beyond_leash(u.orders.front().target)) {
            u.orders.erase(u.orders.begin());
            u.path.clear();
            u.path_next = 0;
        }
        switch (u.orders.empty() ? OrderType::Idle : u.orders.front().type) {
            case OrderType::Move:
                if (u.orders.front().phase == kTurnInPlace) break;
                go_to(u.orders.front().tx, u.orders.front().ty);
                break;
            case OrderType::Attack:
                atk = u.orders.front().target;
                break;
            case OrderType::HoldPosition:
                can_move = false;
                atk = world.acquire_target(u, u.acquire_range);
                break;
            case OrderType::AttackMove:
                atk = world.acquire_target(u, u.acquire_range);
                if (atk == kNoTarget || (world.rules_.fwm && u.fire_while_moving)) go_to(u.orders.front().tx, u.orders.front().ty);
                break;
            case OrderType::Patrol:
                patrol();
                break;
            case OrderType::Idle:
            default:
                idle();
                break;
        }
    }

    void apply_limits() {
        if (world.rules_.leash && !u.orders.empty() && !answers_call()) u.guarding = false;

        if (u.hold_fire) atk = kNoTarget;
        if (u.channel_lock.raw() > 0) atk = kNoTarget;

        if (behavior_rooted(u) || u.script_state(kScriptMoveSuppressed)) can_move = false;
        if (world.rules_.backswing && u.backswing_timer.raw() > 0) can_move = false;
        if (world.rules_.backswing && (u.windup_timer.raw() > 0 || u.free_shot.timer.raw() > 0) && !(world.rules_.fwm && u.fire_while_moving)) can_move = false;
        if (u.burrowed) can_move = false;
    }

    Weapon pick_weapon(const Unit& tgt) const {
        const uint32_t plane_bit = tgt.flying ? 2u : 1u;
        const bool w1_cov = !world.weapon_disabled(u, u.wpn_tag) && (u.wpn_target_filter & plane_bit) != 0;
        const bool w2_cov = !world.weapon_disabled(u, u.wpn2_tag) && u.wpn2_damage.raw() > 0 &&
                            (u.wpn2_target_filter & plane_bit) != 0;
        const bool can_hit_plane = w1_cov || w2_cov;
        if (w2_cov && (!w1_cov || u.wpn2_range > u.wpn_range))
            return {u.wpn2_damage, u.wpn2_period, u.wpn2_range, u.wpn2_min_range, u.wpn2_bonus_attr, u.wpn2_bonus_amount,
                    u.wpn2_damage_point, u.wpn2_backswing, u.wpn2_projectile_speed, u.wpn2_hits, u.wpn2_armor_reduction,
                    u.wpn2_fire_arc, u.wpn2_random_delay_min, u.wpn2_random_delay_max, 1, can_hit_plane};
        return {u.wpn_damage, u.wpn_period, u.wpn_range, u.wpn_min_range, u.wpn_bonus_attr, u.wpn_bonus_amount,
                u.wpn_damage_point, u.wpn_backswing, u.wpn_projectile_speed, u.wpn_hits, u.wpn_armor_reduction,
                u.wpn_fire_arc, u.wpn_random_delay_min, u.wpn_random_delay_max, 0, can_hit_plane};
    }

    bool reaches(const Unit& tgt, const Weapon& w, Fixed d2) const {
        const Fixed eff_rng = RuleAccess::fire_range(world, u, w.slot == 1);
        Fixed reach = eff_rng + u.radius + tgt.radius;
        const bool zone_ok =
            u.zone_radius.raw() <= 0 ||
            (!tgt.flying && (tgt.x - u.zone_x) * (tgt.x - u.zone_x) +
                                    (tgt.y - u.zone_y) * (tgt.y - u.zone_y) <=
                                u.zone_radius * u.zone_radius);
        const Fixed w_min_reach = w.min + u.radius + tgt.radius;
        const bool min_ok = w.min.raw() <= 0 ||
                            (world.min_range_by_footprint(tgt) ? world.footprint_gap(tgt, u.x, u.y) >= w.min + u.radius
                                                         : d2 >= w_min_reach * w_min_reach);
        return w.can_hit_plane && (d2 <= sq(reach) || within_reach(world.nav_, u, tgt, reach)) && min_ok && zone_ok;
    }

    bool aimed(const Unit& tgt, const Weapon& w) {
        static const bool kAimHoldOld = std::getenv("OMC_AIM_HOLD_OLD") != nullptr;
        const bool aim_hold = !kAimHoldOld && world.turret_aim_pending(u.id);
        if (aim_hold) return false;
        if (world.rules_.turret_aim && world.rules_.turn_limit && u.turret_rate.raw() > 0) return world.advance_turret(u, tgt.x, tgt.y, w.arc);
        return world.advance_turn(u, tgt.x, tgt.y, w.arc);
    }

    void drop_firing_behaviors() {
        for (size_t bi = 0; bi < u.behaviors.size();) {
            if (!u.behaviors[bi].remove_when_firing) {
                ++bi;
                continue;
            }
            static const bool kFinalOld = std::getenv("OMC_FIRING_FINAL_OLD") != nullptr;
            if (!kFinalOld) {
                world.end_behavior(u, u.behaviors[bi]);
                world.queue_behavior_final(u, u.behaviors[bi]);
            }
            u.behaviors.erase(u.behaviors.begin() + long(bi));
        }
    }

    void wind_up(const Unit& tgt, const Weapon& w) {
        u.windup_timer = w.dp;
        u.windup_total = w.dp;
        u.windup_target = tgt.id;
        u.windup_dmg = w.dmg;
        u.windup_bs = w.bs;
        u.windup_slot = w.slot;
        u.windup_reach = RuleAccess::shot_reach(world, u, w.slot == 1);
        u.windup_ar = w.ar;
        u.windup_hits = w.hits;
        u.windup_battr = w.battr;
        u.windup_bamt = w.bamt;
        u.windup_ps = world.rules_.projectile_travel ? w.ps : Fixed();
    }

    void fire(const Unit& tgt, const Weapon& w) {
        drop_firing_behaviors();
        if (world.rules_.attack_windup && w.dp.raw() > 0) {
            wind_up(tgt, w);
        } else if (world.rules_.projectile_travel && w.ps.raw() > 0) {
            world.queue_projectile(u.id, u.x, u.y, tgt.id, w.ps, w.dmg, w.battr, w.bamt, w.ar, w.hits,
                             w.slot);
        } else {
            world.apply_weapon_fire(u.id, tgt.id, w.dmg, w.battr, w.bamt, w.hits, w.ar, w.slot);
        }
        if (world.events_.launch_log.size() < 4096) world.events_.launch_log.push_back({u.id, tgt.id, w.slot});
        if (u.split_fire && w.slot == 1) {
            u.wpn2_cooldown = world.reload_after_shot(u, w.per, w.rd0, w.rd1);
        } else {
            u.cooldown = world.reload_after_shot(u, w.per, w.rd0, w.rd1) - u.cd_carry;
            if (u.cooldown.raw() < 0) u.cooldown = Fixed();
            u.cd_carry = Fixed();
        }
        const bool shot_pending = world.rules_.attack_windup && w.dp.raw() > 0;
        if (world.rules_.backswing && !shot_pending) u.backswing_timer = w.bs;
    }

    void fight(const Unit& tgt) {
        Weapon w = pick_weapon(tgt);
        const Fixed d2 = dist2(u, tgt);
        const bool in_range = reaches(tgt, w, d2);
        if (w.slot == 1 && u.wpn2_close_range.raw() > 0 && d2 < u.wpn2_close_range * u.wpn2_close_range) w.ps = Fixed();
        if (in_range) {
            const Fixed wait = u.split_fire && w.slot == 1 ? u.wpn2_cooldown : u.cooldown;
            if (aimed(tgt, w) && wait.raw() == 0 && w.dmg.raw() > 0 && !power_disabled(u) &&
                !world.attack_suppressed(u) && world.weapon_tree_ready(u, tgt.id, w.slot) &&
                RuleAccess::weapon_channel_target(world, u.id) == kNoTarget) {
                fire(tgt, w);
            }
            if (u.split_fire) world.fire_free_slot(u, w.slot == 1 ? 0 : 1);
            if (world.rules_.fwm && u.fire_while_moving && has_dest && can_move)
                world.move_unit_toward(u, dx_dest, dy_dest, world.move_step(u, dt));
        } else if (can_move) {
            if (world.rules_.fwm && u.fire_while_moving && has_dest)
                world.move_unit_toward(u, dx_dest, dy_dest, world.move_step(u, dt));
            else
                world.move_unit_toward(u, tgt.x, tgt.y, world.move_step(u, dt));
        }
    }

    void walk() {
        const Fixed bx = dx_dest - u.x, by = dy_dest - u.y;
        const bool on_point = to_place || (!u.orders.empty() && u.orders.front().on_point);
        const bool lone_goal = !u.orders.empty() && u.orders.front().lone &&
                               (u.orders.front().type == OrderType::Move ||
                                u.orders.front().type == OrderType::Patrol) &&
                               !u.orders.front().contact && dx_dest == u.orders.front().tx &&
                               dy_dest == u.orders.front().ty;
        const Fixed left = isqrt(bx * bx + by * by) - ((lone_goal || on_point) ? Fixed() : arrival_near(u));
        static const bool kPatrolBrakeOld = std::getenv("OMC_PATROL_BRAKE_OLD") != nullptr;
        const bool patrol_leg = !kPatrolBrakeOld && !u.orders.empty() && u.orders.front().type == OrderType::Patrol;
        Fixed st = world.move_step(u, dt, patrol_leg ? Fixed::from_raw(-1) : (left.raw() > 0 ? left : Fixed()));
        static const bool kExactArrival = std::getenv("OMC_MOVE_EXACT_ARRIVAL") != nullptr;
        const bool exact = kExactArrival || on_point || (lone_goal && patrol_leg) || (!u.orders.empty() && u.orders.front().exact_arrival);
        if (exact && left.raw() > 0 && st > left) st = left;
        world.move_unit_toward(u, dx_dest, dy_dest, st);
    }
};

void World::step_unit_engage(Unit& u, Fixed dt) {
    Engage e{*this, u, dt};
    if (rules_.flee_response_enabled && u.flees_when_attacked && u.flee_from != kNoTarget &&
        u.orders.empty() && u.hp.raw() > 0 && !u.burrowed && !u.loaded)
        e.flee();
    e.choose_goal();
    e.apply_limits();
    e.atk = RuleAccess::hold_weapon_channel(*this, u, e.atk);
    static const bool kChoiceOld = std::getenv("OMC_PRIORITY_REACH_OLD") != nullptr;
    if (rules_.target_priority && !kChoiceOld) RuleAccess::note_chase(*this, u, e.atk);
    u.target = e.atk;
    if (e.atk != kNoTarget && e.atk < units_.size() && units_[e.atk].alive && !untargetable(units_[e.atk]) &&
        !hidden_from(u.player, units_[e.atk]))
        e.fight(units_[e.atk]);
    else if (e.has_dest && e.can_move)
        e.walk();
}

void World::step_pending_spawns() {
    if (!effect_state_.pending_spawns.empty()) {
        static const int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1};
        static const int DY[8] = {0, 1, 1, 1, 0, -1, -1, -1};
        std::vector<PendingSpawn> spawn_batch;
        spawn_batch.swap(effect_state_.pending_spawns);
        struct SpawnFx { EffectRef fx; uint32_t source, unit; int32_t origin; Fixed cx, cy; bool has_point; EffectFrame f0, f1; };
        std::vector<SpawnFx> spawn_fx;
        for (const PendingSpawn& ps : spawn_batch) {
            if (ps.proto < 0 || size_t(ps.proto) >= spawn_protos_.size()) continue;
            for (int i = 0; i < ps.count; ++i) {
                Unit s = spawn_protos_[ps.proto];
                s.player = ps.owner;
                s.spawn_parent = ps.parent;
                s.larva_injected = ps.injected;
                const bool is_shade = ps.phase_link != kNoTarget;
                const bool exact = is_shade || ps.gather_node != kNoTarget || ps.exact_point;
                const std::vector<std::pair<Fixed, Fixed>>* table =
                    (!exact && ps.proto >= 0 && ps.proto < int32_t(effect_state_.spawn_offsets.size()) &&
                     !effect_state_.spawn_offsets[std::size_t(ps.proto)].empty())
                        ? &effect_state_.spawn_offsets[std::size_t(ps.proto)]
                        : nullptr;
                if (table) {
                    int slot = i;
                    if (ps.parent != kNoTarget) {
                        std::vector<bool> used(table->size(), false);
                        for (const Unit& c : units_)
                            if (c.alive && c.spawn_parent == ps.parent && c.spawn_slot >= 0 &&
                                std::size_t(c.spawn_slot) < used.size())
                                used[std::size_t(c.spawn_slot)] = true;
                        slot = 0;
                        while (std::size_t(slot) < used.size() && used[std::size_t(slot)]) ++slot;
                    }
                    s.spawn_slot = int32_t(std::size_t(slot) % table->size());
                    const std::pair<Fixed, Fixed>& o = (*table)[std::size_t(s.spawn_slot)];
                    s.x = ps.x + o.first;
                    s.y = ps.y + o.second;
                    if (rules_.spawn_open_spot && !s.flying)
                        nearest_open_spot(s.x, s.y, s.inner_radius.raw() > 0 ? s.inner_radius : s.radius);
                } else if (!exact && ps.range.raw() > 0) {
                    Fixed dx, dy;
                    for (int tries = 0; tries < 8; ++tries) {
                        dx = ps.range * Fixed::from_ratio(int(rng_.below(2001)) - 1000, 1000);
                        dy = ps.range * Fixed::from_ratio(int(rng_.below(2001)) - 1000, 1000);
                        if (dx * dx + dy * dy <= ps.range * ps.range) break;
                        if (tries == 7) { dx = dx * Fixed::from_ratio(7, 10); dy = dy * Fixed::from_ratio(7, 10); }
                    }
                    s.x = ps.x + dx;
                    s.y = ps.y + dy;
                } else {
                    s.x = exact ? ps.x : ps.x + Fixed::from_int(DX[i & 7]);
                    s.y = exact ? ps.y : ps.y + Fixed::from_int(DY[i & 7]);
                }
                s.alive = true;
                if (ps.face_source) {
                    s.facing = ps.facing;
                    static const bool kSetFacingOld = std::getenv("OMC_SET_FACING_OLD") != nullptr;
                    if (!kSetFacingOld) s.facing_random = false;
                }
                if (ps.gather_node != kNoTarget) {
                    s.gather_target = ps.gather_node;
                    s.home_depot = ps.depot;
                }
                const uint32_t sid = add_unit(s);
                const bool by_spawner = ps.parent != kNoTarget && !ps.injected;
                const TapCreated::By by = ps.node != kNoEffect ? TapCreated::By::Effect
                                          : by_spawner         ? TapCreated::By::Spawner
                                                               : TapCreated::By::Unknown;
                events_.tap_created(ps.creator != kNoTarget ? ps.creator : ps.parent, sid, by, ps.node);
                if (ps.select_from != kNoTarget) events_.selection_handoffs.push_back({ps.select_from, sid, ps.select_groups});
                if (ps.gather_node != kNoTarget) issue(sid, Order{OrderType::Gather});
                if (ps.fx != kNoEffect)
                    spawn_fx.push_back({ps.fx, ps.fx_source, sid, ps.owner, ps.cast_x, ps.cast_y, ps.has_cast_point, ps.frame0, ps.frame1});
                if (is_shade && ps.phase_link < units_.size()) {
                    units_[ps.phase_link].phase_shade = sid;
                    Order shade_move{OrderType::Move, ps.move_x, ps.move_y};
                    static const bool kShadePointOld = std::getenv("OMC_ISSUE_POINT_OLD") != nullptr;
                    shade_move.on_point = !kShadePointOld;
                    issue(sid, shade_move);
                }
            }
        }
        for (const SpawnFx& f : spawn_fx) {
            if (f.unit >= units_.size() || !units_[f.unit].alive) continue;
            EffectContext c;
            c.source = f.source;
            c.target = f.unit;
            c.frames[0] = f.f0;
            c.frames[1] = f.f1;
            c.origin = f.source < units_.size() ? units_[f.source].player : f.origin;
            c.tx = units_[f.unit].x;
            c.ty = units_[f.unit].y;
            if (f.source < units_.size()) { c.sx = units_[f.source].x; c.sy = units_[f.source].y; }
            else { c.sx = c.tx; c.sy = c.ty; }
            c.cast_x = f.cx;
            c.cast_y = f.cy;
            c.has_cast_point = f.has_point;
            execute_effect(f.fx, c);
        }
    }
}

struct World::Tick {
    World& world;
    const Fixed dt;

    void release_presentations() {
        for (std::size_t k = 0; k < world.events_.presentation_delayed.size();) {
            DelayedPresentation& dp = world.events_.presentation_delayed[k];
            dp.left = dp.left - dt;
            if (dp.left.raw() > 0) {
                ++k;
                continue;
            }
            if (world.events_.presentation_log)
                world.log_presentation(dp.e.fx_tag, dp.e.stop, dp.e.instance, dp.e.source, dp.e.target, dp.e.src_x, dp.e.src_y,
                                 dp.e.tx, dp.e.ty, dp.e.player);
            world.events_.presentation_delayed.erase(world.events_.presentation_delayed.begin() + long(k));
        }
    }

    void scan_units() {
        world.scan_ids_.clear();
        bool dead_carry = !world.map_.conjoined.empty(), dead_creep = dead_carry;
        for (Unit& u : world.units_) {
            u.prev_moved = u.loco_moved;
            u.loco_moved = Fixed();
            if (u.alive) {
                world.scan_ids_.push_back(u.id);
            } else {
                dead_carry = dead_carry || u.carrying > 0;
                dead_creep = dead_creep || u.creep_source_idx >= 0;
            }
        }
        world.update_conjoined();
        if (dead_carry) world.return_dead_carry();
        world.update_destructibles();
        DeadFootprints::step(world, dt);
        if (dead_creep) world.release_dead_creep_sources();
    }

    void pause_charges() {
        if (!world.rules_.charge_paused_mask && !world.rules_.cooldown_paused_mask) return;
        for (ChargePool& p : world.effect_state_.charge_pools)
            if (p.next_tick >= 0 && (p.cooldown ? world.cooldowns_paused(world.charge_pool_owner(p)) : world.charges_paused(world.charge_pool_owner(p))))
                ++p.next_tick;
    }

    void expire_stat_mods() {
        for (size_t i = 0; i < world.effect_state_.stat_mods.size();) {
            StatModInstance& m = world.effect_state_.stat_mods[i];
            m.timer = m.timer - dt;
            if (m.timer.raw() > 0) { ++i; continue; }
            if (m.target < world.units_.size()) world.apply_stat_delta(world.units_[m.target], m.stat, Fixed() - m.delta);
            world.effect_state_.stat_mods.erase(world.effect_state_.stat_mods.begin() + i);
        }
    }

    void advance_cooldowns() {
        for (Unit& u : world.units_) {
            if (!u.defer_cd.empty()) world.release_deferred_cooldowns(u);
            if (u.ability_cd.empty()) continue;
            const Fixed cd_dt = world.chrono_dt(u, unit_dt(u, dt));
            for (size_t i = 0; i < u.ability_cd.size();) {
                if (world.cooldowns_paused(u.player)) {
                    ++i;
                    continue;
                }
                u.ability_cd[i].second = u.ability_cd[i].second - cd_dt;
                if (u.ability_cd[i].second.raw() <= 0) u.ability_cd.erase(u.ability_cd.begin() + i);
                else ++i;
            }
        }
    }

    void push_knocked() {
        for (size_t i = 0; i < world.combat_.knockbacks.size();) {
            KnockImpulse& im = world.combat_.knockbacks[i];
            if (im.target >= world.units_.size() || !world.units_[im.target].alive) {
                world.combat_.knockbacks.erase(world.combat_.knockbacks.begin() + i);
                continue;
            }
            Fixed step = im.speed * dt;
            if (step >= im.remaining) step = im.remaining;
            Unit& u = world.units_[im.target];
            u.x = u.x + im.dx * step;
            u.y = u.y + im.dy * step;
            world.grid_touch(u);
            u.path.clear();
            u.path_next = 0;
            u.path_gx = INT32_MIN;
            u.path_gy = INT32_MIN;
            static const bool kKnockGuardOld = std::getenv("OMC_KD8_PUSH_OLD") != nullptr;
            if (!kKnockGuardOld) {
                u.guard_x = u.x;
                u.guard_y = u.y;
            }
            im.remaining = im.remaining - step;
            if (im.remaining.raw() <= 0) world.combat_.knockbacks.erase(world.combat_.knockbacks.begin() + i);
            else ++i;
        }
    }

    bool crushed(const ForceFieldInstance& ff) const {
        if (ff.radius.raw() <= 0) return false;
        const Fixed r2 = ff.radius * ff.radius;
        for (const Unit& u : world.units_) {
            if (!u.alive || !u.crushes_ff || u.flying || u.loaded || u.burrowed) continue;
            const Fixed dx = u.x - ff.x, dy = u.y - ff.y;
            if (dx * dx + dy * dy <= r2) return true;
        }
        return false;
    }

    void drop_force_field(const ForceFieldInstance& ff) {
        for (const auto& c : ff.cells)
            if (world.release_nav_cell(c.first, c.second)) world.nav_.mark_ff(c.first, c.second, false);
        if (ff.unit_tag == 0) return;
        const Fixed eps = Fixed::from_ratio(1, 8);
        for (Unit& b : world.units_) {
            if (!b.alive || b.catalog_id.empty() || type_identity(b.catalog_id) != ff.unit_tag) continue;
            if (b.x < ff.x - eps || b.x > ff.x + eps || b.y < ff.y - eps || b.y > ff.y + eps) continue;
            b.hp = Fixed();
            b.alive = false;
        }
    }

    void step_force_fields() {
        for (size_t i = 0; i < world.combat_.force_fields.size();) {
            ForceFieldInstance& ff = world.combat_.force_fields[i];
            ff.timer = ff.timer - dt;
            if (crushed(ff) || ff.timer.raw() <= 0) {
                drop_force_field(ff);
                world.combat_.force_fields.erase(world.combat_.force_fields.begin() + i);
            } else {
                ++i;
            }
        }
    }

    void queue_death_finals() {
        static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
        if (kBlindOld) return;
        for (Unit& dead : world.units_) {
            if (dead.alive || dead.death_finals_fired || dead.behaviors.empty()) continue;
            dead.death_finals_fired = true;
            for (const BehaviorInstance& bi : dead.behaviors) {
                if (bi.permanent || bi.timer.raw() > 0) world.queue_behavior_final(dead, bi);
                const bool holds = bi.innate ? world.innate_enabled(dead, bi) : !bi.disabled && (bi.permanent || bi.timer.raw() > 0);
                if (bi.fx_death != kNoEffect && dead.death_code < 16 && !(bi.death_off & (1u << dead.death_code)) && holds)
                    world.effect_state_.behavior_fx.push_back({bi.fx_death, dead.id, bi.fx_caster, bi.fx_origin, Fixed(), Fixed(), false, 0, true});
            }
        }
    }

    void run_behavior_effect(const BehaviorFx& f) {
        EffectContext c;
        c.source = f.caster;
        c.target = f.holder;
        c.holder = f.holder;
        static const bool kFinalFramesOld = std::getenv("OMC_ORDER_FRAME_OLD") != nullptr;
        if (!kFinalFramesOld) {
            c.frames[0] = f.f0;
            c.frames[1] = f.f1;
        }
        if (f.frame_tag != 0) {
            if (!kFinalFramesOld) c.frames[1] = c.frames[0];
            c.frames[0].tag = f.frame_tag;
            c.frames[0].unit = f.holder;
            c.frames[0].x = world.units_[f.holder].x;
            c.frames[0].y = world.units_[f.holder].y;
        }
        c.origin = f.origin;
        c.sx = c.tx = world.units_[f.holder].x;
        c.sy = c.ty = world.units_[f.holder].y;
        c.cast_x = f.px;
        c.cast_y = f.py;
        c.has_cast_point = f.has_point;
        c.marker = f.marker;
        world.execute_effect(f.ref, c);
    }

    void run_behavior_effects() {
        for (int round = 0; round < 8 && !world.effect_state_.behavior_fx.empty(); ++round) {
            std::vector<BehaviorFx> fx;
            fx.swap(world.effect_state_.behavior_fx);
            for (const BehaviorFx& f : fx) {
                if (f.holder >= world.units_.size() || (!world.units_[f.holder].alive && !f.holder_dead)) continue;
                run_behavior_effect(f);
            }
        }
    }

    void release_delayed_spawns() {
        for (std::size_t k = 0; k < world.effect_state_.delayed_spawns.size();) {
            world.effect_state_.delayed_spawns[k].delay = world.effect_state_.delayed_spawns[k].delay - dt;
            if (world.effect_state_.delayed_spawns[k].delay.raw() > 0) {
                ++k;
                continue;
            }
            world.effect_state_.pending_spawns.push_back(world.effect_state_.delayed_spawns[k]);
            world.effect_state_.delayed_spawns.erase(world.effect_state_.delayed_spawns.begin() + long(k));
        }
    }

    void add_addon_bodies() {
        if (world.production_.pending_addon_bodies.empty()) return;
        std::vector<uint32_t> hosts;
        hosts.swap(world.production_.pending_addon_bodies);
        for (uint32_t b : hosts) world.spawn_addon_body(b);
    }

    void glide_to_rest() {
        static const bool kStopGlideOld = std::getenv("OMC_STOP_GLIDE_OLD") != nullptr;
        for (Unit& u : world.units_) {
            const bool holds = !hold_glide_old() && !u.orders.empty() && u.orders.size() == 1 &&
                               u.orders.front().type == OrderType::HoldPosition;
            if (u.alive && !u.moving_now && u.cur_speed.raw() > 0) {
                Fixed d = u.decel.raw() > 0 ? u.decel : u.accel;
                if (!u.behaviors.empty()) d = d * behavior_decel_mult(u);
                u.cur_speed = u.cur_speed - d * dt;
                if (u.cur_speed.raw() < 0) u.cur_speed = Fixed();
                if (!kStopGlideOld && u.stop_slide && (u.orders.empty() || holds) && !u.burrowed && !u.loaded &&
                    u.cur_speed.raw() > 0)
                    world.glide_idle(u, u.cur_speed * dt);
            }
            if (u.moving_now || u.cur_speed.raw() == 0 || (!u.orders.empty() && !holds)) u.stop_slide = false;
            u.moving_now = false;
        }
    }
};

void World::step() {
    const Fixed dt = World::dt();
    Tick tick{*this, dt};
    tick.release_presentations();
    in_step_ = true;
    tick.scan_units();
    step_research(dt);
    creep_.tick();
    map_.death_reveal.advance(dt);
    map_.scan_sweep.advance(dt);
    follow_scans();
    update_toggled_creep();
    step_power();
    step_production(dt);
    step_restocks(dt);
    step_worker_builds();
    step_persistents(dt);
    step_healers(dt);
    tick.pause_charges();
    step_charge();
    tick.expire_stat_mods();
    tick.advance_cooldowns();
    tick.push_knocked();
    tick.step_force_fields();
    step_auras();
    step_cloak_field();
    step_windup(dt);
    step_landing(dt);
    step_point_defense(dt);
    step_strikes(dt);
    step_projectiles(dt);
    step_effect_missiles(dt);
    step_turret_aims();
    step_interceptors(dt);
    step_nova(dt);
    update_watchtowers();
    RuleAccess::step_cargo_behaviors(*this);
    if (!rules_.behavior_switches.rules.empty())
        for (Unit& u : units_) RuleAccess::switch_behaviors(*this, u);
    if (rules_.weapon_fit)
        for (Unit& u : units_) RuleAccess::fit_switched_weapons(*this, u);
    grid_live_ = false;
    if (grid_on_) {
        grid_build();
        grid_live_ = true;
    }
    solve_paths_ahead();
    for (Unit& u : units_) {
        if (!u.alive) { u.in_gas_structure = false; continue; }

        const Fixed own = unit_dt(u, dt);
        if (!step_unit_life(u, own)) continue;
        if (!step_unit_morph(u, own)) {
            static const bool kBuriedOld = std::getenv("OMC_BURIED_BEHAVIOR_OLD") != nullptr;
            if (!kBuriedOld && u.alive && u.burrowed && !u.loaded) step_unit_behaviors(u, own);
            continue;
        }
        if (!step_unit_behaviors(u, own) || own.raw() <= 0) continue;
        if (!UnitOrders{*this, u, own}.run()) continue;
        step_unit_queue(u, own);
        step_unit_engage(u, own);
    }
    grid_live_ = false;
    put_down_survivors();
    step_bunker_fire(dt);
    tick.queue_death_finals();
    tick.run_behavior_effects();
    tick.release_delayed_spawns();
    step_pending_spawns();
    tick.add_addon_bodies();
    if (rules_.acceleration) tick.glide_to_rest();
        step_builder_fidget(dt);
        release_after_build();
        apply_separation();
        if (rules_.unstick_bodies) unstick_bodies();
        in_step_ = false;
        ++tick_;
    }

void World::unstick_bodies() {
    if (!nav_.configured() || !nav_.has_blocked()) return;
    static const bool kUprootOld = std::getenv("OMC_UPROOT_RELEASE_OLD") != nullptr;
    for (Unit& u : units_) {
        if (!u.alive || u.flying || u.loaded || u.in_gas_structure || u.burrowed || u.walks_cliffs || u.glides || u.train_morphs_self ||
            u.speed.raw() <= 0 || u.construct_target != kNoTarget || (!kUprootOld && is_morphing(u.id))) {
            u.block_ticks = 0;
            continue;
        }
        int cx = 0, cy = 0;
        nav_.to_cell(u.x, u.y, cx, cy);
        bool blocked = nav_.in_bounds(cx, cy) && nav_.is_blocked_cell(cx, cy);
        if (blocked && u.crushes_ff && nav_.has_ff() && nav_.is_ff_cell(cx, cy)) blocked = false;
        if (blocked && rules_.cliff_leap && u.can_jump && nav_.is_cliff_cell(cx, cy)) blocked = false;
        if (blocked && nav_.has_cuts() && nav_.in_wide_cut_open(cx, cy, u.x, u.y)) blocked = false;
        if (!blocked) {
            u.block_ticks = 0;
            continue;
        }
        if (++u.block_ticks < kTicksPerSecond) continue;
        u.block_ticks = 0;
        Fixed x = u.x, y = u.y;
        if (!nearest_open_spot(x, y, wall_fit_radius_old() ? (u.inner_radius.raw() > 0 ? u.inner_radius : u.radius) : wall_fit_radius(u))) continue;
        u.x = x;
        u.y = y;
        grid_touch(u);
        u.path.clear();
        u.path_next = 0;
    }
}

uint32_t World::add_unit(Unit u) {
    u.id = uint32_t(units_.size());
    if (u.facing_random) {
        static const bool kSharedRngOld = std::getenv("OMC_FACING_RNG_SHARED_OLD") != nullptr;
        Rng own(seed_ ^ ((uint64_t(u.id) + 1) * 0x9E3779B97F4A7C15ull));
        Rng& pick = kSharedRngOld ? rng_ : own;
        u.facing = Fixed::from_raw(int32_t(pick.below(uint32_t(trig_detail::kTwoPi))) - trig_detail::kPi);
        u.facing_random = false;
    }
    if (rules_.unit_refold) rules_.unit_refold(u);
    if (!shield_delay_any_drop() && u.shield_since_hit.raw() == 0) u.shield_since_hit = u.shield_regen_delay;
    if (u.time_life.raw() > 0 && u.time_life_max.raw() <= 0) u.time_life_max = u.time_life;
    if (u.prevent_defeat) rules_.defeat_rule_authored = true;
    last_progress_tick_ = tick_;
    u.air_onset_tick = tick_;
    if (events_.track_creations && u.drop_off_ground) events_.created.push_back(u.id);
    if (rules_.weapon_executor && u.wpn_effect == kNoEffect &&
        (u.wpn_damage.raw() > 0 || u.wpn2_damage.raw() > 0))
        u.wpn_effect = ensure_weapon_effect();
    ScriptAccess::give_launchers(*this, u);
    scan_ids_.push_back(u.id);
    units_.push_back(u);
    if (!effect_state_.innate_behaviors.empty()) apply_innate_behaviors(units_.back());
    RuleAccess::fit_switched_weapons(*this, units_.back());
    if (!combat_.weapon_side_fx.empty() || !combat_.strike_index.empty() || !combat_.weapon_delay.empty()) assign_weapon_side_fx(units_.back());
    if (u.creep_radius > 0) {
        const int period = u.creep_grow_period > 0 ? u.creep_grow_period : 1;
        auto mit = creep_masks_.find(u.catalog_id);
        const int start = (tick_ == 0 && u.creep_starts_grown) ? INT32_MAX : u.creep_birth_radius;
        static const bool kCreepGrowthOld = std::getenv("OMC_CREEP_GROWTH_OLD") != nullptr;
        const int interval_x64 = kCreepGrowthOld ? 0 : u.creep_cell_interval_x64;
        units_.back().creep_source_idx =
            (mit != creep_masks_.end() && !mit->second.empty())
                ? creep_.add_source(u.x, u.y, u.creep_radius, period, mit->second, start, interval_x64)
                : creep_.add_source(u.x, u.y, u.creep_radius, period, {}, start);
    }
    grid_add(units_.back());
    return u.id;
}

void World::set_presentation_log(bool on) {
    events_.presentation_log = on;
    if (!on) {
        events_.presentation_events.clear();
        events_.presentation_delayed.clear();
    }
}

void World::set_zone(uint32_t id, Fixed cx, Fixed cy, Fixed radius) {
    if (id >= units_.size()) return;
    units_[id].zone_x = cx;
    units_[id].zone_y = cy;
    units_[id].zone_radius = radius;
}

}
