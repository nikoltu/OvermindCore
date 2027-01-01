#include "omc/sim/custom_resource.hpp"
#include "omc/sim/lifted_marks.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/script_access.hpp"
#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/sim/set_down.hpp"
#include "omc/sim/transport.hpp"
#include "omc/sim/weapon.hpp"

namespace omc::sim {

bool World::begin_burrow(uint32_t id, bool down, Fixed flag_at, Fixed total) {
    return begin_burrow(id, down, flag_at, total, Fixed(), Fixed());
}

bool World::begin_burrow(uint32_t id, bool down, Fixed flag_at, Fixed total, Fixed delay_min, Fixed delay_max) {
    if (id >= units_.size() || !units_[id].alive || units_[id].burrow_timer.raw() > 0) return false;
    Unit& u = units_[id];
    u.orders.clear();
    static const bool kBurrowDelayOld = std::getenv("OMC_BURROW_DELAY_OLD") != nullptr;
    Fixed delay;
    if (!kBurrowDelayOld && delay_max > delay_min && flag_at.raw() > 0) {
        Rng own(seed_ ^ ((uint64_t(id) + 1) * 0x9E3779B97F4A7C15ull) ^ ((uint64_t(tick_) + 1) * 0xC2B2AE3D27D4EB4Full));
        const Fixed u01 = Fixed::from_ratio(int(own.below(4096)), 4096);
        const Fixed drawn = delay_min + (delay_max - delay_min) * u01;
        if (drawn.raw() >= 0) delay = Fixed::from_ratio((drawn * Fixed::from_int(kTicksPerSecond)).floor() + 1, kTicksPerSecond);
    }
    if (flag_at.raw() <= 0) set_burrowed(*this, id, down);
    if (total.raw() <= 0 || total < flag_at) total = flag_at;
    if (delay.raw() > 0) {
        const Fixed tick = Fixed::from_ratio(1, kTicksPerSecond);
        flag_at = delay + flag_at - tick;
        total = delay + total;
    }
    if (total.raw() <= 0) return true;
    u.burrow_to = down;
    u.burrow_flag_in = flag_at.raw() > 0 ? flag_at : Fixed();
    u.burrow_timer = total;
    u.burrow_total = total;
    return true;
}

void World::morph_become(Unit& u, int32_t proto, bool vitals) {
    if (proto < 0 || proto >= int32_t(spawn_protos_.size())) return;
    const uint32_t keep_id = u.id;
    const int32_t keep_player = u.player;
    const Fixed keep_x = u.x, keep_y = u.y;
    const Fixed keep_hp = u.hp, keep_shields = u.shields;
    const Fixed keep_hp_max = u.hp_max, keep_shields_max = u.shields_max;
    const Fixed keep_innate_life = held_life(u, true);
    const Fixed keep_shields_added = u.shields_added;
    const int32_t keep_sp = u.spawner_proto, keep_scap = u.spawner_cap;
    const int32_t keep_shard = u.spawner_hard_cap;
    const Fixed keep_sper = u.spawner_period, keep_stimer = u.spawner_timer;
    const int32_t keep_ip = u.inject_proto, keep_icnt = u.inject_count;
    const Fixed keep_itimer = u.inject_timer;
    const int32_t keep_istack = u.inject_stack, keep_istack_cnt = u.inject_stack_count;
    const Fixed keep_istack_per = u.inject_stack_period;
    const Fixed keep_zx = u.zone_x, keep_zy = u.zone_y, keep_zr = u.zone_radius;
    const Fixed keep_mtimer = u.morph_timer, keep_mtotal = u.morph_total;
    const Fixed keep_heal_life = u.morph_heal_life_frac, keep_heal_shield = u.morph_heal_shield_frac;
    const uint32_t keep_fin = u.morph_finish_beh;
    const int32_t keep_mproto = u.morph_proto;
    const bool keep_pair = u.morph_pair, keep_staged = u.morph_staged;
    std::vector<MorphStep> keep_steps = std::move(u.morph_steps);
    std::vector<uint32_t> keep_beh_off = std::move(u.morph_beh_off);
    std::vector<BehaviorInstance> keep_perm;
    Fixed keep_food, keep_life;
    for (const BehaviorInstance& b : u.behaviors)
        if ((rules_.morph_keep_behaviors || b.permanent) && !b.innate) {
            keep_perm.push_back(b);
            keep_food = keep_food + b.food;
            keep_life = keep_life + b.life_max;
        }
    const Fixed keep_atk = u.atk_speed_mult;
    const std::uint16_t keep_script = u.script_states;
    static const bool kHeldOld = std::getenv("OMC_MORPH_HELD_OLD") != nullptr;
    static const bool kOwnerOld = std::getenv("OMC_MORPH_OWNER_UPGRADES_OLD") != nullptr;
    const bool keep_hidden = u.hidden && !kHeldOld;
    const bool keep_paused = u.script_paused && !kHeldOld;
    const bool keep_named = u.upgrades_named && !kOwnerOld;
    std::vector<std::string> keep_held = std::move(u.upgrades_held);
    const Fixed keep_chrono = u.chrono_timer, keep_chrono_mult = u.chrono_mult;
    const CreepHold creep_was = creep_hold(u);
    const LiftPose keep_lift = lift_pose(u);
    const bool keep_orders_flag = u.morph_keep_orders;
    std::vector<Order> keep_orders;
    if (keep_orders_flag) keep_orders = std::move(u.orders);
    std::vector<Order> keep_parked;
    if (!queue_behind_land_old()) keep_parked = std::move(u.after_build);
    const bool reshaped = ScriptAccess::leave_ground_to_change(*this, u, spawn_protos_[size_t(proto)]);
    const RallyRows keep_rally = SetDown::rows(u);
    const uint32_t keep_host = u.addon_host, keep_body = u.addon_body;
    const int32_t keep_kind = u.addon_body_kind;
    u = spawn_protos_[size_t(proto)];
    SetDown::keep_rows(keep_rally, u);
    u.script_states = keep_script;
    if (keep_hidden) u.hidden = true;
    if (keep_paused) u.script_paused = true;
    if (keep_named) {
        u.upgrades_named = u.upgrades_owed = true;
        u.upgrades_held = std::move(keep_held);
    }
    u.after_build = std::move(keep_parked);
    if (keep_orders_flag) {
        u.orders = std::move(keep_orders);
        u.morph_keep_orders = true;
    }
    if (rules_.morph_keep_behaviors) {
        u.atk_speed_mult = keep_atk;
        u.chrono_timer = keep_chrono;
        u.chrono_mult = keep_chrono_mult;
        u.supply_provides = u.supply_provides + keep_food;
        if (vitals) u.hp_max = u.hp_max + keep_life;
    }
    u.id = keep_id;
    u.player = keep_player;
    u.x = keep_x;
    u.y = keep_y;
    if (reshaped) register_footprint_block(u.id);
    RuleAccess::keep_addon_link(*this, u, keep_host, keep_kind);
    RuleAccess::keep_own_addon(*this, u.id, keep_body);
    creep_follow_type(u, creep_was);
    if (keep_sp >= 0) {
        u.spawner_proto = keep_sp;
        u.spawner_cap = keep_scap;
        u.spawner_hard_cap = keep_shard;
        u.spawner_period = keep_sper;
        u.spawner_timer = keep_stimer;
    }
    if (keep_ip >= 0) {
        u.inject_proto = keep_ip;
        u.inject_count = keep_icnt;
        u.inject_timer = keep_itimer;
        u.inject_stack = keep_istack;
        u.inject_stack_count = keep_istack_cnt;
        u.inject_stack_period = keep_istack_per;
    }
    if (keep_zr.raw() > 0) {
        u.zone_x = keep_zx;
        u.zone_y = keep_zy;
        u.zone_radius = keep_zr;
    }
    u.behaviors.insert(u.behaviors.end(), keep_perm.begin(), keep_perm.end());
    static const bool kLiftOld = std::getenv("OMC_MORPH_LIFT_OLD") != nullptr;
    if (!kLiftOld) carry_lift(u, keep_lift);
    if (!effect_state_.innate_behaviors.empty()) apply_innate_behaviors(u);
    keep_lifted(u);
    if (!combat_.weapon_side_fx.empty() || !combat_.strike_index.empty() || !combat_.weapon_delay.empty()) assign_weapon_side_fx(u);
    if (keep_mproto >= 0) u.morph_beh_off = std::move(keep_beh_off);
    if (keep_staged) {
        u.morph_timer = keep_mtimer;
        u.morph_total = keep_mtotal;
        u.morph_heal_life_frac = keep_heal_life;
        u.morph_heal_shield_frac = keep_heal_shield;
        u.morph_finish_beh = keep_fin;
        u.morph_proto = keep_mproto;
        u.morph_pair = keep_pair;
        u.morph_staged = true;
        u.morph_steps = std::move(keep_steps);
    }
    if (!vitals) {
        u.hp = keep_hp;
        u.hp_max = keep_hp_max - keep_innate_life + held_life(u, true);
        if (u.hp > u.hp_max) u.hp = u.hp_max;
        u.shields = keep_shields;
        u.shields_max = keep_shields_max;
        u.shields_added = keep_shields_added;
        const Fixed hp = u.hp, hp_max = u.hp_max;
        if (rules_.unit_refold) rules_.unit_refold(u);
        static const bool kUpgradeOld = std::getenv("OMC_MORPH_VITALS_UPGRADE_OLD") != nullptr;
        if (!kUpgradeOld) {
            u.hp = hp;
            u.hp_max = hp_max;
            u.shields = keep_shields;
            u.shields_max = keep_shields_max;
        }
        grid_touch(u);
        return;
    }
    if (rules_.unit_refold) rules_.unit_refold(u);
    sync_shields_max(u);
    u.hp = keep_hp < u.hp_max ? keep_hp : u.hp_max;
    u.shields = keep_shields < u.shields_max ? keep_shields : u.shields_max;
    if (rules_.morph_vital_fraction) {
        if (keep_hp_max.raw() > 0 && u.hp_max.raw() > 0 && keep_hp_max != u.hp_max)
            u.hp = Fixed::from_raw(int32_t(int64_t(keep_hp.raw()) * u.hp_max.raw() / keep_hp_max.raw()));
        if (keep_shields_max.raw() > 0 && u.shields_max.raw() > 0 && keep_shields_max != u.shields_max)
            u.shields = Fixed::from_raw(int32_t(int64_t(keep_shields.raw()) * u.shields_max.raw() / keep_shields_max.raw()));
        if (u.hp > u.hp_max) u.hp = u.hp_max;
        if (u.shields > u.shields_max) u.shields = u.shields_max;
    }
    grid_touch(u);
}

void World::morph_vitals(Unit& u, int32_t proto) {
    if (proto < 0 || proto >= int32_t(spawn_protos_.size())) return;
    static const bool kUpgradeOld = std::getenv("OMC_MORPH_VITALS_UPGRADE_OLD") != nullptr;
    Unit p = spawn_protos_[size_t(proto)];
    if (!kUpgradeOld && rules_.unit_refold) {
        p.player = u.player;
        rules_.unit_refold(p);
    }
    const Fixed keep_hp = u.hp, keep_shields = u.shields;
    const Fixed keep_hp_max = u.hp_max, keep_shields_max = u.shields_max;
    u.hp_max = p.hp_max + held_life(u, false);
    u.shields_max = p.shields_max;
    u.shields_added = Fixed();
    sync_shields_max(u);
    u.hp = keep_hp < u.hp_max ? keep_hp : u.hp_max;
    u.shields = keep_shields < u.shields_max ? keep_shields : u.shields_max;
    if (rules_.morph_vital_fraction) {
        if (keep_hp_max.raw() > 0 && u.hp_max.raw() > 0 && keep_hp_max != u.hp_max)
            u.hp = Fixed::from_raw(int32_t(int64_t(keep_hp.raw()) * u.hp_max.raw() / keep_hp_max.raw()));
        if (keep_shields_max.raw() > 0 && u.shields_max.raw() > 0 && keep_shields_max != u.shields_max)
            u.shields = Fixed::from_raw(int32_t(int64_t(keep_shields.raw()) * u.shields_max.raw() / keep_shields_max.raw()));
        if (u.hp > u.hp_max) u.hp = u.hp_max;
        if (u.shields > u.shields_max) u.shields = u.shields_max;
    }
}

void ScriptAccess::set_value(Unit& u, ScriptValue which, Fixed value) {
    const auto at = std::find_if(u.script_values.begin(), u.script_values.end(), [&](const auto& v) { return v.first == which; });
    if (at == u.script_values.end()) u.script_values.emplace_back(which, value);
    else at->second = value;
}

void ScriptAccess::change_form(World& w, Unit& u, std::int32_t proto, bool type, bool vitals) {
    static const bool kOld = std::getenv("OMC_MORPH_WRITTEN_OLD") != nullptr;
    const Fixed hp = u.hp, hp_max = u.hp_max - World::held_life(u, true), shields = u.shields, shields_max = u.shields_max, energy = u.energy, energy_max = u.energy_max;
    const Fixed whole_life = u.whole_life, lowered_life = u.lowered_life, whole_shields = u.whole_shields, lowered_shields = u.lowered_shields;
    const std::vector<std::pair<std::uint8_t, Fixed>> values = u.script_values;
    if (type) w.morph_become(u, proto, vitals);
    else w.morph_vitals(u, proto);
    if (kOld) return;
    u.script_values = values;
    bool keep_life = !vitals, keep_shields = !vitals, keep_energy = false;
    for (const auto& [which, value] : values) {
        keep_life = keep_life || which == kScriptLifeMax;
        keep_shields = keep_shields || which == kScriptShieldsMax;
        keep_energy = keep_energy || which == kScriptEnergyMax;
        if (which == kScriptSpeed && type && u.speed.raw() > 0) u.speed = value;
        if (which == kScriptLifeRegen && type) u.life_regen = value;
        if (which == kScriptShieldRegen && type) u.shield_regen_rate = value;
        if (which == kScriptEnergyRegen && type) u.energy_regen = value;
    }
    u.whole_life = u.lowered_life = u.whole_shields = u.lowered_shields = Fixed();
    if (keep_life) {
        if (vitals) u.hp_max = hp_max + World::held_life(u, true);
        if (vitals) u.hp = hp < u.hp_max ? hp : u.hp_max;
        u.whole_life = whole_life;
        u.lowered_life = lowered_life;
    }
    if (keep_shields) {
        if (vitals) u.shields_max = shields_max;
        if (vitals) u.shields = shields < u.shields_max ? shields : u.shields_max;
        u.whole_shields = whole_shields;
        u.lowered_shields = lowered_shields;
    }
    if (!type) return;
    if (keep_energy) u.energy_max = energy_max;
    if (energy_max.raw() > 0 && u.energy_max.raw() > 0) u.energy = energy < u.energy_max ? energy : u.energy_max;
}

void World::morph_finish(Unit& u) {
    const Fixed heal_life = u.morph_heal_life_frac, heal_shield = u.morph_heal_shield_frac;
    const bool morph_pair = u.morph_pair;
    const int32_t morph_target = u.morph_proto;
    const uint32_t finish_beh = u.morph_finish_beh;
    ScriptAccess::tap_morph(*this, u, kStageMorphEnd);
    if (!u.morph_staged) ScriptAccess::change_form(*this, u, u.morph_proto, true, true);
    grid_touch(u);
    drop_morph_behaviors(u);
    production_.morph_origin.erase(u.id);
    u.morph_keep_orders = false;
    u.morph_proto = -1;
    u.morph_timer = Fixed();
    u.morph_total = Fixed();
    u.morph_finish_beh = 0;
    u.morph_staged = false;
    u.morph_steps.clear();
    u.morph_heal_life_frac = spawn_protos_[size_t(morph_target)].morph_heal_life_frac;
    u.morph_heal_shield_frac = spawn_protos_[size_t(morph_target)].morph_heal_shield_frac;
    u.morph_pair = spawn_protos_[size_t(morph_target)].morph_pair;
    if (finish_beh != 0) {
        bool already = false;
        for (const BehaviorInstance& b : u.behaviors)
            if (b.permanent && b.src == finish_beh) already = true;
        if (!already) {
            BehaviorInstance perm;
            perm.src = finish_beh;
            perm.permanent = true;
            u.behaviors.push_back(perm);
        }
    }
    if (heal_life.raw() > 0) {
        u.hp = u.hp + u.hp_max * heal_life;
        if (u.hp > u.hp_max) u.hp = u.hp_max;
    }
    if (heal_shield.raw() > 0) {
        u.shields = u.shields + u.shields_max * heal_shield;
        if (u.shields > u.shields_max) u.shields = u.shields_max;
    }
    if (morph_pair) effect_state_.pending_spawns.push_back({morph_target, 1, u.x, u.y, u.player, kNoTarget, false});
    static const bool kUprootOld = std::getenv("OMC_UPROOT_RELEASE_OLD") != nullptr;
    if (!kUprootOld && u.alive && !u.flying && u.speed.raw() == 0 && !u.footprint_offsets.empty() &&
        (u.attributes & kAttrStructure) != 0) {
        bool held = false;
        for (const Destructible& d : map_.destructibles)
            if (d.id == u.id && !d.cleared) held = true;
        if (!held) register_footprint_block(u.id);
    }
}

bool World::cancel_morph(uint32_t id) {
    if (id >= units_.size() || units_[id].morph_proto < 0) return false;
    Unit& u = units_[id];
    ScriptAccess::tap_morph(*this, u, kStageCancel);
    if (auto it = production_.morph_origin.find(id); it != production_.morph_origin.end()) {
        Unit o = it->second;
        production_.morph_origin.erase(it);
        const Fixed hp = u.hp, hp_max = u.hp_max, sh = u.shields, sh_max = u.shields_max;
        o.id = u.id;
        static const bool kScriptOld = std::getenv("OMC_CANCEL_MORPH_SCRIPT_OLD") != nullptr;
        static const bool kOwnerOld = std::getenv("OMC_MORPH_OWNER_UPGRADES_OLD") != nullptr;
        if (!kScriptOld) {
            o.script_states = u.script_states;
            o.script_paused = u.script_paused;
            o.hidden = u.hidden;
            o.abils_off = u.abils_off;
            o.orders_off = u.orders_off;
        }
        const bool captured = o.player != u.player && !kOwnerOld;
        if (!captured) o.player = u.player;
        o.x = u.x;
        o.y = u.y;
        if (rules_.morph_keep_behaviors) {
            Fixed was_food, was_life, now_food, now_life;
            for (const BehaviorInstance& b : o.behaviors) {
                was_food = was_food + b.food;
                was_life = was_life + b.life_max;
            }
            static const bool kInnateOld = std::getenv("OMC_CANCEL_MORPH_INNATE_OLD") != nullptr;
            std::vector<BehaviorInstance> kept;
            for (const BehaviorInstance& b : u.behaviors)
                if (kInnateOld || !b.innate) kept.push_back(b);
            if (!kInnateOld)
                for (const BehaviorInstance& b : o.behaviors)
                    if (b.innate) kept.push_back(b);
            for (const BehaviorInstance& b : kept) {
                now_food = now_food + b.food;
                now_life = now_life + b.life_max;
            }
            o.behaviors = std::move(kept);
            static const bool kLiftOld = std::getenv("OMC_CANCEL_MORPH_LIFT_OLD") != nullptr;
            if (!kLiftOld && o.lift_raised && !other_lift(o, nullptr)) set_down(o);
            static const bool kNewLiftOld = std::getenv("OMC_CANCEL_MORPH_NEW_LIFT_OLD") != nullptr;
            if (!kNewLiftOld && carry_lift(o, lift_pose(u))) o.orders.clear();
            o.morph_beh_off = u.morph_beh_off;
            o.supply_provides = o.supply_provides + now_food - was_food;
            o.hp_max = o.hp_max + now_life - was_life;
            o.atk_speed_mult = u.atk_speed_mult;
            o.chrono_timer = u.chrono_timer;
            o.chrono_mult = u.chrono_mult;
        }
        o.hp = hp_max.raw() > 0 ? Fixed::from_raw(int32_t(int64_t(hp.raw()) * o.hp_max.raw() / hp_max.raw())) : o.hp;
        o.shields = sh_max.raw() > 0 ? Fixed::from_raw(int32_t(int64_t(sh.raw()) * o.shields_max.raw() / sh_max.raw())) : o.shields;
        if (o.hp > o.hp_max) o.hp = o.hp_max;
        if (o.shields > o.shields_max) o.shields = o.shields_max;
        const CreepHold creep_was = creep_hold(u);
        const std::int32_t owner = u.player;
        SetDown::keep_rows(SetDown::rows(u), o);
        u = std::move(o);
        if (captured) {
            const bool held = std::any_of(u.behaviors.begin(), u.behaviors.end(), [](const BehaviorInstance& b) { return b.ctrl_orig_owner != -2; });
            ScriptAccess::change_owner(*this, u, owner, !held);
        }
        keep_lifted(u);
        creep_follow_type(u, creep_was);
    }
    drop_morph_behaviors(u);
    u.morph_delay = Fixed();
    u.morph_keep_orders = false;
    u.morph_proto = -1;
    u.morph_timer = Fixed();
    u.morph_total = Fixed();
    u.morph_finish_beh = 0;
    u.morph_staged = false;
    u.morph_steps.clear();
    return true;
}

bool World::cancel_depot_morph(uint32_t id) {
    if (id >= units_.size() || !units_[id].alive || units_[id].depot_timer.raw() <= 0) return false;
    Unit& u = units_[id];
    u.depot_timer = Fixed();
    u.depot_flag_in = Fixed();
    u.depot_queued = false;
    return true;
}

bool World::queue_depot_morph(uint32_t id, bool down, Fixed flag_at, Fixed total) {
    if (id >= units_.size() || !units_[id].alive || units_[id].depot_timer.raw() <= 0) return false;
    Unit& u = units_[id];
    if (u.depot_to == down) return false;
    u.depot_queued = true;
    u.depot_queued_to = down;
    u.depot_queued_flag = flag_at;
    u.depot_queued_total = total;
    return true;
}

bool World::begin_depot_morph(uint32_t id, bool down, Fixed flag_at, Fixed total) {
    if (id >= units_.size() || !units_[id].alive || units_[id].depot_timer.raw() > 0) return false;
    if (units_[id].lowered == down) return false;
    if (flag_at.raw() <= 0 && !(down ? lower(id) : raise(id))) return false;
    Unit& u = units_[id];
    if (total < flag_at) total = flag_at;
    if (total.raw() <= 0) return true;
    u.depot_to = down;
    u.depot_flag_in = flag_at.raw() > 0 ? flag_at : Fixed();
    u.depot_timer = total;
    return true;
}

void World::begin_morph(uint32_t id, int32_t proto, Fixed time, uint32_t finish_behavior,
                 std::vector<MorphStep> steps, MorphExtras extras) {
    if (id >= units_.size() || proto < 0 || proto >= int32_t(spawn_protos_.size())) return;
    if (morph_disabled(units_[id]) || units_[id].land_early) return;
    for (const MorphStep& s : steps)
        if (s.proto < 0 || s.proto >= int32_t(spawn_protos_.size())) return;
    if (reporting()) order_sink_->on_morph(tick_, id, spawn_protos_[std::size_t(proto)].catalog_id);
    std::stable_sort(steps.begin(), steps.end(), [](const MorphStep& a, const MorphStep& b) { return a.at < b.at; });
    Unit& u = units_[id];
    u.morph_proto = proto;
    u.morph_timer = time;
    u.morph_total = time;
    u.morph_finish_beh = finish_behavior;
    u.morph_staged = !steps.empty();
    u.morph_steps = std::move(steps);
    u.morph_delay = Fixed();
    u.morph_delay_loops = false;
    if (extras.delay_max > extras.delay_min) {
        const Fixed u01 = Fixed::from_ratio(int(rng_.below(4096)), 4096);
        u.morph_delay = extras.delay_min + (extras.delay_max - extras.delay_min) * u01;
        static const bool kDelayLoopsOld = std::getenv("OMC_MORPH_DELAY_LOOPS_OLD") != nullptr;
        if (!kDelayLoopsOld && u.morph_delay.raw() >= 0) {
            const int whole = (u.morph_delay * Fixed::from_int(kTicksPerSecond)).floor();
            u.morph_delay = Fixed::from_ratio(whole + 1, kTicksPerSecond);
            u.morph_delay_loops = true;
        }
    } else if (extras.delay_min.raw() > 0) {
        u.morph_delay = extras.delay_min;
    }
    if (u.morph_delay.raw() < 0) u.morph_delay = Fixed();
    for (BehaviorInstance& b : extras.behaviors_on) {
        bool have = false;
        for (const BehaviorInstance& o : u.behaviors)
            if (o.permanent && o.src == b.src) have = true;
        if (have) continue;
        b.permanent = true;
        u.behaviors.push_back(std::move(b));
    }
    u.morph_beh_off = std::move(extras.behaviors_off);
    production_.morph_origin.erase(id);
    ScriptAccess::tap_morph(*this, u, kStageMorphStart);
}

void World::drop_morph_behaviors(Unit& u) {
    if (u.morph_beh_off.empty()) return;
    const std::vector<uint32_t> off = std::move(u.morph_beh_off);
    u.morph_beh_off.clear();
    if (rules_.morph_keep_behaviors && !behavior_end_old())
        for (BehaviorInstance& b : u.behaviors)
            if (b.permanent && std::find(off.begin(), off.end(), b.src) != off.end()) end_behavior(u, b);
    u.behaviors.erase(std::remove_if(u.behaviors.begin(), u.behaviors.end(),
                                     [&](const BehaviorInstance& b) {
                                         return b.permanent && std::find(off.begin(), off.end(), b.src) != off.end();
                                     }),
                      u.behaviors.end());
}

const std::string& World::morph_shown_id(uint32_t id) const {
    static const std::string kNone;
    if (id >= units_.size()) return kNone;
    if (const Unit* o = morph_origin(id)) return o->catalog_id;
    return units_[id].catalog_id;
}

bool World::merge_units(uint32_t keep, uint32_t absorb, int32_t proto, Fixed time) {
    if (keep >= units_.size() || absorb >= units_.size() || keep == absorb) return false;
    if (proto < 0 || proto >= int32_t(spawn_protos_.size())) return false;
    Unit& a = units_[keep];
    Unit& b = units_[absorb];
    if (!a.alive || !b.alive || a.player != b.player) return false;
    b.alive = false;
    a.morph_proto = proto;
    a.morph_timer = time;
    return true;
}

bool World::phase_cancel(uint32_t adept) {
    if (adept >= units_.size()) return false;
    Unit& a = units_[adept];
    if (a.phase_timer.raw() <= 0) return false;
    if (a.phase_shade < units_.size()) units_[a.phase_shade].alive = false;
    end_phase(a);
    return true;
}

void World::end_phase(Unit& a) {
    a.phase_timer = Fixed();
    a.phase_shade = kNoTarget;
    if (a.phase_caster_tag != 0) {
        const uint32_t tag = a.phase_caster_tag;
        if (!behavior_end_old())
            for (BehaviorInstance& b : a.behaviors)
                if (b.src == tag) end_behavior(a, b);
        a.behaviors.erase(std::remove_if(a.behaviors.begin(), a.behaviors.end(),
                                         [tag](const BehaviorInstance& b) { return b.src == tag; }),
                          a.behaviors.end());
    }
    a.phase_caster_tag = a.phase_cancel_tag = 0;
}

}
