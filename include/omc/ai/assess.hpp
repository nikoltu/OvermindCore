#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <limits>

#include "omc/core/fixed.hpp"
#include "omc/sim/types.hpp"
#include "omc/sim/world.hpp"

namespace omc::ai {

inline sim::Fixed unit_power(const sim::Unit& u) {
    using sim::Fixed;
    const Fixed ehp = u.hp + u.shields;
    if (ehp.raw() <= 0) return Fixed();
    if (u.wpn_damage.raw() <= 0 || u.wpn_period.raw() <= 0) return ehp;
    const Fixed dps = u.wpn_damage / u.wpn_period;
    return ehp + ehp * dps;
}

inline bool power_wrap_old() {
    static const bool kOld = std::getenv("OMC_AI_POWER_WRAP_OLD") != nullptr;
    return kOld;
}

inline std::int64_t unit_power_raw(const sim::Unit& u) {
    const std::int64_t ehp = std::int64_t(u.hp.raw()) + u.shields.raw();
    if (ehp <= 0) return 0;
    if (u.wpn_damage.raw() <= 0 || u.wpn_period.raw() <= 0) return ehp;
    const std::int64_t dps = (u.wpn_damage / u.wpn_period).raw();
    return ehp + ((ehp * dps) >> sim::Fixed::kShift);
}

inline bool armed(const sim::Unit& u) { return u.wpn_damage.raw() > 0 || u.wpn2_damage.raw() > 0; }

inline bool can_hit(const sim::Unit& u, bool flying) {
    const std::uint32_t plane = flying ? 2u : 1u;
    return (u.wpn_damage.raw() > 0 && (u.wpn_target_filter & plane) != 0) ||
           (u.wpn2_damage.raw() > 0 && (u.wpn2_target_filter & plane) != 0);
}

inline bool aboard(const sim::Unit& u) {
    static const bool kOld = std::getenv("OMC_AI_LOADED_SIGHT_OLD") != nullptr;
    return u.loaded && !kOld;
}

inline bool hidden_from(const sim::World& world, int32_t player, const sim::Unit& e) {
    if (aboard(e) || world.untargetable(e)) return true;
    if (!e.burrowed && !e.cloaked_effective()) return false;
    if (world.scan_reveals(player, e.x, e.y, true) || world.revealed_by_behavior(player, e)) return false;
    for (const sim::Unit& d : world.units()) {
        if (!d.alive || aboard(d) || d.detect_range.raw() <= 0 || !world.are_allied(d.player, player)) continue;
        const sim::Fixed dx = d.x - e.x, dy = d.y - e.y;
        if (dx * dx + dy * dy <= d.detect_range * d.detect_range) return false;
    }
    return true;
}

struct PowerScope {
    bool workers = true;
    sim::Fixed x, y, radius;
};

inline std::int64_t army_power_raw(const sim::World& world, int32_t player, const PowerScope& scope = PowerScope()) {
    std::int64_t total = 0;
    const sim::Fixed r2 = scope.radius * scope.radius;
    for (const sim::Unit& u : world.units()) {
        if (!u.alive || u.player != player || u.speed.raw() == 0) continue;
        if (!scope.workers && u.is_worker) continue;
        if (scope.radius.raw() > 0) {
            const sim::Fixed dx = u.x - scope.x, dy = u.y - scope.y;
            if (dx * dx + dy * dy > r2) continue;
        }
        total += power_wrap_old() ? unit_power(u).raw() : unit_power_raw(u);
    }
    return power_wrap_old() ? std::int64_t(std::int32_t(std::uint32_t(std::uint64_t(total)))) : total;
}

inline sim::Fixed army_power(const sim::World& world, int32_t player, sim::Fixed cx = sim::Fixed(),
                             sim::Fixed cy = sim::Fixed(), sim::Fixed radius = sim::Fixed()) {
    PowerScope scope;
    scope.x = cx;
    scope.y = cy;
    scope.radius = radius;
    const std::int64_t total = army_power_raw(world, player, scope);
    return sim::Fixed::from_raw(std::int32_t(std::min<std::int64_t>(total, std::numeric_limits<std::int32_t>::max())));
}

inline bool should_engage(sim::Fixed my_power, sim::Fixed enemy_power, sim::Fixed caution) {
    if (enemy_power.raw() <= 0) return true;
    return my_power >= enemy_power * caution;
}

inline bool should_engage_raw(std::int64_t my_power, std::int64_t enemy_power, sim::Fixed caution) {
    if (enemy_power <= 0) return true;
    if (power_wrap_old())
        return should_engage(sim::Fixed::from_raw(std::int32_t(my_power)), sim::Fixed::from_raw(std::int32_t(enemy_power)), caution);
    return my_power >= ((enemy_power * caution.raw()) >> sim::Fixed::kShift);
}

inline bool should_engage_local(const sim::World& world, int32_t player, int32_t enemy,
                                sim::Fixed cx, sim::Fixed cy, sim::Fixed radius,
                                sim::Fixed caution) {
    PowerScope scope;
    scope.x = cx;
    scope.y = cy;
    scope.radius = radius;
    return should_engage_raw(army_power_raw(world, player, scope), army_power_raw(world, enemy, scope), caution);
}

}
