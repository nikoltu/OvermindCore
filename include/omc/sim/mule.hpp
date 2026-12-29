#pragma once

#include <cstdint>
#include <vector>

#include "omc/core/fixed.hpp"
#include "omc/sim/types.hpp"

namespace omc::sim {

class World;

class MuleSystem {
public:
    struct MuleStats {
        int32_t carry_amount = 25;
        Fixed hp = Fixed::from_int(60);
        Fixed speed = Fixed::from_ratio(63, 16);
        Fixed mine_time_mult = Fixed::from_ratio(41, 20);
        Fixed return_delay = Fixed::from_ratio(1, 2);
        Fixed radius = Fixed::from_ratio(3, 8);
    };
    static constexpr int kLifetimeSeconds = 90;

    std::uint32_t calldown(World& world, int32_t player, Fixed x, Fixed y, std::uint32_t node,
                           std::uint32_t depot, Fixed lifetime);
    std::uint32_t calldown(World& world, int32_t player, Fixed x, Fixed y, std::uint32_t node,
                           std::uint32_t depot, Fixed lifetime, const MuleStats& st);

    int active_count() const {
        int n = 0;
        for (const Mule& m : mules_)
            if (m.active) ++n;
        return n;
    }

    void advance(World& world, Fixed dt);

private:
    struct Mule {
        std::uint32_t id = kNoTarget;
        Fixed remaining;
        bool active = true;
    };
    std::vector<Mule> mules_;
};

}
