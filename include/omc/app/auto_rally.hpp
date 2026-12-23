#pragma once

#include <string>

#include "omc/data/catalog.hpp"
#include "omc/sim/fixed.hpp"

namespace omc::app {

struct AutoRallyRule {
    bool found = false;
    std::string search;
    sim::Fixed radius;
    bool farthest = true;
};

AutoRallyRule auto_rally_rule(const data::Catalog& cat, const std::string& unit_id);

}
