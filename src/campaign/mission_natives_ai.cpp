#include <algorithm>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/sim/world.hpp"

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

bool MissionScript::raise_unit(std::uint32_t id) {
    if (world_.is_burrowing(id)) return true;
    const sim::Unit& u = world_.units()[id];
    const std::string form = cat_ ? cat_->burrowed_variant(u.catalog_id) : std::string();
    const std::string up = cat_ ? cat_->unburrow_ability(form.empty() ? u.catalog_id : form) : std::string();
    return !up.empty() && give_ability_order(id, up, 0, sim::kNoTarget, false, 0.0, 0.0, false);
}

void MissionScript::step_thinking() {
    static constexpr std::int64_t kWrittenForAll = 16;
    UnitThinking::Ways ways;
    ways.ours = [this](const sim::Unit& u) { return campaign_ai_.count(script_player(u.player)) && !natives_.script_controlled.count(unit_handle(u.id)); };
    ways.written = [this](const sim::Unit& u) -> const std::string* {
        for (const std::int64_t player : {std::int64_t(script_player(u.player)), kWrittenForAll})
            if (const auto it = data_.catalog_values.find(catalog_value_key("CUnit", u.catalog_id, kThinkField, player)); it != data_.catalog_values.end())
                return &it->second;
        return nullptr;
    };
    ways.call = [this](const std::string& function, std::uint32_t id, const std::vector<std::uint32_t>& near) {
        const script::Program& prog = rt_.vm().program();
        const int fn = prog.find_function(function);
        if (fn < 0 || prog.functions[std::size_t(fn)].params.size() != 3) return false;
        std::vector<std::int64_t> group;
        for (const std::uint32_t o : near) group.push_back(unit_handle(o));
        rt_.vm().run_now(fn, {Value::of_int(script_player(world_.units()[id].player)), Value::of_handle(unit_handle(id)), Value::of_handle(new_group(std::move(group)))});
        return true;
    };
    ways.cast = [this](std::uint32_t id, const UnitThinking::Cast& c) { return give_ability_order(id, c.ability, 0, c.target, c.at_point, c.x, c.y, false); };
    natives_.thinking.step(world_, *cat_, rt_.vm().now(), ways);
}

void MissionScript::step_own_units() {
    if (cat_ && !campaign_ai_.empty() && !natives_.ai_time_paused)
        natives_.computer_forms.step(
            world_, *cat_, rt_.vm().now(),
            [this](const sim::Unit& u) { return campaign_ai_.count(script_player(u.player)) && !natives_.script_controlled.count(unit_handle(u.id)); },
            [this](std::uint32_t id, const std::string& ability) { return give_ability_order(id, ability, 0, sim::kNoTarget, false, 0.0, 0.0, false); });
    if (cat_ && !campaign_ai_.empty() && !natives_.ai_time_paused && !presentation_.cinematic) step_thinking();
    static const bool old = std::getenv("OMC_SUICIDE_UNITS_OLD") != nullptr;
    if (old || natives_.ai_time_paused || rt_.vm().now() % script::Vm::kTicksPerSecond != 0) return;
    for (auto it = natives_.suicide.begin(); it != natives_.suicide.end();) {
        const std::int64_t h = *it;
        const sim::Unit* u = unit(h);
        if (!u || !u->alive) {
            it = natives_.suicide.erase(it);
            continue;
        }
        ++it;
        if (u->hidden || u->loaded || !u->orders.empty() || (u->attributes & sim::kAttrStructure) || natives_.script_controlled.count(h) ||
            in_wave_.count(h) || unit_fights(*u))
            continue;
        if (u->burrowed) {
            raise_unit(std::uint32_t(h - 1));
            continue;
        }
        if (u->speed.raw() <= 0) continue;
        LiveWave alone;
        alone.player = script_player(u->player);
        alone.units = {h};
        if (next_wave_goal(alone)) wave_order(h, sim::OrderType::AttackMove, alone.tx, alone.ty, false);
    }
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
    if (!native_switch("OMC_AI_CAST_OLD"))
        vm.bind_since(script::kRunVersion, "AICast", [this](NativeCall& c) {
            const OrderObj* o = rt_.vm().as<OrderObj>(c.i(1));
            return Value::of_int(o && issue_unit_order(c.i(0), *o, 0) ? 1 : 0);
        });
    bind_ai_filter_natives();
}

}
