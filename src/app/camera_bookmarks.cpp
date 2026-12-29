#include "omc/app/camera_bookmarks.hpp"

#include <cstdint>
#include <vector>

#include "omc/sim/world.hpp"

namespace omc::app {

bool control_group_center(const ControlGroups& groups, int slot,
                          const sim::World& w, float& cx, float& cy) {
    std::vector<uint32_t> ids = groups.recall(slot);
    const std::vector<sim::Unit>& units = w.units();
    double sx = 0, sy = 0;
    int n = 0;
    for (uint32_t id : ids) {
        if (id < units.size() && units[id].alive) {
            sx += units[id].x.to_double();
            sy += units[id].y.to_double();
            ++n;
        }
    }
    if (n == 0) return false;
    cx = float(sx / n);
    cy = float(sy / n);
    return true;
}

}
