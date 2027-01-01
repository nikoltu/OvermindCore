#include <algorithm>

#include "omc/sim/world.hpp"

namespace omc::sim {

int World::remove_linked_behavior(uint32_t id, std::uint32_t tag, int32_t count) {
    if (id >= units_.size() || tag == 0) return 0;
    Unit& u = units_[id];
    int removed = 0;
    for (auto it = u.behaviors.begin(); it != u.behaviors.end();) {
        if (it->src != tag || (count > 0 && removed >= count)) {
            ++it;
            continue;
        }
        ++removed;
        behavior_stats_end(u, *it);
        queue_behavior_final(u, *it);
        if (it->atk_speed_mult.raw() > 0 && it->atk_speed_mult.raw() != Fixed::from_int(1).raw())
            u.atk_speed_mult = u.atk_speed_mult / it->atk_speed_mult;
        it = u.behaviors.erase(it);
    }
    sync_shields_max(u);
    return removed;
}

}
