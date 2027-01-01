#pragma once

#include "omc/sim/unit_script_state.hpp"

namespace omc::sim {

struct Unit;

void lift_mark(Unit& u, ScriptState mark);
void keep_lifted(Unit& u);

}
