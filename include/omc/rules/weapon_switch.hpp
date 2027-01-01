#pragma once

#include <memory>
#include <string>
#include <vector>

#include "omc/data/upgrades.hpp"
#include "omc/sim/types.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::sim {
class World;
}

namespace omc::app {

std::vector<std::string> carried_weapons(const data::Catalog& cat, const std::string& unit_id, const sim::Unit& u);

std::shared_ptr<const sim::Unit> switch_weapons(const data::Catalog& cat, const data::UpgradeCatalog& up,
                                                const std::vector<std::string>& researched, sim::Unit& u,
                                                const sim::World* world = nullptr);

bool birth_weapons(const data::Catalog& cat, const std::string& unit_id, std::vector<std::string>& out, sim::Unit& u);

void wire_weapon_switches(const data::Catalog& cat, const data::UpgradeCatalog& up, sim::World& world);

sim::Unit make_unit_armed(const data::Catalog& cat, const std::string& unit_id, int player, const std::vector<std::string>& weapons);

void copy_weapons(const sim::Unit& from, sim::Unit& to);

}
