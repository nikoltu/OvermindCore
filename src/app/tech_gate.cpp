#include "omc/app/tech_gate.hpp"

#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "omc/data/catalog.hpp"

namespace omc::app {

bool ability_available(const data::Catalog& cat, const std::string& abil_id,
                       const std::string& cmd_index,
                       const std::vector<std::string>& researched_upgrades,
                       const std::unordered_map<std::string, int>& units_complete) {
    return requirement_met(cat, cat.ability_command_requirement(abil_id, cmd_index),
                           researched_upgrades, units_complete);
}

std::vector<std::pair<std::string, std::string>> castable_abilities(
    const data::Catalog& cat, const std::string& unit_catalog_id,
    const std::vector<std::string>& researched_upgrades,
    const std::unordered_map<std::string, int>& units_complete) {
    std::vector<std::pair<std::string, std::string>> out;
    if (unit_catalog_id.empty()) return out;
    for (const auto& [abil, cmd] : cat.unit_ability_commands(unit_catalog_id)) {
        if (is_universal_ability(abil)) continue;
        if (ability_available(cat, abil, cmd, researched_upgrades, units_complete))
            out.emplace_back(abil, cmd);
    }
    return out;
}

}
