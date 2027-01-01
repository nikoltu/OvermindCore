#include "omc/sim/rule_access.hpp"

namespace omc::sim {

void World::fire_from_hold(uint32_t passenger, uint32_t transport, int only) {
    Unit& p = units_[passenger];
    const Unit& t = units_[transport];
    if (p.x != t.x || p.y != t.y) {
        p.x = t.x;
        p.y = t.y;
        grid_touch(p);
    }
    if (p.hold_fire || attack_suppressed(p)) return;

    uint32_t found[2] = {kNoTarget, kNoTarget};
    for (int slot = 0; slot < 2; ++slot) {
        if (only >= 0 && slot != only) continue;
        const Fixed range = slot == 1 ? p.wpn2_range : p.wpn_range;
        const bool melee = slot == 1 ? p.wpn2_melee : p.wpn_melee;
        if ((slot == 1 ? p.wpn2_damage : p.wpn_damage).raw() <= 0) continue;
        const Fixed blind = weapon_range_bonus(p) + (melee ? Fixed() : ranged_range_bonus(p));
        if (blind.raw() < 0 && range + blind <= Fixed()) continue;
        const Fixed reach = range + t.relay_range_bonus;
        if (reach.raw() <= 0) continue;
        Unit eye = p;
        (slot == 1 ? eye.wpn_target_filter : eye.wpn2_target_filter) = 0;
        (slot == 1 ? eye.wpn2_range : eye.wpn_range) = reach;
        for (BehaviorInstance& b : eye.behaviors) b.scan_bonus = Fixed();
        const uint32_t at = acquire_target(eye, reach);
        if (at != kNoTarget && weapon_tree_ready(p, at, std::uint8_t(slot))) found[slot] = at;
    }
    const int slot = only >= 0 ? only : found[1] != kNoTarget && (found[0] == kNoTarget || p.wpn2_range > p.wpn_range) ? 1 : 0;
    const uint32_t target = found[slot];
    if (target == kNoTarget) return;

    const Fixed period = slot == 1 ? p.wpn2_period : p.wpn_period;
    const Fixed rd_min = slot == 1 ? p.wpn2_random_delay_min : p.wpn_random_delay_min;
    const Fixed rd_max = slot == 1 ? p.wpn2_random_delay_max : p.wpn_random_delay_max;
    if (slot == 1)
        apply_weapon_fire(passenger, target, p.wpn2_damage, p.wpn2_bonus_attr, p.wpn2_bonus_amount, p.wpn2_hits,
                          p.wpn2_armor_reduction, 1);
    else
        apply_weapon_fire(passenger, target, p.wpn_damage, p.wpn_bonus_attr, p.wpn_bonus_amount, p.wpn_hits,
                          p.wpn_armor_reduction, 0);
    if (events_.launch_log.size() < 4096) events_.launch_log.push_back({passenger, target, std::uint8_t(slot)});
    if (events_.shot_tap && events_.tap_shots.size() < 4096) events_.tap_shots.push_back({passenger, transport, target});
    Unit& shooter = units_[passenger];
    (only == 1 ? shooter.wpn2_cooldown : shooter.cooldown) = reload_after_shot(shooter, period, rd_min, rd_max);
}

void RuleAccess::fire_split_from_hold(World& w, uint32_t passenger, uint32_t transport, Fixed dt) {
    for (int slot = 0; slot < 2; ++slot) {
        Unit& p = w.units_[passenger];
        if (!p.alive || !p.loaded) return;
        Fixed& wait = slot == 1 ? p.wpn2_cooldown : p.cooldown;
        if (wait.raw() > 0) {
            wait = wait - unit_dt(p, dt);
            if (wait.raw() < 0) wait = Fixed();
        } else if (!w.weapon_disabled(p, slot == 1 ? p.wpn2_tag : p.wpn_tag)) {
            w.fire_from_hold(passenger, transport, slot);
        }
    }
}

}
