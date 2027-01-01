#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/data/catalog.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

struct CastAim {
    std::uint32_t target = sim::kNoTarget;
    bool has_point = false;
    sim::Fixed x, y;
};

sim::CmdError cast_refusal(const sim::World& world, const data::Catalog& cat, int player, const std::vector<std::uint32_t>& units,
                           const std::string& abil, const CastAim& aim);

bool report_cast_refusal(sim::World& world, const data::Catalog* cat, int player, const std::vector<std::uint32_t>& units,
                         const std::string& abil, const CastAim& aim);

}
