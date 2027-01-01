#include "omc/sim/lifted_marks.hpp"

#include <cstdlib>

#include "omc/sim/types.hpp"

namespace omc::sim {

namespace {

bool lasting(const BehaviorInstance& b) {
    static const bool kGivenOld = std::getenv("OMC_LASTING_SHIELD_GIVEN_OLD") != nullptr;
    return b.innate || (kGivenOld && b.permanent);
}

void clear(Unit& u) {
    const bool shield = u.script_state(kScriptShieldLifted), target = u.script_state(kScriptTargetLifted);
    if (shield) u.invulnerable_flag = false;
    if (u.script_state(kScriptSelectLifted)) u.unselectable = false;
    if (target) u.no_aim = false;
    if (!shield && !target) return;
    for (BehaviorInstance& b : u.behaviors) {
        if (!lasting(b)) continue;
        if (shield) b.invulnerable = false;
        if (target) b.untargetable = false;
    }
}

}

void lift_mark(Unit& u, ScriptState mark) {
    u.script_states = std::uint16_t(u.script_states | mark);
    clear(u);
}

void keep_lifted(Unit& u) {
    static const bool kOld = std::getenv("OMC_LIFTED_MARK_MORPH_OLD") != nullptr;
    if (!kOld) clear(u);
}

}
