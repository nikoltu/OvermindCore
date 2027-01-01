#pragma once

#include "omc/sim/types.hpp"

namespace omc::sim {

inline bool has_owner_need(const BehaviorInstance& b) {
    for (const std::uint16_t r : b.dis_roots)
        if (b.dis_ops[r].owner_need >= 0) return true;
    return false;
}

inline bool behavior_counts(const BehaviorInstance& b) { return !b.disabled && behavior_live(b); }

inline Fixed floored_speed(const Unit& u, Fixed speed) {
    if (speed.raw() < 0 || (u.speed.raw() <= 0 && u.speed_air.raw() <= 0)) return speed;
    for (const BehaviorInstance& b : u.behaviors)
        if (b.speed_floor > speed && behavior_counts(b)) speed = b.speed_floor;
    return speed;
}

inline Fixed unit_sight(const Unit& u, Fixed base) {
    if (u.behaviors.empty() || base.raw() <= 0) return base;
    Fixed cap = Fixed::from_int(-1);
    for (const BehaviorInstance& b : u.behaviors)
        if (b.sight_bonus.raw() != 0 && behavior_counts(b)) base = base + b.sight_bonus;
    if (base.raw() < 0) base = Fixed();
    for (const BehaviorInstance& b : u.behaviors)
        if (b.sight_cap.raw() >= 0 && behavior_counts(b) && (cap.raw() < 0 || b.sight_cap < cap)) cap = b.sight_cap;
    return cap.raw() >= 0 && base > cap ? cap : base;
}

inline Fixed behavior_scaled(const Unit& u, Fixed BehaviorExtras::*part, Fixed value) {
    const Fixed one = Fixed::from_int(1);
    for (const BehaviorInstance& b : u.behaviors)
        if (b.*part != one && behavior_counts(b)) value = value * b.*part;
    return value;
}

inline Fixed unit_dt(const Unit& u, Fixed dt) {
    const Fixed one = Fixed::from_int(1);
    for (const BehaviorInstance& b : u.behaviors)
        if (b.time_scale.raw() != one.raw() && behavior_counts(b)) dt = dt * b.time_scale;
    return dt;
}

inline Fixed behavior_clock(const BehaviorInstance& b, Fixed scaled_dt, Fixed real_dt) {
    return scaled_dt.raw() <= 0 && b.time_scale.raw() <= 0 ? real_dt : scaled_dt;
}

inline constexpr bool kShieldsRiseWithLargest = false;

inline void sync_shields_max(Unit& u) {
    if (u.behaviors.empty() && u.shields_added.raw() == 0) return;
    Fixed want;
    for (const BehaviorInstance& b : u.behaviors)
        if (b.shields_max.raw() != 0 && behavior_counts(b)) want = want + b.shields_max;
    if (want == u.shields_added) return;
    const Fixed grown = want - u.shields_added;
    u.shields_added = want;
    u.shields_max = u.shields_max + grown;
    if (kShieldsRiseWithLargest && grown.raw() > 0) u.shields = u.shields + grown;
    if (u.shields > u.shields_max) u.shields = u.shields_max;
}

}
