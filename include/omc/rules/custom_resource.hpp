#pragma once
#include <cstdint>
#include <map>
#include <string>

#include "omc/sim/types.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::sim {
class World;
}

namespace omc::app {

void set_custom_resource(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u);
std::map<std::uint32_t, sim::EffectRef> build_carry_behaviors(const data::Catalog& cat, sim::World& world);

}
