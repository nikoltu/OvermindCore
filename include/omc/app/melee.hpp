#pragma once

#include <cstdint>
#include <string>
#include <array>
#include <utility>
#include <vector>

#include "omc/ai/hd_builds.hpp"
#include "omc/ai/melee_ai.hpp"

#include "omc/rules/spawn.hpp"

namespace omc::sim {
class World;
}

namespace omc::app {

constexpr int kStartingWorkers = 8;

struct MeleePos {
    sim::Fixed x, y;
};

enum class Race;

struct MeleeSlot {
    enum class Controller { Human, AI, Closed };
    Race race{};
    Controller controller = Controller::AI;
    int difficulty = 0;
    int team = -1;
    int colour = -1;
    std::string name{};
};

bool seat_team_slots(const std::vector<MeleeSlot>& slots, std::array<int, 16>& out);
std::vector<int> seat_colours(const std::vector<int>& picked, int count);

struct MeleePlayerSetup {
    MeleePos start;
    int team = -1;
    sim::Unit town_hall;
    bool no_town_hall = false;
    float town_hall_facing = kPlacedStructureFacing;
    sim::Unit worker;
    int worker_count = 0;
    int town_hall_mineral_cost = 300;
    sim::Fixed town_hall_build_time = sim::Fixed::from_int(100);
    int worker_mineral_cost = 50;
    sim::Fixed worker_build_time = sim::Fixed::from_int(12);
    sim::Unit mineral_field;
    std::vector<MeleePos> mineral_positions;
    sim::Unit geyser_field;
    std::vector<MeleePos> geyser_positions;
    std::vector<sim::Unit> mineral_protos;
    std::vector<sim::Unit> geyser_protos;
    int gas_worker_count = 0;
    std::vector<std::pair<int, int>> worker_offsets;
    struct StartExtra {
        sim::Unit proto;
        std::string type;
        int count = 1;
        std::vector<std::pair<int, int>> offsets;
    };
    std::vector<StartExtra> start_extras;
    sim::Unit supply_unit;
    int supply_mineral_cost = 100;
    sim::Fixed supply_build_time = sim::Fixed::from_int(21);
    sim::Unit producer;
    int producer_mineral_cost = 150;
    int producer_gas_cost = 0;
    sim::Fixed producer_build_time = sim::Fixed::from_int(46);
    sim::Unit tech_unit;
    int tech_mineral_cost = 0;
    int tech_gas_cost = 0;
    sim::Fixed tech_build_time = sim::Fixed::from_int(25);
    bool has_tech = false;
    std::vector<ai::StockStep> stock;
    struct HdBuildSteps {
        std::string id, style;
        std::vector<ai::StockStep> stock;
        int deadline_s = 0;
    };
    std::vector<HdBuildSteps> hd_openings, hd_mids, hd_lates;
    std::vector<ai::hd::Menu> hd_open_menus, hd_mid_menus, hd_late_menus;
    int race_index = 0;
    sim::Unit army_unit;
    int army_mineral_cost = 50;
    int army_gas_cost = 0;
    sim::Fixed army_build_time = sim::Fixed::from_int(1);
    int army_count = 1;
    bool has_army_unit2 = false;
    sim::Unit army_unit2;
    int army2_mineral_cost = 50;
    int army2_gas_cost = 0;
    sim::Fixed army2_build_time = sim::Fixed::from_int(1);
    std::string army_unit2_gate;
    std::vector<ai::BuildItem> tech_chain;
    int start_minerals = 50;
    int food_ceiling = 200;
    int army_threshold = 3;
    std::vector<std::pair<int, int>> wave_phases;
    std::array<std::vector<std::pair<int, int>>, 5> wave_ladders;
};

inline std::vector<std::pair<int, int>> low_tier_wave_ladder(int race_index, int tier) {
    using L = std::vector<std::pair<int, int>>;
    static const L kTerran[5] = {{{3, 484}, {5, 422}, {9, 363}, {15, 334}},
                                 {{5, 431}, {12, 411}, {15, 337}, {22, 289}},
                                 {{10, 425}, {14, 336}, {18, 290}, {30, 279}},
                                 {{14, 418}, {18, 327}, {27, 282}, {41, 280}},
                                 {{15, 394}, {22, 319}, {28, 272}, {45, 254}}};
    static const L kProtoss[5] = {{{1, 455}, {3, 450}, {4, 323}, {8, 329}},
                                  {{4, 457}, {7, 401}, {6, 313}, {12, 311}},
                                  {{6, 445}, {11, 371}, {10, 292}, {16, 268}},
                                  {{8, 418}, {13, 336}, {14, 283}, {17, 240}},
                                  {{9, 377}, {15, 319}, {15, 262}, {22, 234}}};
    static const L kZerg[5] = {{{6, 484}, {7, 419}, {7, 346}, {12, 299}},
                               {{16, 446}, {11, 367}, {18, 330}, {28, 325}},
                               {{20, 413}, {19, 367}, {23, 313}, {39, 278}},
                               {{24, 378}, {18, 317}, {29, 287}, {42, 283}},
                               {{26, 358}, {23, 323}, {38, 256}, {52, 236}}};
    const int t = tier < 0 ? 0 : (tier > 4 ? 4 : tier);
    return race_index == 0 ? kTerran[t] : race_index == 1 ? kProtoss[t] : kZerg[t];
}

struct MeleeSetup {
    std::vector<MeleePlayerSetup> players;
    bool no_melee_end = false;
    std::vector<std::pair<int, int>> body_cells;
    std::vector<sim::Unit> neutrals;
    std::vector<float> neutral_facing;
    struct PlacedVariation {
        std::string type;
        double x = 0.0, y = 0.0;
        int variation = 0;
    };
    std::vector<PlacedVariation> placed_variations;
    std::vector<MeleePos> expansion_sites;
};

struct MeleePlayerLayout {
    uint32_t town_hall = sim::kNoTarget;
    std::vector<uint32_t> workers;
    std::vector<uint32_t> minerals;
    std::vector<uint32_t> geysers;
    uint32_t barracks = sim::kNoTarget;
    ai::MeleeConfig config;
    ai::MeleeBase base;
};

struct MeleeLayout {
    std::vector<MeleePlayerLayout> players;
    std::vector<std::string> unit_type;
    std::vector<float> unit_facing;
    std::vector<char> unit_facing_set;
    std::vector<int> unit_variation;
};

MeleeLayout build_melee(sim::World& w, const MeleeSetup& s);

}
