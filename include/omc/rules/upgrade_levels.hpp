#pragma once

#include <string>
#include <vector>

#include "omc/sim/world.hpp"

namespace omc::data {
class Catalog;
class UpgradeCatalog;
}

namespace omc::app {

void change_upgrades_of(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::vector<std::string>& had,
                        const std::vector<std::string>& left, sim::Unit& u);

}
