#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace omc::data {
class Catalog;
}
namespace omc::sim {
class World;
}

namespace omc::app {

struct RestockGates {
    std::function<bool(std::uint32_t unit, const std::string& ability, const std::string& command)> allowed;
    std::function<bool(std::uint32_t unit, const std::string& ability, bool default_on)> autocast;
};

void enable_unit_charges(sim::World& world, const data::Catalog& cat);
void enable_restocks(sim::World& world, const data::Catalog& cat, RestockGates gates = {});

}
