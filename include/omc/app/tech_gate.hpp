#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "omc/data/requirements.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::app {

inline data::TechState tech_state_from(const std::vector<std::string>& researched_upgrades,
                                       const std::unordered_map<std::string, int>& units_complete =
                                           {}) {
    data::TechState st;
    for (const std::string& up : researched_upgrades)
        if (!up.empty()) st.upgrades[up] = 1;
    st.units_complete = units_complete;
    return st;
}

inline bool requirement_met(const data::Catalog& cat, const std::string& req_id,
                            const std::vector<std::string>& researched_upgrades,
                            const std::unordered_map<std::string, int>& units_complete = {},
                            const std::string& index = "Use") {
    if (req_id.empty()) return true;
    return data::eval_requirement(cat, req_id, index,
                                  tech_state_from(researched_upgrades, units_complete));
}

bool ability_available(const data::Catalog& cat, const std::string& abil_id,
                              const std::string& cmd_index,
                              const std::vector<std::string>& researched_upgrades,
                              const std::unordered_map<std::string, int>& units_complete = {});

inline bool is_universal_ability(const std::string& abil_id) {
    return abil_id == "move" || abil_id == "stop" || abil_id == "attack";
}

std::vector<std::pair<std::string, std::string>> castable_abilities(
    const data::Catalog& cat, const std::string& unit_catalog_id,
    const std::vector<std::string>& researched_upgrades,
    const std::unordered_map<std::string, int>& units_complete = {});

}
