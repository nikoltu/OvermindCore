#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <utility>

#include "omc/core/fixed.hpp"

namespace omc::campaign {

struct AiSettings {
    std::uint64_t known = 0, on = 0;
    std::uint32_t combat = 0;
    std::map<int, std::pair<sim::Fixed, sim::Fixed>> towns;
    bool harvests = false;
    int guard_percent = 0;
    bool near_town_only = false;
    std::set<std::int64_t> left_posts;
    int main_town = 0;
    bool near_town_refill = false;
    int actions_per_minute = 0;
    std::set<std::int64_t> movers;
};

int nearest_town(const AiSettings& s, sim::Fixed x, sim::Fixed y);

}
