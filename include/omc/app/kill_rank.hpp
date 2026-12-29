#pragma once
#include <string>

namespace omc::data {
class Catalog;
}

namespace omc::app {

std::string kill_rank_key(const data::Catalog& cat, const std::string& unit_id, int kills, bool* hero_out = nullptr);

const std::string* kill_rank_name(const data::Catalog& cat, const std::string& unit_id, int kills, const char* race_sfx);

}
