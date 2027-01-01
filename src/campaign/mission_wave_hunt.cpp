#include <algorithm>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "omc/campaign/mission_script.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

void MissionScript::bind_wave_hunt() {
    rt_.vm().bind_since(script::kRunVersion, "AIRemoveUnitFromAnyWavesAndSetHome", [this](NativeCall& c) {
        static const bool stay_old = std::getenv("OMC_WAVE_HOME_OLD") != nullptr;
        leave_waves(c.i(0));
        const sim::Unit* u = unit(c.i(0));
        const script::PointObj* home = rt_.vm().as<script::PointObj>(c.i(1));
        if (stay_old || !home || !u || !u->alive) return Value{};
        for (LiveWave& w : live_waves_) w.units.erase(std::remove(w.units.begin(), w.units.end(), c.i(0)), w.units.end());
        wave_order(c.i(0), sim::OrderType::AttackMove, sim::Fixed::from_double(home->x), sim::Fixed::from_double(home->y), false);
        return Value{};
    });
    if (std::getenv("OMC_WAVE_TARGET_GROUP_OLD")) return;
    rt_.vm().bind_since(script::kRunVersion, "AIAttackWaveSetTargetUnitGroup", [this](NativeCall& c) {
        WaveSetup& s = new_wave_target(int(c.i(0)));
        s.target_kind = kHuntTarget;
        s.target_unit = c.i(1);
        return Value{};
    });
}

void MissionScript::keep_hunted_groups(std::vector<std::int64_t>& ids) const {
    for (const auto& entry : wave_setup_)
        if (entry.second.target_kind == kHuntTarget) ids.push_back(entry.second.target_unit);
    for (const LiveWave& w : live_waves_)
        if (w.goal == std::uint8_t(WaveGoal::Hunt)) ids.push_back(w.goal_unit);
}

void MissionScript::hunt_group(LiveWave& w) {
    std::int64_t x = 0, y = 0, n = 0;
    for (std::int64_t h : w.units) {
        const sim::Unit& u = world_.units()[std::size_t(h - 1)];
        x += u.x.raw();
        y += u.y.raw();
        ++n;
    }
    const std::int64_t group = w.goal_unit;
    const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(group);
    const sim::Unit* prey = nullptr;
    std::int64_t best = 0;
    if (g && n > 0)
        for (std::int64_t h : g->units) {
            const sim::Unit* u = unit(h);
            if (!u || !u->alive || u->hidden || u->loaded) continue;
            const std::int64_t dx = u->x.raw() - x / n, dy = u->y.raw() - y / n, d = dx * dx + dy * dy;
            if (prey && d >= best) continue;
            prey = u;
            best = d;
        }
    if (prey) {
        w.tx = prey->x;
        w.ty = prey->y;
        return;
    }
    if (!next_wave_goal(w) && n > 0) {
        w.tx = sim::Fixed::from_raw(std::int32_t(x / n));
        w.ty = sim::Fixed::from_raw(std::int32_t(y / n));
    }
    w.goal = std::uint8_t(WaveGoal::Hunt);
    w.goal_unit = group;
}

}
