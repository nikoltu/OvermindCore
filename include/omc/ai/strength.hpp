#pragma once

#include <cstdint>
#include <vector>

#include "omc/sim/types.hpp"

namespace omc::sim {
class World;
}

namespace omc::ai {

struct Fighter {
    struct Gun {
        sim::Fixed damage, period, range, bonus, armor_reduction;
        std::uint32_t bonus_attr = 0, planes = 0;
        int hits = 1;
    };
    Gun guns[2];
    sim::Fixed life, shields, armor, shield_armor, speed, radius;
    std::uint32_t attributes = 0;
    bool flying = false;

    bool armed() const { return guns[0].planes != 0 || guns[1].planes != 0; }
    bool hits(bool air) const { return ((guns[0].planes | guns[1].planes) & (air ? 2u : 1u)) != 0; }
    sim::Fixed range() const;
};

Fighter fighter_of(const sim::World& w, const sim::Unit& u);

std::int64_t odds_percent(const std::vector<Fighter>& ours, const std::vector<Fighter>& theirs);

}
