#pragma once

#include <string>

namespace omc::data {

struct PlacedObstacleSpec {
    std::string unit;
    double radius = 0;
    double duration = 0;
    double energy = 0;
    bool ok() const { return !unit.empty() && radius > 0 && duration > 0; }
};

struct BuildSpec {
    std::string unit;
    double energy = 0;
    double time = 0;
};

struct TrainProduct {
    std::string unit;
    std::string ability;
    std::string command;
    std::string face;
    int row = -1, col = -1;
    int card = 0;
    double time = 0;
    std::string requirement;
    double warp_charge = 0;
    int row_minerals = 0, row_gas = 0;
    int count = 1;
    std::string effect;
    std::string location;
};

struct BuildProduct {
    std::string unit;
    std::string ability;
    std::string command;
    std::string face;
    int row = -1, col = -1;
    int card = 0;
    double time = 0;
    bool is_gas = false;
    bool instant_placement = false;
    std::string requirement;
};

struct ResearchInfo {
    bool found = false;
    int minerals = 0;
    int gas = 0;
    double time = 0;
};

struct PeonBuildMode {
    bool consumed = false;
    bool maintained = true;
    bool found = false;
    bool range_includes_building = true;
};

}
