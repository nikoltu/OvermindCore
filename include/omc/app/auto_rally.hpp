#pragma once

#include <string>

#include "omc/core/fixed.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::app {

struct AutoRallyRule {
    bool found = false;
    std::string search;
    sim::Fixed radius;
    bool farthest = true;
};

AutoRallyRule auto_rally_rule(const data::Catalog& cat, const std::string& unit_id);

}
