#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace omc::data {
class Catalog;
}

namespace omc::sim {
class World;
}

namespace omc::app {

struct BuildRemoval {
    std::string behavior;
    std::int32_t count = 0;
};

std::string build_ability_for(const data::Catalog& cat, const std::string& builder, const std::string& structure);
std::vector<BuildRemoval> build_ability_removals(const data::Catalog& cat, const std::string& abil);
int run_build_removals(const data::Catalog& cat, sim::World& world, std::uint32_t caster, const std::string& structure);

}
