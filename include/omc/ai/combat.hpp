#pragma once

#include <cstdint>
#include <vector>

#include "omc/core/fixed.hpp"

namespace omc::sim {
class World;
}

namespace omc::ai {

class CombatController {
public:
    sim::Fixed caution = sim::Fixed::from_int(1);
    sim::Fixed retreat_hp_frac = sim::Fixed::from_ratio(1, 3);
    sim::Fixed engage_radius = sim::Fixed::from_int(12);

    enum class Stance { Idle, Engage, Retreat };

    Stance command(sim::World& world, const std::vector<std::uint32_t>& group, int32_t player,
                   sim::Fixed rally_x, sim::Fixed rally_y);
};

}
