#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace omc::data {

struct UnitStats {
    double life_max = 0, life_armor = 0, shields_max = 0, speed = 0;
    std::optional<double> radius;
    std::vector<int> weapon_damage;
    double weapon_period = 0, weapon_range = 0;
};

struct StartSlot {
    std::string unit;
    int count = 1;
    bool resource_rally = false;
    std::vector<std::pair<int, int>> offsets;
};

struct LoadRule {
    int require_race = -1;
    std::vector<std::string> require_types;
    std::vector<std::string> exclude_types;
    std::vector<std::string> block_behaviors;
    int unknown = 0;
    bool empty() const {
        return require_race < 0 && require_types.empty() && exclude_types.empty() &&
               block_behaviors.empty();
    }
};

struct ShieldRegen { double rate = 0, delay = 0; };

struct HarvestSpec {
    bool found = false;
    int amount_request = 0;
    double time_mult = 0;
};

}
