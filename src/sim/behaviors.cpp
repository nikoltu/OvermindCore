#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/sim/rule_access.hpp"
#include "omc/sim/weapon.hpp"

namespace omc::sim {

void World::update_conjoined() {
    for (Conjoined& g : map_.conjoined) {
        if (g.collapsed) continue;
        bool any_dead = false;
        for (uint32_t id : g.members)
            if (id < units_.size() && !units_[id].alive) {
                any_dead = true;
                break;
            }
        if (!any_dead) continue;
        for (uint32_t id : g.members) {
            if (id >= units_.size()) continue;
            units_[id].alive = false;
            units_[id].hp = Fixed();
            if (g.debris_proto >= 0 && g.debris_proto < int32_t(spawn_protos_.size())) {
                const Fixed mx = units_[id].x, my = units_[id].y;
                Unit debris = spawn_protos_[g.debris_proto];
                debris.x = mx;
                debris.y = my;
                debris.alive = true;
                add_unit(debris);
                if (debris.crush_damage.raw() > 0 && debris.crush_radius.raw() > 0) {
                    PersistentInstance rc;
                    rc.x = mx;
                    rc.y = my;
                    rc.radius = debris.crush_radius;
                    rc.amount = debris.crush_damage;
                    rc.period = World::dt();
                    rc.timer = World::dt();
                    rc.count = 8;
                    rc.owner = debris.player;
                    add_persistent(rc);
                }
            }
        }
        g.collapsed = true;
    }
}

int32_t World::add_veterancy(VeterancyDef def) {
    vet_defs_.push_back(std::move(def));
    return int32_t(vet_defs_.size()) - 1;
}

int32_t World::add_ability(AbilityDef def) {
    EffectNode n;
    n.kind = def.kind;
    n.amount = def.amount;
    n.duration = def.duration;
    n.energy_fraction = def.energy_fraction;
    n.vit_energy = def.energy_change;
    n.vit_energy_frac = def.energy_change_frac;
    n.radius = def.radius;
    n.reveal_detect = def.reveal_detect;
    n.period = def.period;
    n.move_speed_mult = def.move_speed_mult;
    n.attack_speed_mult = def.attack_speed_mult;
    n.beh_root = def.beh_root;
    n.beh_stun = def.beh_stun;
    n.beh_suppress_attack = def.beh_suppress_attack;
    n.beh_invulnerable = def.beh_invulnerable;
    n.beh_uncommandable = def.beh_uncommandable;
    n.beh_untargetable = def.beh_untargetable;
    n.beh_suppress_cloak = def.beh_suppress_cloak;
    n.beh_disable_abils = def.beh_disable_abils;
    n.beh_disable_production = def.beh_disable_production;
    n.beh_disable_research = def.beh_disable_research;
    n.beh_disable_morph = def.beh_disable_morph;
    n.beh_disable_transport = def.beh_disable_transport;
    n.beh_weapon_range = def.beh_weapon_range;
    n.redirect_tag = def.redirect_tag;
    n.redirect_order = def.redirect_order;
    n.beh_speed_cap = def.beh_speed_cap;
    n.beh_disable_spawner = def.beh_disable_spawner;
    n.beh_disabled_abils = def.beh_disabled_abils;
    n.beh_disabled_weapons = def.beh_disabled_weapons;
    n.beh_speed_bonus = def.beh_speed_bonus;
    n.beh_accel_bonus = def.beh_accel_bonus;
    n.beh_decel_bonus = def.beh_decel_bonus;
    n.beh_decel_mult = def.beh_decel_mult;
    n.beh_accel_mult = def.beh_accel_mult;
    n.beh_wpn_bonus_attr = def.beh_wpn_bonus_attr;
    n.beh_wpn_bonus_amount = def.beh_wpn_bonus_amount;
    n.beh_suppress_collision = def.beh_suppress_collision;
    n.beh_suppress_passenger = def.beh_suppress_passenger;
    n.beh_no_life_regen = def.beh_no_life_regen;
    n.beh_no_shield_regen = def.beh_no_shield_regen;
    n.beh_no_energy_regen = def.beh_no_energy_regen;
    n.beh_benign = def.beh_benign;
    n.beh_summoned = def.beh_summoned;
    n.beh_passive = def.beh_passive;
    n.beh_life_armor = def.beh_life_armor;
    n.beh_shield_armor = def.beh_shield_armor;
    n.beh_lift = def.beh_lift;
    n.lift_height = def.lift_height;
    n.lift_up = def.lift_up;
    n.lift_down = def.lift_down;
    n.fx_hold = def.fx_hold;
    n.beh_control_transfer = def.beh_control_transfer;
    n.beh_dmg_per_tick = def.beh_dmg_per_tick;
    n.beh_rate_mult = def.beh_rate_mult;
    n.beh_dmg_period = def.beh_dmg_period;
    n.persist_affiliation = def.persist_affiliation;
    n.persist_excludes_structure = def.persist_excludes_structure;
    n.persist_rocks = def.persist_rocks;
    n.period_count = def.period_count;
    n.spawn_proto = def.spawn_proto;
    n.spawn_count = def.spawn_count;
    n.inject_stack_max = def.inject_stack_max;
    n.inject_stack_delay = def.inject_stack_delay;
    n.spawn_range = def.spawn_range;
    n.spawn_snap_resource = def.spawn_snap_resource;
    n.spawn_delay = def.spawn_delay;
    n.spawn_snap_unit_only = def.spawn_snap_unit_only;
    n.spawn_neutral = def.spawn_neutral;
    n.spawn_blocks_ground = def.spawn_blocks_ground;
    n.spawn_unit_tag = def.spawn_unit_tag;
    n.fx_tag = def.fx_tag;
    n.fx_spawn_tags = def.fx_spawn_tags;
    n.mineral_cost = def.mineral_cost;
    n.gas_cost = def.gas_cost;
    n.morph_heal_life_frac = def.morph_heal_life_frac;
    n.morph_heal_shield_frac = def.morph_heal_shield_frac;
    n.behavior_tag = def.behavior_tag;
    n.phase_cancel_tag = def.phase_cancel_tag;
    def.root = add_effect(std::move(n));
    abilities_.push_back(def);
    return int32_t(abilities_.size()) - 1;
}

BehaviorInstance World::behavior_from_node(const EffectNode& n, const EffectContext& ctx) const {
    BehaviorInstance b;
    b.kind = n.beh_control_transfer ? kCastBehaviorKindControl : kCastBehaviorKind;
    b.src = n.behavior_tag;
    b.present_src = n.fx_beh_tag;
    b.max_stack = n.beh_max_stack;
    b.max_stack_caster = n.beh_max_stack_caster;
    b.refresh_stack = n.beh_refresh_stack;
    b.timer = n.duration.raw() > 0 ? n.duration : Fixed::from_raw(1);
    b.speed_mult = n.move_speed_mult;
    b.root = n.beh_root;
    b.stun = n.beh_stun;
    b.suppress_attack = n.beh_suppress_attack;
    b.invulnerable = n.beh_invulnerable;
    b.uncommandable = n.beh_uncommandable;
    b.untargetable = n.beh_untargetable;
    b.reveal = n.beh_reveal;
    b.no_draw = n.beh_no_draw;
    b.suppress_cloak = n.beh_suppress_cloak;
    b.disable_abils = n.beh_disable_abils;
    b.disable_production = n.beh_disable_production;
    b.disable_research = n.beh_disable_research;
    b.disable_morph = n.beh_disable_morph;
    b.disable_transport = n.beh_disable_transport;
    b.weapon_range = n.beh_weapon_range;
    b.speed_cap = n.beh_speed_cap;
    b.disable_spawner = n.beh_disable_spawner;
    b.disabled_abils = n.beh_disabled_abils;
    b.disabled_weapons = n.beh_disabled_weapons;
    b.decel_mult = n.beh_decel_mult;
    b.accel_mult = n.beh_accel_mult;
    b.speed_bonus = n.beh_speed_bonus;
    b.accel_bonus = n.beh_accel_bonus;
    b.decel_bonus = n.beh_decel_bonus;
    b.wpn_bonus_attr = n.beh_wpn_bonus_attr;
    b.wpn_bonus_amount = n.beh_wpn_bonus_amount;
    {
        const uint32_t who = ctx.source < units_.size() ? ctx.source : ctx.target;
        if (who < units_.size() && !effect_state_.behavior_upgrade_mods.empty())
            if (const BehaviorUpgradeMod* m = behavior_upgrade_mod(units_[who].player, b.src)) {
                if (m->move_speed_mult.raw() >= 0) b.speed_mult = m->move_speed_mult;
                if (m->accel_mult.raw() >= 0) b.accel_mult = m->accel_mult;
            }
    }
    b.suppress_collision = n.beh_suppress_collision;
    b.suppress_passenger = n.beh_suppress_passenger;
    b.no_life_regen = n.beh_no_life_regen;
    b.life_regen = n.beh_life_regen;
    b.no_shield_regen = n.beh_no_shield_regen;
    b.no_energy_regen = n.beh_no_energy_regen;
    b.scan_bonus = n.beh_scan_bonus;
    b.resp_fatal = n.beh_resp_fatal;
    b.resp_chance = n.beh_resp_chance;
    b.rv_frames[0] = ctx.frames[0];
    b.rv_frames[1] = ctx.frames[1];
    b.benign = n.beh_benign;
    b.summoned = n.beh_summoned;
    b.passive = n.beh_passive;
    b.stasis = n.beh_stasis;
    if (!n.beh_remove_roots.empty()) {
        b.rv_ops = n.beh_remove_ops;
        b.rv_roots = n.beh_remove_roots;
    }
    b.life_armor_bonus = n.beh_life_armor;
    b.shield_armor_bonus = n.beh_shield_armor;
    b.lift = n.beh_lift;
    b.dmg_per_tick = n.beh_dmg_per_tick;
    b.dmg_period = n.beh_dmg_period;
    b.resp_amount = n.beh_resp_amount;
    b.resp_fraction = n.beh_resp_fraction;
    b.rate_mult = n.beh_rate_mult;
    b.cloak = n.beh_cloak;
    b.resp_kinds = n.beh_resp_kinds;
    b.resp_min = n.beh_resp_min;
    b.resp_clamp_min = n.beh_resp_clamp_min;
    b.resp_clamp_max = n.beh_resp_clamp_max;
    b.dmg_timer = n.beh_dmg_period;
    b.atk_speed_mult = n.attack_speed_mult.raw() > 0 ? n.attack_speed_mult : Fixed::from_int(1);
    b.fx_periodic = n.periodic;
    b.fx_marker = n.marks_ticks ? ctx.marker : 0;
    b.fx_final = n.final_effect;
    b.fx_expire = n.expire;
    b.fx_px = ctx.cast_x;
    b.fx_py = ctx.cast_y;
    b.fx_has_point = ctx.has_cast_point;
    b.fx_resp_handled = n.resp_handled;
    b.fx_death = n.death_resp;
    b.death_off = n.death_resp_off;
    b.food = n.beh_food;
    b.life_max = n.beh_life_max;
    if (n.beh_permanent) b.permanent = true;
    b.fx_period = n.period;
    b.fx_timer = n.period;
    b.fx_caster = n.beh_self_caster ? ctx.target : ctx.source;
    b.fx_origin = ctx.origin;
    b.ranged_range = n.beh_ranged_range;
    b.no_detect = n.beh_no_detect;
    b.update_disabled = n.beh_update_disabled;
    b.sight_cap = n.beh_sight_cap;
    b.speed_floor = n.beh_speed_floor;
    b.time_scale = n.beh_time_scale;
    b.shields_max = n.beh_shields_max;
    b.sight_bonus = n.beh_sight_bonus;
    b.detected = n.beh_detected;
    b.energy_cost = n.beh_energy_cost;
    b.regen_life = n.beh_regen_life;
    b.regen_shields = n.beh_regen_shields;
    b.regen_energy = n.beh_regen_energy;
    b.queue_rate = n.beh_queue_rate;
    b.progress_rate = n.beh_progress_rate;
    b.fx_frame_tag = n.frame_saved ? n.frame_tag : 0;
    if (!n.beh_disable_roots.empty()) {
        b.dis_ops = n.beh_disable_ops;
        b.dis_roots = n.beh_disable_roots;
    }
    return b;
}

void World::apply_innate_behaviors(Unit& u) {
    const auto it = effect_state_.innate_behaviors.find(u.catalog_id);
    if (it == effect_state_.innate_behaviors.end()) return;
    static const bool kLifeOld = std::getenv("OMC_INNATE_SPAWN_LIFE_OLD") != nullptr;
    const bool full_life = u.hp == u.hp_max;
    for (const EffectRef r : it->second) {
        if (r < 0 || std::size_t(r) >= effects_.size()) continue;
        const EffectNode& n = effects_[std::size_t(r)];
        bool held = false;
        for (const BehaviorInstance& e : u.behaviors)
            if (e.src == n.behavior_tag) { held = true; break; }
        if (held) continue;
        u.behaviors.push_back(innate_instance(u, n));
        hold_innate_attack_speed(u.behaviors.back());
        hold_innate_stats(u.behaviors.back());
    }
    sync_innate_stats(u);
    if (full_life && !kLifeOld) u.hp = u.hp_max;
}

BehaviorInstance World::innate_instance(Unit& u, const EffectNode& n) {
    {
        BehaviorInstance b;
        if (n.beh_innate_full) {
            EffectContext c;
            c.source = u.id;
            c.target = u.id;
            c.holder = u.id;
            c.origin = u.player;
            c.sx = c.tx = u.x;
            c.sy = c.ty = u.y;
            b = behavior_from_node(n, c);
            b.innate_full = true;
            b.permanent = n.beh_permanent;
            static const bool kCloakOld = std::getenv("OMC_BEHAVIOR_CLOAK_OLD") != nullptr;
            b.cloak = n.beh_cloak && !kCloakOld;
            if (n.initial != kNoEffect && owner_needs_met(u, b))
                effect_state_.behavior_fx.push_back({n.initial, u.id, u.id, u.player, u.x, u.y, false});
        } else {
            b.permanent = true;
            b.timer = Fixed::from_raw(1);
        }
        b.kind = kCastBehaviorKind;
        b.src = n.behavior_tag;
        b.innate = true;
        b.caster = u.id;
        b.fx_caster = u.id;
        b.fx_origin = u.player;
        b.fx_final = n.final_effect;
        b.fx_death = n.death_resp;
        b.death_off = n.death_resp_off;
        b.off_constructing = n.beh_off_constructing;
        b.checks_lost = n.beh_checks_lost;
        b.fx_resp_handled = u.barrier_max.raw() > 0 ? kNoEffect : n.resp_handled;
        b.resp_fatal = n.beh_resp_fatal;
        b.resp_chance = n.beh_resp_chance;
        b.queue_count = n.beh_queue_count;
        b.queue_size = n.beh_queue_size;
        b.resp_kinds = n.beh_resp_kinds;
        b.resp_min = n.beh_resp_min;
        b.resp_clamp_min = n.beh_resp_clamp_min;
        b.resp_clamp_max = n.beh_resp_clamp_max;
        if (!n.beh_disable_roots.empty()) {
            b.dis_ops = n.beh_disable_ops;
            b.dis_roots = n.beh_disable_roots;
        }
        if (b.innate_full) b.disabled = !innate_enabled(u, b);
        return b;
    }
}

bool World::add_script_behavior(uint32_t id, EffectRef r) {
    if (id >= units_.size() || r < 0 || std::size_t(r) >= effects_.size()) return false;
    Unit& u = units_[id];
    if (!u.alive) return false;
    const EffectNode& n = effects_[std::size_t(r)];
    static const bool kRenewOld = std::getenv("OMC_SCRIPT_BEHAVIOR_RENEW_OLD") != nullptr;
    for (BehaviorInstance& e : u.behaviors)
        if (e.src == n.behavior_tag && !e.innate) {
            if (!kRenewOld && !e.permanent && n.duration > e.timer) {
                e.timer = n.duration;
                e.stamped = tick_;
            }
            return true;
        }
    BehaviorInstance b = innate_instance(u, n);
    b.innate = false;
    return add_behavior(id, b);
}

int World::remove_script_behavior(uint32_t id, EffectRef r) {
    if (id >= units_.size() || r < 0 || std::size_t(r) >= effects_.size()) return 0;
    const uint32_t tag = effects_[std::size_t(r)].behavior_tag;
    Unit& u = units_[id];
    int removed = 0;
    for (BehaviorInstance& bi : u.behaviors) {
        if (bi.src != tag || bi.innate) continue;
        ++removed;
        end_behavior(u, bi);
    }
    u.behaviors.erase(std::remove_if(u.behaviors.begin(), u.behaviors.end(),
                                     [tag](const BehaviorInstance& bi) { return bi.src == tag && !bi.innate; }),
                      u.behaviors.end());
    return removed;
}

bool World::innate_enabled(const Unit& u, const BehaviorInstance& b) const {
    if (b.switched_off || (b.off_constructing && u.constructing)) return false;
    if (b.dis_roots.empty()) return true;
    EffectContext c;
    c.source = b.fx_caster;
    c.target = u.id;
    c.holder = u.id;
    c.origin = b.fx_origin;
    c.sx = c.tx = u.x;
    c.sy = c.ty = u.y;
    for (const std::uint16_t r : b.dis_roots)
        if (b.dis_ops[r].owner_need >= 0 ? !owner_need_met(u, b.dis_ops[r]) : !validator_passes(b.dis_ops, r, c)) return false;
    return true;
}

bool World::add_behavior(uint32_t id, const BehaviorInstance& applied) {
    if (id >= units_.size()) return false;
    Unit& u = units_[id];
    static const bool kBornOld = std::getenv("OMC_BEHAVIOR_BORN_OLD") != nullptr;
    BehaviorInstance b = applied;
    if (!kBornOld) {
        b.born = tick_;
        b.stamped = tick_;
    }
    static const bool kStackOld = std::getenv("OMC_BEHAVIOR_STACK_OLD") != nullptr;
    static const bool kAtkOld = std::getenv("OMC_BEHAVIOR_ATK_SPEED_OLD") != nullptr;
    const Fixed one = Fixed::from_int(1);
    auto atk_on = [&](const BehaviorInstance& x) { return x.atk_speed_mult.raw() > 0 && x.atk_speed_mult.raw() != one.raw(); };
    static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    auto replace = [&](BehaviorInstance& e) {
        if (!kAtkOld && e.atk_speed_mult.raw() != b.atk_speed_mult.raw()) {
            if (atk_on(e)) u.atk_speed_mult = u.atk_speed_mult / e.atk_speed_mult;
            if (atk_on(b)) u.atk_speed_mult = u.atk_speed_mult * b.atk_speed_mult;
        }
        const Fixed tick_left = e.fx_timer;
        const bool keep_tick = !kBlindOld && e.fx_periodic != kNoEffect && e.fx_period.raw() == b.fx_period.raw();
        static const bool kDotRefreshOld = std::getenv("OMC_DOT_REFRESH_OLD") != nullptr;
        const Fixed dmg_left = e.dmg_timer;
        const bool keep_dmg = !kDotRefreshOld && e.fx_periodic == kNoEffect && b.fx_periodic == kNoEffect &&
                              e.dmg_per_tick.raw() > 0 && e.dmg_period.raw() > 0 &&
                              e.dmg_period.raw() == b.dmg_period.raw();
        const int kept_born = e.born;
        if (!innate_stats_old()) {
            u.supply_provides = u.supply_provides - e.food;
            u.hp_max = u.hp_max - e.life_max;
            if (!b.innate_full) {
                u.supply_provides = u.supply_provides + b.food;
                u.hp_max = u.hp_max + b.life_max;
            }
        }
        e = b;
        if (b.innate_full && !innate_stats_old()) {
            hold_innate_stats(e);
            sync_innate_stats(u);
        }
        if (!kBornOld) e.born = kept_born;
        if (keep_tick) e.fx_timer = tick_left;
        if (keep_dmg) e.dmg_timer = dmg_left;
        RuleAccess::switch_behaviors(*this, u);
        sync_shields_max(u);
    };
    if (b.kind != 0) {
        int32_t same = 0, mine = 0;
        BehaviorInstance* oldest = nullptr;
        BehaviorInstance* oldest_mine = nullptr;
        for (BehaviorInstance& e : u.behaviors) {
            if (e.kind != b.kind || e.src != b.src) continue;
            ++same;
            if (!oldest || e.timer < oldest->timer) oldest = &e;
            if (e.caster == b.caster) {
                ++mine;
                if (!oldest_mine || e.timer < oldest_mine->timer) oldest_mine = &e;
            }
            if (!kStackOld && b.refresh_stack && !e.permanent && e.timer < b.timer) {
                e.timer = b.timer;
                if (!kBornOld) e.stamped = tick_;
            }
        }
        if (!kStackOld && oldest_mine && b.max_stack_caster > 0 && mine >= b.max_stack_caster) {
            replace(*oldest_mine);
            return false;
        }
        if (oldest && (b.max_stack == 1 || (b.max_stack > 1 && same >= b.max_stack))) {
            replace(*oldest);
            return false;
        }
    }
    if (!kAtkOld && atk_on(b)) u.atk_speed_mult = u.atk_speed_mult * b.atk_speed_mult;
    u.behaviors.push_back(b);
    if (b.innate_full) {
        hold_innate_stats(u.behaviors.back());
        sync_innate_stats(u);
        RuleAccess::switch_behaviors(*this, u);
        return true;
    }
    u.supply_provides = u.supply_provides + b.food;
    u.hp_max = u.hp_max + b.life_max;
    sync_shields_max(u);
    if (b.sight_bonus.raw() > 0) grid_touch(u);
    RuleAccess::switch_behaviors(*this, u);
    return true;
}

Fixed World::behavior_speed_mult(const Unit& u) {
    Fixed m = Fixed::from_int(1);
    for (const BehaviorInstance& b : u.behaviors)
        if (!innate_switched_off(b)) m = m * b.speed_mult;
    return m;
}

Fixed World::behavior_weapon_bonus(const Unit& u, std::uint32_t target_attrs) {
    Fixed bonus;
    for (const BehaviorInstance& b : u.behaviors)
        if (b.wpn_bonus_attr != 0 && (target_attrs & b.wpn_bonus_attr) != 0 && !innate_switched_off(b))
            bonus = bonus + b.wpn_bonus_amount;
    return bonus;
}

bool World::behavior_stunned(const Unit& u) {
    for (const BehaviorInstance& b : u.behaviors)
        if (b.stun && !innate_switched_off(b)) return true;
    return false;
}

bool World::behavior_rooted(const Unit& u) {
    for (const BehaviorInstance& b : u.behaviors)
        if ((b.root || b.stun) && !innate_switched_off(b)) return true;
    return false;
}

bool World::regen_off(const Unit& u, bool BehaviorInstance::*flag) {
    static const bool kOld = std::getenv("OMC_REGEN_SUPPRESS_OLD") != nullptr;
    if (kOld) return false;
    for (const BehaviorInstance& b : u.behaviors)
        if (b.*flag && (b.permanent || b.timer.raw() > 0) && !innate_switched_off(b)) return true;
    return false;
}

void World::step_auras() {
    bool any = false;
    for (const uint32_t id : scan_ids_)
        if (const Unit& s = units_[id]; s.alive && s.aura_dmg_reduction.raw() > 0 && s.aura_radius.raw() > 0) { any = true; break; }
    if (!any) return;
    for (Unit& u : units_) u.aura_reduction = Fixed();
    for (const uint32_t sid : scan_ids_) {
        const Unit& s = units_[sid];
        if (!s.alive || s.aura_dmg_reduction.raw() <= 0 || s.aura_radius.raw() <= 0) continue;
        const Fixed r2 = sq(s.aura_radius);
        for (const uint32_t uid : scan_ids_) {
            Unit& u = units_[uid];
            if (!u.alive || !are_allied(u.player, s.player)) continue;
            const Fixed dx = u.x - s.x, dy = u.y - s.y;
            if (dx * dx + dy * dy > r2) continue;
            if (s.aura_dmg_reduction > u.aura_reduction) u.aura_reduction = s.aura_dmg_reduction;
        }
    }
}

void World::step_power() {
    bool any = false;
    for (const uint32_t id : scan_ids_)
        if (const Unit& u = units_[id]; u.alive && u.needs_power) { any = true; break; }
    if (!any) return;
    effect_state_.power_sources.clear();
    for (const uint32_t id : scan_ids_)
        if (const Unit& s = units_[id]; s.alive && !s.constructing && s.power_radius.raw() > 0) effect_state_.power_sources.push_back(s.id);
    for (const uint32_t id : scan_ids_) {
        Unit& u = units_[id];
        if (!u.alive || !u.needs_power) continue;
        bool on = false;
        for (const uint32_t sid : effect_state_.power_sources) {
            const Unit& s = units_[sid];
            if (!are_allied(s.player, u.player)) continue;
            const Fixed dx = u.x - s.x, dy = u.y - s.y;
            if (dx * dx + dy * dy <= sq(s.power_radius)) { on = true; break; }
        }
        u.powered = on;
    }
}

void World::step_cloak_field() {
    bool any = false;
    for (const uint32_t id : scan_ids_)
        if (const Unit& s = units_[id]; s.alive && s.cloak_field_radius.raw() > 0) { any = true; break; }
    if (!any) return;
    for (Unit& u : units_) u.field_cloaked = false;
    for (const uint32_t sid : scan_ids_) {
        const Unit& s = units_[sid];
        if (!s.alive || s.cloak_field_radius.raw() <= 0) continue;
        const Fixed r2 = sq(s.cloak_field_radius);
        for (const uint32_t uid : scan_ids_) {
            Unit& u = units_[uid];
            if (!u.alive || !are_allied(u.player, s.player)) continue;
            if (u.id == s.id && !s.cloak_field_self) continue;
            const Fixed dx = u.x - s.x, dy = u.y - s.y;
            if (dx * dx + dy * dy <= r2) u.field_cloaked = true;
        }
    }
}

Fixed World::behavior_armor(const Unit& u, bool shield) {
    Fixed a;
    for (const BehaviorInstance& b : u.behaviors)
        if (!(b.innate_full && b.disabled)) a = a + (shield ? b.shield_armor_bonus : b.life_armor_bonus);
    return a;
}

Fixed World::behavior_decel_mult(const Unit& u) {
    Fixed m = Fixed::from_int(1);
    for (const BehaviorInstance& b : u.behaviors)
        if (behavior_live(b)) m = m * b.decel_mult;
    return m;
}

Fixed World::behavior_speed_bonus(const Unit& u, int which) {
    Fixed s;
    for (const BehaviorInstance& b : u.behaviors)
        if (!b.disabled && behavior_live(b))
            s = s + (which == 0 ? b.speed_bonus : which == 1 ? b.accel_bonus : b.decel_bonus);
    return s;
}

Fixed World::behavior_accel_mult(const Unit& u) {
    Fixed m = Fixed::from_int(1);
    for (const BehaviorInstance& b : u.behaviors)
        if (behavior_live(b)) m = m * b.accel_mult;
    return m;
}

bool World::weapon_disabled(const Unit& u, std::uint32_t slot_tag) {
    if (slot_tag == 0) return false;
    for (const BehaviorInstance& b : u.behaviors) {
        if (b.disabled_weapons.empty() || !behavior_live(b)) continue;
        for (std::uint32_t t : b.disabled_weapons)
            if (t == slot_tag) return true;
    }
    return false;
}

Fixed World::behavior_speed_cap(const Unit& u) {
    Fixed best = Fixed::from_int(-1);
    for (const BehaviorInstance& b : u.behaviors) {
        if (b.speed_cap.raw() < 0 || !behavior_live(b)) continue;
        if (best.raw() < 0 || b.speed_cap < best) best = b.speed_cap;
    }
    return best;
}

Fixed World::weapon_range_bonus(const Unit& u) const {
    Fixed a;
    for (const BehaviorInstance& b : u.behaviors)
        if (behavior_live(b)) a = a + b.weapon_range;
    return a;
}

Fixed World::ranged_range_bonus(const Unit& u) const {
    Fixed a;
    for (const BehaviorInstance& b : u.behaviors)
        if (behavior_live(b) && !b.disabled) a = a + b.ranged_range;
    return a;
}

bool World::is_charging(uint32_t id) const {
    if (id >= units_.size()) return false;
    for (const BehaviorInstance& b : units_[id].behaviors)
        if (b.kind == kChargeBehaviorKind && b.timer.raw() > 0) return true;
    return false;
}

void World::apply_stat_mod(uint32_t target, StatKind stat, Fixed delta, Fixed duration) {
    if (target >= units_.size()) return;
    apply_stat_delta(units_[target], stat, delta);
    StatModInstance m;
    m.target = target;
    m.stat = stat;
    m.delta = delta;
    m.timer = duration.raw() > 0 ? duration : Fixed::from_raw(1);
    effect_state_.stat_mods.push_back(m);
}

bool World::field_covers(const Unit& s, Fixed x, Fixed y, int32_t player) const {
    if (!s.alive || s.constructing || s.power_radius.raw() <= 0 || !are_allied(s.player, player))
        return false;
    const Fixed dx = x - s.x, dy = y - s.y;
    if (dx * dx + dy * dy > sq(s.power_radius)) return false;
    if (!s.power_reaches_higher && nav_.configured()) {
        int sx = 0, sy = 0, tx = 0, ty = 0;
        nav_.to_cell(s.x, s.y, sx, sy);
        nav_.to_cell(x, y, tx, ty);
        if (nav_.level_cell(tx, ty) > nav_.level_cell(sx, sy)) return false;
    }
    return true;
}

int World::enabler_level_at(Fixed x, Fixed y, int32_t player) const {
    int lvl = 0;
    for (const Unit& s : units_) {
        if (!s.alive || s.constructing || s.enabler_radius.raw() <= 0 || s.enabler_level <= lvl ||
            !are_allied(s.player, player))
            continue;
        const Fixed dx = x - s.x, dy = y - s.y;
        if (dx * dx + dy * dy <= sq(s.enabler_radius)) lvl = s.enabler_level;
    }
    return lvl;
}

int World::power_level_at(Fixed x, Fixed y, int32_t player) const {
    int lvl = 0;
    for (const Unit& s : units_)
        if (field_covers(s, x, y, player)) lvl = std::max(lvl, field_level(s));
    return lvl;
}

void World::apply_stat_delta(Unit& u, StatKind stat, Fixed d) {
    switch (stat) {
        case StatKind::Armor: u.armor = u.armor + d; break;
        case StatKind::WeaponDamage: u.wpn_damage = u.wpn_damage + d; break;
        case StatKind::WeaponRange: u.wpn_range = u.wpn_range + d; break;
        case StatKind::LifeMax:
            u.hp_max = u.hp_max + d;
            if (u.hp > u.hp_max) u.hp = u.hp_max;
            break;
    }
}

Fixed World::response_clamp(const Unit& u, Fixed eff, std::uint8_t kind) const {
    for (const BehaviorInstance& b : u.behaviors) {
        if (b.resp_clamp_min.raw() <= 0 && b.resp_clamp_max.raw() <= 0) continue;
        if (b.switched_off || b.resp_missed || !(b.resp_kinds & kind) || !(b.permanent || b.timer.raw() > 0) || (b.innate && !innate_enabled(u, b))) continue;
        if (eff < b.resp_min) continue;
        if (b.resp_clamp_max.raw() > 0 && eff > b.resp_clamp_max) eff = b.resp_clamp_max;
        if (eff < b.resp_clamp_min) eff = b.resp_clamp_min;
        return eff;
    }
    return eff;
}

void World::behavior_stats_end(Unit& u, BehaviorInstance& b) {
    if (b.food.raw() == 0 && b.life_max.raw() == 0) return;
    u.supply_provides = u.supply_provides - b.food;
    u.hp_max = u.hp_max - b.life_max;
    if (u.hp > u.hp_max) u.hp = u.hp_max;
    b.food = Fixed();
    b.life_max = Fixed();
}

}
