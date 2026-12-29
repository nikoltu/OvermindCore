#pragma once

#include <cstdint>
#include <vector>

#include "omc/core/fixed.hpp"
#include "omc/sim/types.hpp"

namespace omc::sim {

class World;

struct Blip {
    Fixed x, y;
    std::uint32_t unit = kNoTarget;
};

class SensorTowerSystem {
public:
    int add(std::int32_t owner, Fixed x, Fixed y, Fixed radius) {
        towers_.push_back(Tower{owner, x, y, radius});
        return int(towers_.size()) - 1;
    }
    std::size_t count() const { return towers_.size(); }

    std::vector<Blip> blips(const World& world, std::int32_t viewer) const;

private:
    struct Tower {
        std::int32_t owner = -1;
        Fixed x, y, radius;
    };
    std::vector<Tower> towers_;
};

}
