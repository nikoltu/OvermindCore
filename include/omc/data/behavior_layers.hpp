#pragma once

#include <string>

#include "omc/data/catalog.hpp"

namespace omc::data {

void fold_modification_layers(const Catalog& cat, const std::string& behavior_id, Catalog::BehaviorBuff& bb);

}
