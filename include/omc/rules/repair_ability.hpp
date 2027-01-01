#pragma once

#include <string>

namespace omc::data {
class Catalog;
}

namespace omc::app {

bool is_repair_ability(const data::Catalog& cat, const std::string& abil);

}
