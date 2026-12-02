#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace omc::data {

class Catalog;

const std::vector<std::string>& sim_data_families();
uint64_t sim_data_hash(const Catalog& catalog);

}
