#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "omc/core/fixed.hpp"

namespace omc::sim {

class World;
struct Unit;

struct DeadFootprint {
    std::vector<std::pair<int, int>> no_walking, no_building;
    bool lasting = true;
    Fixed time;
};

struct DeadPrint {
    uint32_t unit = 0;
    std::vector<std::pair<int, int>> no_walking, no_building;
    bool lasting = true;
    Fixed left;
};

struct DeadFootprints {
    static void set(World& world, std::unordered_map<std::string, DeadFootprint> rows);
    static void lay(World& world, uint32_t id);
    static void step(World& world, Fixed dt);
    static bool forbids_building(const World& world, int cx0, int cy0, int fw, int fh);
    static bool stands_on(const World& world, const Unit& u, const std::vector<std::pair<int, int>>& cells);
};

}
