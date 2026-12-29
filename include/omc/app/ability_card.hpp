#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "omc/app/tech_gate.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::app {

struct AbilityCardEntry {
    int slot = -1;
    int card = 0;
    std::string icon;
    std::string name;
    std::string hotkey;
    float cooldown = 0.0f;
    bool autocast = false;
    std::string ability;
    std::string command;
    std::string face;
    bool requirement_met = true;
    int charges = -1;
};

std::vector<AbilityCardEntry> build_ability_card_entries(
    const data::Catalog& cat, const std::string& unit_catalog_id, const data::TechState& st);

std::vector<AbilityCardEntry> build_ability_card_entries(
    const data::Catalog& cat, const std::string& unit_catalog_id,
    const std::vector<std::string>& researched_upgrades,
    const std::unordered_map<std::string, int>& units_complete = {});

}
