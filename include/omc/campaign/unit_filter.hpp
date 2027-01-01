#pragma once

#include "omc/campaign/mission_script.hpp"

namespace omc::campaign {

bool passes_filter(const sim::Unit& u, const UnitFilterObj* f, const data::Catalog* cat = nullptr);

}
