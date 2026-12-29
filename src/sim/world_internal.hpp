#pragma once

#include "omc/sim/fixed_math.hpp"
#include "omc/sim/world.hpp"

namespace omc::sim {

inline constexpr Fixed kContactSlack = kNavContactSlack;

inline Fixed arrival_near(const Unit& u) { return u.radius + Fixed::from_ratio(1, 8); }

inline Fixed sep_of(const Unit& u) {
    if (u.sep_radius.raw() < 0) return Fixed();
    return u.sep_radius.raw() > 0 ? u.sep_radius : u.radius;
}

inline bool move_toward(Unit& u, Fixed tx, Fixed ty, Fixed step) {
    Fixed dx = tx - u.x, dy = ty - u.y;
    Fixed d2 = dx * dx + dy * dy;
    if (d2 <= step * step) {
        u.x = tx;
        u.y = ty;
        return true;
    }
    Fixed dist = isqrt(d2);
    if (dist.raw() > 0) {
        u.x = u.x + dx * step / dist;
        u.y = u.y + dy * step / dist;
    }
    return false;
}

inline Fixed raw_length(Fixed dx, Fixed dy) {
    const std::int64_t q = std::int64_t(dx.raw()) * dx.raw() + std::int64_t(dy.raw()) * dy.raw();
    if (q <= 0) return Fixed();
    std::int64_t lo = 0, hi = 0x7FFFFFFF;
    while (lo < hi) {
        const std::int64_t mid = lo + ((hi - lo + 1) >> 1);
        if (mid * mid <= q) lo = mid; else hi = mid - 1;
    }
    return Fixed::from_raw(std::int32_t(lo));
}

}
