#include <algorithm>

#include "omc/campaign/mission_script.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

void MissionScript::set_script_controlled(std::int64_t handle, bool on) {
    if (!unit(handle)) return;
    if (!on) {
        if (natives_.script_controlled.erase(handle)) in_wave_.erase(handle);
        return;
    }
    natives_.script_controlled.insert(handle);
    in_wave_.erase(handle);
    for (PendingWave& p : pending_waves_)
        p.w.units.erase(std::remove(p.w.units.begin(), p.w.units.end(), handle), p.w.units.end());
}

void MissionScript::bind_ai_natives() {
    script::Vm& vm = rt_.vm();
    auto group = [this](std::int64_t h) {
        const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(h);
        return g ? g->units : std::vector<std::int64_t>{};
    };
    auto suicide = [this](std::int64_t h, bool on) {
        if (!unit(h)) return;
        if (on) natives_.suicide.insert(h);
        else natives_.suicide.erase(h);
    };

    vm.bind_since(script::kRunVersion, "AISetUnitScriptControlled", [this](NativeCall& c) {
        set_script_controlled(c.i(0), c.b(1));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "AISetGroupScriptControlled", [this, group](NativeCall& c) {
        for (std::int64_t h : group(c.i(0))) set_script_controlled(h, c.b(1));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "AITimePause", [this](NativeCall& c) {
        natives_.ai_time_paused = c.b(0);
        rt_.set_ai_time_paused(c.b(0));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "AISetUnitSuicide", [suicide](NativeCall& c) {
        suicide(c.i(0), c.b(1));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "AISetGroupSuicide", [group, suicide](NativeCall& c) {
        for (std::int64_t h : group(c.i(0))) suicide(h, c.b(1));
        return Value{};
    });
}

}
