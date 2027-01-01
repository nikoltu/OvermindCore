#pragma once

#include <cstdint>
#include <cstdlib>

#include "omc/core/terrain_map.hpp"
#include "omc/sim/types.hpp"
#include "omc/sim/world.hpp"

namespace omc::sim {

enum class BuildStyle { TerranStructure, ProtossWarp, ZergMorph };

inline bool hidden_footprint_free(const Unit& u) {
    static const bool kHiddenFootprintOld = std::getenv("OMC_HIDDEN_FOOTPRINT_OLD") != nullptr;
    return !kHiddenFootprintOld && u.hidden && u.speed.raw() == 0 && !u.flying && !u.footprint_offsets.empty();
}

inline bool footprint_clear_of_nobuild(const World& world, const TerrainMap& terrain, int cx0, int cy0, int fw,
                                       int fh) {
    if (DeadFootprints::forbids_building(world, cx0, cy0, fw, fh)) return false;
    for (const Unit& u : world.units()) {
        if (!u.alive || u.nobuild_offsets.empty()) continue;
        int ucx, ucy;
        terrain.to_cell(u.x, u.y, ucx, ucy);
        for (const std::pair<int16_t, int16_t>& o : u.nobuild_offsets) {
            const int bx = ucx + o.first, by = ucy + o.second;
            if (bx >= cx0 && bx < cx0 + fw && by >= cy0 && by < cy0 + fh) return false;
        }
    }
    return true;
}

inline bool footprint_clear_of_blockers(const World& world, const TerrainMap& terrain, int cx0,
                                        int cy0, int fw, int fh,
                                        std::uint32_t builder = kNoTarget, bool gas_exempt = false,
                                        bool* saw_gas = nullptr) {
    if (saw_gas) *saw_gas = false;
    if (!footprint_clear_of_nobuild(world, terrain, cx0, cy0, fw, fh)) return false;
    for (const Unit& u : world.units()) {
        if (!u.alive) continue;
        if (u.id == builder) continue;
        if (hidden_footprint_free(u)) continue;
        int ucx, ucy;
        terrain.to_cell(u.x, u.y, ucx, ucy);
        bool inside = ucx >= cx0 && ucx < cx0 + fw && ucy >= cy0 && ucy < cy0 + fh;
        if (!inside && u.speed.raw() == 0 && !u.flying)
            for (const std::pair<int16_t, int16_t>& o : u.footprint_offsets) {
                const int bx = ucx + o.first, by = ucy + o.second;
                if (bx >= cx0 && bx < cx0 + fw && by >= cy0 && by < cy0 + fh) { inside = true; break; }
            }
        if (!inside) continue;
        if (gas_exempt && u.is_gas && u.resource_left > 0) {
            if (saw_gas) *saw_gas = true;
            continue;
        }
        if (u.flying) continue;
        if (u.speed.raw() != 0) continue;
        return false;
    }
    return true;
}

inline bool can_place_structure(const World& world, const TerrainMap& terrain, int cx0,
                                int cy0, int fw, int fh, std::uint32_t builder = kNoTarget,
                                bool requires_vespene = false) {
    if (!world.can_place_past_hidden(terrain, cx0, cy0, fw, fh, requires_vespene)) return false;
    bool found_gas = false;
    if (!footprint_clear_of_blockers(world, terrain, cx0, cy0, fw, fh, builder, requires_vespene,
                                     &found_gas))
        return false;
    return !requires_vespene || found_gas;
}

struct BuildResult {
    std::uint32_t building = kNoTarget;
    bool ok() const { return building != kNoTarget; }
};

inline BuildResult begin_structure(World& world, const TerrainMap& terrain, Unit proto,
                                   BuildStyle style, int cx0, int cy0, int fw, int fh,
                                   std::uint32_t builder = kNoTarget, bool powered = true) {
    BuildResult r;
    if (!can_place_structure(world, terrain, cx0, cy0, fw, fh, builder, proto.requires_vespene))
        return r;
    if (style == BuildStyle::ProtossWarp && !powered) return r;

    Fixed lx, ly, hx, hy;
    terrain.cell_center(cx0, cy0, lx, ly);
    terrain.cell_center(cx0 + fw - 1, cy0 + fh - 1, hx, hy);
    proto.x = Fixed::from_raw((lx.raw() + hx.raw()) / 2);
    proto.y = Fixed::from_raw((ly.raw() + hy.raw()) / 2);
    proto.speed = Fixed();

    const std::uint32_t id = world.add_unit(proto);

    Fixed start_hp = Fixed::from_raw(proto.hp_max.raw() / 10);
    if (start_hp.raw() <= 0) start_hp = Fixed::from_int(1);
    Fixed build_time = proto.build_time.raw() > 0 ? proto.build_time : Fixed::from_int(1);
    world.start_construction(id, build_time, start_hp);

    if (style == BuildStyle::ZergMorph && builder != kNoTarget)
        world.unit(builder).alive = false;

    r.building = id;
    return r;
}

}
