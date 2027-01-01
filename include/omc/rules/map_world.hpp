#pragma once

#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <string>

#include "omc/rules/spawn.hpp"
#include "omc/formats/map_archive.hpp"
#include "omc/sim/types.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

inline bool placed_no_create_old() {
    static const bool v = [] {
        const char* e = std::getenv("OMC_PLACED_NOCREATE_OLD");
        return e && *e && *e != '0';
    }();
    return v;
}

inline bool placed_hidden_old() {
    static const bool v = [] {
        const char* e = std::getenv("OMC_PLACED_HIDDEN_OLD");
        return e && *e && *e != '0';
    }();
    return v;
}

inline bool placed_resources_old() {
    static const bool v = [] {
        const char* e = std::getenv("OMC_PLACED_RESOURCES_OLD");
        return e && *e && *e != '0';
    }();
    return v;
}

inline bool placed_level_old() {
    static const bool v = [] {
        const char* e = std::getenv("OMC_PLACED_LEVEL_OLD");
        return e && *e && *e != '0';
    }();
    return v;
}

inline bool placed_unit_spawns(const formats::PlacedUnit& pu) {
    return (!pu.no_create || placed_no_create_old()) && !pu.absent;
}

template <typename StampFn>
std::size_t spawn_placed_units(sim::World& world, const formats::PlacedObjects& objs, StampFn stamp,
                               int mineral_amount = 1500, int gas_amount = 2250) {
    std::size_t n = 0;
    for (const formats::PlacedUnit& pu : objs.units) {
        if (!placed_unit_spawns(pu)) continue;
        sim::Unit u;
        u.x = sim::Fixed::from_ratio(int(pu.x * 64.0f), 64);
        u.y = sim::Fixed::from_ratio(int(pu.y * 64.0f), 64);
        u.alive = true;
        if (formats::is_resource_type(pu.unit_type)) {
            u.player = -1;
            const bool gas = pu.unit_type.find("Geyser") != std::string::npos ||
                             pu.unit_type.find("Vespene") != std::string::npos;
            u.resource_left = gas ? gas_amount : mineral_amount;
            u.radius = sim::Fixed::from_ratio(1, 1);
        } else {
            u.player = pu.player;
            u.hp = u.hp_max = sim::Fixed::from_int(1);
            stamp(pu.unit_type, u);
            if (!loose_facing_old() && (u.attributes & sim::kAttrStructure) == 0) {
                u.facing = sim::Fixed::from_double(std::remainder(double(placed_facing(false, false, pu.rotation)), 6.283185307179586));
                u.facing_random = false;
            }
        }
        u.hidden = pu.hidden && !placed_hidden_old();
        world.add_unit(u);
        ++n;
    }
    return n;
}

inline std::size_t spawn_placed_units(sim::World& world, const formats::PlacedObjects& objs,
                                      int mineral_amount = 1500, int gas_amount = 2250) {
    return spawn_placed_units(
        world, objs, [](const std::string&, sim::Unit&) {}, mineral_amount, gas_amount);
}

inline sim::World build_world(const formats::LoadedMap& map) {
    sim::World world;
    world.nav() = map.nav;
    spawn_placed_units(world, map.objects);
    return world;
}

template <typename StampFn>
inline sim::World build_world(const formats::LoadedMap& map, StampFn stamp) {
    sim::World world;
    world.nav() = map.nav;
    spawn_placed_units(world, map.objects, stamp);
    return world;
}

}
