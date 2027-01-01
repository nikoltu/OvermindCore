#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "omc/core/fixed.hpp"

namespace omc::data {
class Production;
}

namespace omc::campaign {

class MissionScript;

struct PostMore {
    bool useable = true;
    bool enabled = true;
    bool added = false;
    bool given = false;
    int count = 0;
    int used = 0;
};

struct RebuildMark {
    std::string type;
    int player = 0;
    bool structure = false;
    int left = 0;
    sim::Fixed x, y;
    std::int64_t unit = 0;
    std::uint8_t state = 0;
    std::int64_t agent = 0;
    std::int64_t retry = 0;
    PostMore more;
};

struct GuardCounts {
    std::map<int, std::map<bool, int>> general;
    std::map<int, std::map<std::string, int>> specific;
};

struct GuardPosts {
    static bool old();
    static bool keeps(const MissionScript& m, int player);
    static bool producible(MissionScript& m, const std::string& type);
    static void settle(MissionScript& m);
    static int default_count(const MissionScript& m, const RebuildMark& mark);
    static void recount(const MissionScript& m, RebuildMark& mark);
    static void use_one(RebuildMark& mark);
    static void step(MissionScript& m);
    static void check(MissionScript& m, RebuildMark& mark);
    static void claim_free(MissionScript& m);
    static bool lost(const MissionScript& m, const RebuildMark& mark);
    static bool fits(const MissionScript& m, const std::string& form, const std::string& type);
    static bool free_unit(const MissionScript& m, std::uint32_t id);
    static bool walk(MissionScript& m, const RebuildMark& mark);
    static void drop_job(MissionScript& m, RebuildMark& mark);
    static bool static_guard(const MissionScript& m, std::int64_t handle);
    static void bind(MissionScript& m);
};

struct TownRadii {
    sim::Fixed threat = sim::Fixed::from_int(6), building_call = sim::Fixed::from_int(7), threat_call = sim::Fixed::from_int(9);
};

struct TownCall {
    sim::Fixed home_x, home_y, x, y;
    bool returns = false;
};

}
