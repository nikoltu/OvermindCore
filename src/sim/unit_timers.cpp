#include "omc/sim/world.hpp"

#include <cstdlib>

namespace omc::sim {

bool World::unit_timers_old() {
    static const bool kOld = std::getenv("OMC_UNIT_TIMERS_OLD") != nullptr;
    return kOld;
}

void World::step_unit_timers(Unit& u, Fixed dt) {
    if (u.reveal_timer.raw() > 0) {
        u.reveal_timer = u.reveal_timer - dt;
        if (u.reveal_timer.raw() <= 0) {
            u.reveal_timer = Fixed();
            u.reveal_to = -1;
        }
    }
    if (u.help_cd.raw() > 0) {
        u.help_cd = u.help_cd - dt;
        if (u.help_cd.raw() < 0) u.help_cd = Fixed();
    }
    if (u.channel_lock.raw() > 0) {
        u.channel_lock = u.channel_lock - dt;
        if (u.channel_lock.raw() < 0 || !u.alive || u.channel_target >= units_.size() || !units_[u.channel_target].alive)
            u.channel_lock = Fixed();
    }
    if (u.build_cd.raw() > 0 && !u.constructing) {
        u.build_cd = u.build_cd - dt;
        if (u.build_cd.raw() < 0) u.build_cd = Fixed();
    }
}

}
