#include <cstdlib>

#include "omc/sim/script_access.hpp"

namespace omc::sim {

bool ScriptAccess::leave_ground(World& world, std::uint32_t unit) {
    bool held = false;
    for (Destructible& d : world.map_.destructibles) {
        if (d.id != unit || d.cleared) continue;
        for (const auto& [x, y] : d.cells) world.release_nav_cell(x, y);
        d.cleared = held = true;
    }
    return held;
}

bool ScriptAccess::leave_ground_to_move(World& world, std::uint32_t unit) {
    static const bool kOld = std::getenv("OMC_MOVED_GROUND_OLD") != nullptr;
    const Unit& u = world.units_[unit];
    if (kOld || u.speed.raw() != 0 || u.footprint_offsets.empty()) return false;
    return leave_ground(world, unit);
}

bool ScriptAccess::leave_ground_to_change(World& world, const Unit& u, const Unit& next) {
    static const bool kOld = std::getenv("OMC_MORPH_GROUND_OLD") != nullptr;
    if (kOld || u.speed.raw() != 0 || next.speed.raw() != 0 || next.flying || u.footprint_offsets.empty()) return false;
    if (u.footprint_offsets == next.footprint_offsets) return false;
    return leave_ground(world, u.id) && !next.footprint_offsets.empty();
}

}
