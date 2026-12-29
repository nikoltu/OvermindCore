#pragma once

#include <string>

#include "omc/data/behavior_records.hpp"

namespace omc::data {

class Catalog;

void fold_modification_layers(const Catalog& cat, const std::string& behavior_id, BehaviorBuff& bb);

}
