#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "omc/sim/creep.hpp"
#include "omc/sim/types.hpp"
#include "omc/sim/vision.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::sim {
class World;
}

namespace omc::app {

std::vector<std::int32_t> creep_vision_index(const sim::CreepGrid& creep, const sim::VisionGrid& vision);

std::array<float, 3> unit_draw_scale(const data::Catalog* cat, const std::string& id);

struct RememberedBuilding {
    std::string catalog_id;
    std::int32_t player = -1;
    sim::Fixed x, y, facing, speed, minimap_radius, build_progress;
    decltype(sim::Unit::attributes) attributes{};
    bool constructing = false, flying = false;

    static RememberedBuilding of(const sim::Unit& u);
    bool operator==(const RememberedBuilding& o) const;
};

struct ReplayFog {
    std::map<std::uint32_t, RememberedBuilding> units;
    std::shared_ptr<const std::vector<std::uint8_t>> creep;

    std::size_t bytes() const;
    void look(const sim::World& world, int player, const sim::VisionGrid& vision, const std::vector<std::int32_t>& creep_index);
};

}
