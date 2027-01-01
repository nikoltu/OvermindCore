#include <algorithm>
#include <cstdlib>

#include "omc/sim/script_access.hpp"
#include "omc/sim/world.hpp"

namespace omc::sim {

void World::tap_death(std::uint32_t victim, std::uint32_t killer, std::int32_t player) {
    const std::uint32_t by = killer < units_.size() ? killer : kNoTarget;
    if (victim < units_.size() && units_[victim].cargo_death) production_.carrier_killers[victim] = {by, player};
    events_.tap_death(victim, by, player);
}

bool ScriptAccess::cargo_stays_in_hold(World& w, Unit& u) {
    static const bool kOld = std::getenv("OMC_CARGO_DEATH_OLD") != nullptr;
    if (kOld || u.transport_id >= w.units_.size() || !w.units_[u.transport_id].player_hold) return false;
    const std::int32_t owner = w.units_[u.transport_id].player;
    const auto next = std::find_if(w.units_.begin(), w.units_.end(), [owner](const Unit& t) {
        return t.alive && t.player_hold && t.cargo_space > 0 && t.player == owner;
    });
    if (next == w.units_.end()) return false;
    u.transport_id = next->id;
    return true;
}

void ScriptAccess::die_with_carrier(World& w, Unit& u) {
    u.alive = false;
    if (u.transport_id >= w.units_.size() || !w.units_[u.transport_id].cargo_death) return;
    const Unit& t = w.units_[u.transport_id];
    u.x = t.x;
    u.y = t.y;
    u.hp = Fixed();
    const auto it = w.production_.carrier_killers.find(t.id);
    if (it == w.production_.carrier_killers.end()) return;
    const auto [killer, player] = it->second;
    if (killer < w.units_.size() && w.units_[killer].alive) w.award_kill_xp(w.units_[killer], u.kill_xp);
    w.tap_death(u.id, killer, player);
    w.emit_death_reveal(u, killer);
}

}
