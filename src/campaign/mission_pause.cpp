#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/mission_natives_state.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

namespace {

void mark(sim::Unit& u, sim::ScriptState bit, bool on) {
    u.script_states = std::uint16_t(on ? u.script_states | bit : u.script_states & ~bit);
}

}

bool MissionScript::pause_hidden_old() const { return rt_.vm().first_run_version() || native_switch("OMC_SCRIPT_PAUSE_HIDDEN_OLD"); }

void MissionScript::pause_alone(sim::Unit& u, bool on) {
    u.script_paused = on;
    mark(u, sim::kScriptPausedWithAll, false);
    mark(u, sim::kScriptFreeWhenShown, false);
}

void MissionScript::pause_with_all(sim::Unit& u, bool on) {
    if (pause_hidden_old() || !u.alive) {
        u.script_paused = on && u.alive;
        return;
    }
    if (on) {
        if (!u.script_paused) mark(u, sim::kScriptPausedWithAll, true);
        mark(u, sim::kScriptFreeWhenShown, false);
        u.script_paused = true;
    } else if (!native_switch("OMC_SCRIPT_PAUSE_SEEN_OLD")) {
        if (u.script_state(sim::kScriptPausedWithAll)) pause_alone(u, false);
    } else if (u.hidden && u.script_paused && !u.script_state(sim::kScriptPausedWithAll)) {
        mark(u, sim::kScriptFreeWhenShown, true);
    } else {
        pause_alone(u, false);
    }
}

}
