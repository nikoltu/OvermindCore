#include "omc/sim/world.hpp"

#include <climits>
#include <cstdlib>

namespace omc::sim {

World::CreepHold World::creep_hold(const Unit& u) {
    CreepHold h;
    h.idx = u.creep_source_idx;
    h.toggled = u.creep_radius <= 0 && u.has_toggle_creep;
    h.radius = h.toggled ? u.toggle_creep_radius : u.creep_radius;
    h.type = u.catalog_id;
    return h;
}

void World::creep_follow_type(Unit& u, const CreepHold& was) {
    static const bool kOld = std::getenv("OMC_MORPH_CREEP_OLD") != nullptr;
    if (kOld) return;
    static const std::vector<std::pair<int32_t, int32_t>> kNoMask;
    auto mask_of = [&](const std::string& type) -> const std::vector<std::pair<int32_t, int32_t>>& {
        const auto it = creep_masks_.find(type);
        return it != creep_masks_.end() ? it->second : kNoMask;
    };
    const CreepHold now = creep_hold(u);
    u.creep_source_idx = -1;
    if (was.idx >= 0) {
        const bool same = now.radius > 0 && now.radius == was.radius && now.toggled == was.toggled &&
                          mask_of(was.type) == mask_of(now.type);
        if (same && (!now.toggled || u.creep_gen_on)) {
            u.creep_source_idx = was.idx;
            return;
        }
        creep_.kill_source(was.idx);
    }
    if (now.radius <= 0 || now.toggled) return;
    const int period = u.creep_grow_period > 0 ? u.creep_grow_period : 1;
    const auto& mask = mask_of(u.catalog_id);
    u.creep_source_idx =
        mask.empty() ? creep_.add_source(u.x, u.y, u.creep_radius, period, {}, u.creep_birth_radius)
                     : creep_.add_source(u.x, u.y, u.creep_radius, period, mask, u.creep_birth_radius, u.creep_cell_interval_x64);
}

}
