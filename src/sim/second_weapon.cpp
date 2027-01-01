#include "omc/core/env_once.hpp"
#include "omc/sim/rule_access.hpp"

namespace omc::sim {

namespace {

bool within_arc(const Unit& u, const Unit& o, bool turret, Fixed arc) {
    const Fixed dx = o.x - u.x, dy = o.y - u.y;
    if (dx.raw() == 0 && dy.raw() == 0) return true;
    Fixed facing = u.facing;
    if (turret) facing = u.turret_set ? u.turret_facing : u.facing + u.turret_start;
    const int32_t pi = trig_detail::kPi, full = trig_detail::kTwoPi;
    int32_t err = (fixed_atan2(dy, dx) - facing).raw() % full;
    if (err > pi) err -= full;
    else if (err < -pi) err += full;
    const int32_t limit = arc.raw() > 0
        ? int32_t(std::int64_t(pi) * arc.raw() / (std::int64_t(180) * Fixed::from_int(1).raw())) : pi / 16;
    return (err < 0 ? -err : err) <= limit;
}

}

void World::fire_free_slot(Unit& u, std::uint8_t slot) {
    const bool second = slot == 1;
    if (u.free_shot.timer.raw() > 0) return;
    if ((second ? u.wpn2_cooldown : u.cooldown).raw() > 0 || (second ? u.wpn2_damage : u.wpn_damage).raw() <= 0) return;
    if (u.hold_fire || power_disabled(u) || attack_suppressed(u) || weapon_disabled(u, second ? u.wpn2_tag : u.wpn_tag)) return;
    Fixed range = (second ? u.wpn2_range : u.wpn_range) + weapon_range_bonus(u);
    if (!(second ? u.wpn2_melee : u.wpn_melee)) range = range + ranged_range_bonus(u);
    if (range.raw() <= 0) return;

    uint32_t& other = second ? u.wpn_target_filter : u.wpn2_target_filter;
    const uint32_t kept = other;
    other = 0;
    const Fixed min_range = second ? u.wpn2_min_range : u.wpn_min_range;
    const auto reaches = [&](uint32_t id) {
        const Unit& o = units_[id];
        const Fixed edges = u.radius + o.radius, d2 = dist2(u, o), near = min_range + edges;
        return d2 <= sq(range + edges) && (min_range.raw() <= 0 || d2 >= near * near);
    };
    uint32_t at = u.target;
    if (at >= units_.size() || attack_target_refused(u, units_[at]) || !reaches(at)) at = acquire_target(u, range + u.radius);
    other = kept;
    if (at == kNoTarget || !reaches(at) || !weapon_tree_ready(u, at, slot)) return;
    const bool turret = rules_.turret_aim && u.turret_rate.raw() > 0;
    if (rules_.turn_limit && !within_arc(u, units_[at], turret, second ? u.wpn2_fire_arc : u.wpn_fire_arc)) return;

    if (second) u.wpn2_cooldown = reload_after_shot(u, u.wpn2_period, u.wpn2_random_delay_min, u.wpn2_random_delay_max);
    else u.cooldown = reload_after_shot(u, u.wpn_period, u.wpn_random_delay_min, u.wpn_random_delay_max);
    if (events_.launch_log.size() < 4096) events_.launch_log.push_back({u.id, at, slot});
    const Fixed damage = second ? u.wpn2_damage : u.wpn_damage, bonus = second ? u.wpn2_bonus_amount : u.wpn_bonus_amount;
    const Fixed armor = second ? u.wpn2_armor_reduction : u.wpn_armor_reduction;
    const Fixed speed = second ? u.wpn2_projectile_speed : u.wpn_projectile_speed;
    const uint32_t attr = second ? u.wpn2_bonus_attr : u.wpn_bonus_attr;
    const int hits = second ? u.wpn2_hits : u.wpn_hits;
    const Fixed point = second ? u.wpn2_damage_point : u.wpn_damage_point;
    if (rules_.attack_windup && point.raw() > 0 && !OMC_ENV_ONCE("OMC_FREE_SLOT_WINDUP_OLD")) {
        FreeShot& f = u.free_shot;
        f.timer = f.total = point;
        f.damage = damage;
        f.bonus = bonus;
        f.armor = armor;
        f.speed = rules_.projectile_travel ? speed : Fixed();
        f.reach = RuleAccess::shot_reach(*this, u, second);
        f.backswing = second ? u.wpn2_backswing : u.wpn_backswing;
        f.target = at;
        f.attr = attr;
        f.hits = hits;
        f.slot = slot;
        return;
    }
    if (rules_.projectile_travel && speed.raw() > 0) queue_projectile(u.id, u.x, u.y, at, speed, damage, attr, bonus, armor, hits, slot);
    else apply_weapon_fire(u.id, at, damage, attr, bonus, hits, armor, slot);
}

void RuleAccess::step_free_shot(World& w, Unit& u, Fixed dt) {
    u.free_shot.timer = u.free_shot.timer - unit_dt(u, dt);
    if (u.free_shot.timer.raw() > 0) return;
    const FreeShot f = u.free_shot;
    u.free_shot = FreeShot{};
    if (!u.alive || f.target >= w.units_.size() || !w.units_[f.target].alive) return;
    if (f.reach.raw() > 0 && World::dist2(u, w.units_[f.target]) > sq(f.reach + u.radius + w.units_[f.target].radius)) {
        (f.slot == 1 ? u.wpn2_cooldown : u.cooldown) = Fixed();
        return;
    }
    if (w.rules_.backswing && (u.orders.empty() || u.orders.front().type != OrderType::Move) && f.backswing + dt > u.backswing_timer)
        u.backswing_timer = f.backswing + dt;
    const uint32_t id = u.id;
    if (f.speed.raw() > 0) w.queue_projectile(id, u.x, u.y, f.target, f.speed, f.damage, f.attr, f.bonus, f.armor, f.hits, f.slot);
    else w.apply_weapon_fire(id, f.target, f.damage, f.attr, f.bonus, f.hits, f.armor, f.slot);
}

}
