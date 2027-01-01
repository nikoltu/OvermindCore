#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "omc/core/fixed.hpp"

namespace omc::campaign {

struct WaveEscort {
    std::int64_t unit = 0;
    std::string type;
    std::int64_t followed = 0;
    sim::Fixed offset, angle;
};

struct WavePlan {
    bool gather_early = false;
    bool keep_alive = false;
    bool patrol = false;
    std::vector<std::int64_t> group;
    std::vector<WaveEscort> escorts;
};

enum class WaveGoal : std::uint8_t { None, Point, Unit, Group, Patrol, Hunt };

struct LiveWave {
    std::int64_t id = 0;
    int player = 0;
    bool sent = false;
    std::vector<std::int64_t> units;
    std::map<std::string, int> need;
    std::map<std::int64_t, std::string> picked;
    bool gathers = false;
    bool gather_early = false;
    bool keep_alive = false;
    std::pair<sim::Fixed, sim::Fixed> gather;
    std::int64_t deadline = 0;
    std::vector<std::pair<sim::Fixed, sim::Fixed>> legs;
    std::uint8_t goal = 0;
    std::int64_t goal_unit = 0;
    sim::Fixed tx, ty;
    std::vector<int> target_players;
    std::vector<std::int64_t> group;
    std::vector<WaveEscort> escorts;
    std::map<std::int64_t, std::pair<sim::Fixed, sim::Fixed>> sent_to;
};

enum class GuardKind : std::uint8_t { None, Useable, Fixed };

enum class WaveStage : std::uint8_t { Sent, Waiting, Last };

}
