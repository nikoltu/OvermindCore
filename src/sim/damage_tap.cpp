#include "omc/sim/damage_tap.hpp"

#include <cstdlib>

#include "omc/sim/world.hpp"

namespace omc::sim {

bool damage_events_old() {
    static const bool kOld = std::getenv("OMC_SCRIPT_DAMAGE_EVENT_OLD") != nullptr;
    return kOld;
}

bool DamageTap::by_player_alone(const World& world, std::uint32_t target, std::uint32_t attacker, std::int32_t player) {
    static const bool kOld = std::getenv("OMC_DAMAGE_BY_PLAYER_OLD") != nullptr;
    return !kOld && attacker == target && player >= 0 && target < world.units_.size() && world.units_[target].player != player;
}

void DamageTap::note(World& world, std::uint32_t target, std::uint32_t attacker, Fixed vitals_before, Fixed attempted, std::uint8_t kind) {
    note(world, target, attacker, world.combat_.damage_owner, vitals_before, attempted, kind);
}

void DamageTap::note(World& world, std::uint32_t target, std::uint32_t attacker, std::int32_t player, Fixed vitals_before, Fixed attempted,
                     std::uint8_t kind) {
    EventLog& log = world.events_;
    if (!log.event_tap || log.tap_damages.size() >= 4096 || damage_events_old()) return;
    const Unit& t = world.units_[target];
    TapDamage d;
    d.target = target;
    d.attacker = attacker < world.units_.size() && !by_player_alone(world, target, attacker, player) ? attacker : kNoTarget;
    d.player = d.attacker != kNoTarget ? world.units_[attacker].player : player;
    d.effect = world.combat_.damage_source.effect;
    d.slot = world.combat_.damage_source.slot;
    d.amount = vitals_before - (t.alive && t.hp.raw() > 0 ? t.hp : Fixed()) - t.shields;
    d.attempted = attempted;
    d.kind = kind;
    d.fatal = !t.alive;
    if (d.amount.raw() > 0 || d.attempted.raw() > 0) log.tap_damages.push_back(d);
}

std::vector<TapDamage> DamageTap::take(World& world) { return EventLog::take(world.events_.tap_damages); }

}
