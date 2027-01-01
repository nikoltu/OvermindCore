#include <algorithm>
#include <utility>

#include "omc/sim/world.hpp"

namespace omc::sim {

void DeadFootprints::set(World& world, std::unordered_map<std::string, DeadFootprint> rows) { world.map_.dead_footprints = std::move(rows); }

void DeadFootprints::lay(World& world, uint32_t id) {
    if (world.map_.dead_footprints.empty() || id >= world.units_.size()) return;
    Unit& u = world.units_[id];
    if (u.alive || u.dead_print_done) return;
    u.dead_print_done = true;
    const auto found = world.map_.dead_footprints.find(u.catalog_id);
    if (found == world.map_.dead_footprints.end()) return;
    const DeadFootprint& laid = found->second;
    for (Destructible& d : world.map_.destructibles) {
        if (d.id != id || d.cleared) continue;
        for (const auto& [x, y] : d.cells) world.release_nav_cell(x, y);
        d.cleared = true;
    }
    if (!laid.lasting && laid.time.raw() <= 0) return;
    DeadPrint p;
    p.unit = id;
    p.lasting = laid.lasting;
    p.left = laid.time;
    int cx = 0, cy = 0;
    world.placement_.to_cell(u.x, u.y, cx, cy);
    for (const auto& [dx, dy] : laid.no_building) p.no_building.emplace_back(cx + dx, cy + dy);
    std::vector<std::pair<int, int>> closed;
    if (world.nav_.configured()) {
        world.nav_.to_cell(u.x, u.y, cx, cy);
        for (const auto& [dx, dy] : laid.no_walking) {
            closed.emplace_back(cx + dx, cy + dy);
            if (world.claim_nav_cell(cx + dx, cy + dy)) p.no_walking.emplace_back(cx + dx, cy + dy);
        }
    }
    world.map_.dead_prints.push_back(std::move(p));
    if (closed.empty()) return;
    Unit body = u;
    body.footprint_offsets.clear();
    for (const auto& [dx, dy] : laid.no_walking) body.footprint_offsets.emplace_back(int16_t(dx), int16_t(dy));
    std::sort(closed.begin(), closed.end());
    world.evict_from_site(body, kNoTarget, &closed);
}

void DeadFootprints::step(World& world, Fixed dt) {
    if (world.map_.dead_footprints.empty()) return;
    for (DeadPrint& p : world.map_.dead_prints) {
        if (!p.lasting) p.left = p.left - dt;
        if (p.lasting || p.left.raw() > 0) continue;
        for (const auto& [x, y] : p.no_walking) world.release_nav_cell(x, y);
    }
    world.map_.dead_prints.erase(std::remove_if(world.map_.dead_prints.begin(), world.map_.dead_prints.end(),
                                          [](const DeadPrint& p) { return !p.lasting && p.left.raw() <= 0; }),
                           world.map_.dead_prints.end());
    for (uint32_t id = 0; id < world.units_.size(); ++id) lay(world, id);
}

bool DeadFootprints::stands_on(const World& world, const Unit& u, const std::vector<std::pair<int, int>>& cells) {
    std::pair<int, int> at;
    world.nav_.to_cell(u.x, u.y, at.first, at.second);
    return std::binary_search(cells.begin(), cells.end(), at);
}

bool DeadFootprints::forbids_building(const World& world, int cx0, int cy0, int fw, int fh) {
    for (const DeadPrint& p : world.map_.dead_prints)
        for (const auto& [x, y] : p.no_building)
            if (x >= cx0 && x < cx0 + fw && y >= cy0 && y < cy0 + fh) return true;
    return false;
}

}
