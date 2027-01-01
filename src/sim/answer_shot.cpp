#include <cstdlib>

#include "omc/sim/rule_access.hpp"
#include "omc/sim/world.hpp"

namespace omc::sim {

bool RuleAccess::answers_shot(const World& w, const Unit& t, std::uint32_t attacker) {
    static const bool kTrial = std::getenv("OMC_ANSWER_SHOT_TRIAL") != nullptr;
    if (!kTrial || !t.alive || !t.orders.empty() || t.target != kNoTarget) return false;
    if (t.is_worker || t.flees_when_attacked || t.idle_hold || t.loaded || t.hidden || t.constructing || t.script_paused) return false;
    if ((t.speed.raw() <= 0 && t.speed_air.raw() <= 0) || w.uncommandable(t) || w.passive(t)) return false;
    const Unit& a = w.units_[attacker];
    const std::uint32_t plane = a.flying ? 2u : 1u;
    const bool first = t.wpn_damage.raw() > 0 && !w.weapon_disabled(t, t.wpn_tag) && (t.wpn_target_filter & plane) != 0;
    const bool second = t.wpn2_damage.raw() > 0 && !w.weapon_disabled(t, t.wpn2_tag) && (t.wpn2_target_filter & plane) != 0;
    return (first || second) && !w.hidden_from(t.player, a) && w.visible_to(t.player, a);
}

}
