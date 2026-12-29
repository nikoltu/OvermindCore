#pragma once

#include <optional>
#include <string>

#include "omc/sim/types.hpp"

namespace omc::data {

class Catalog;

std::optional<sim::VeterancyDef> load_veterancy(const Catalog& cat,
                                                const std::string& id);

}
