#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <utility>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/sim/custom_resource.hpp"
#include "omc/sim/script_access.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr int kProgressStart = 0, kProgressCancel = 1, kProgressComplete = 2;
constexpr int kAbilAll = -1, kAbilQueue = -2, kAbilExecute = -3, kAbilCancel = -4, kAbilComplete = -6;
constexpr std::int64_t kAnyPlayer = 16;
constexpr std::int64_t kModifierIgnore = 0, kModifierHeld = 1;
constexpr std::int64_t kAttackGapTicks = 5 * script::Vm::kTicksPerSecond;

std::string lowered(std::string s) {
    for (char& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

}

void MissionScript::bind_event_natives() {
    script::Vm& vm = rt_.vm();
    vm.bind_since(script::kRunVersion, "EventUnitProgressUnit", [](NativeCall& c) { return Value::of_handle(c.th.ev.other_unit); });
    vm.bind_since(script::kRunVersion, "EventUnitProgressObjectType", [this](NativeCall& c) {
        const OrderObj* o = rt_.vm().as<OrderObj>(c.th.ev.order);
        return Value::of_string(o ? o->ability : std::string());
    });
    vm.bind_since(script::kRunVersion, "EventUnitAbility", [this](NativeCall& c) {
        const OrderObj* o = rt_.vm().as<OrderObj>(c.th.ev.order);
        auto a = std::make_unique<script::AbilCmdObj>();
        if (o) {
            a->ability = o->ability;
            static const bool unnamed_old = native_switch("OMC_SCRIPT_CAST_COMMAND_OLD");
            a->index = unnamed_old ? o->cmd : std::max(o->cmd, 0);
        }
        return Value::of_handle(rt_.vm().add_object(std::move(a)));
    });
    vm.bind_since(script::kRunVersion, "EventUnitAbilityStage", [](NativeCall& c) { return Value::of_int(c.th.ev.property); });
    vm.bind_since(script::kRunVersion, "EventPlayerPropertyChangeInt",
            [](NativeCall& c) { return Value::of_int(std::int64_t(std::floor(c.th.ev.amount))); });
    bind_room("EventKeyPressed", [](NativeCall& c) { return Value::of_int(c.th.ev.property >> 3); });
    bind_room("EventMouseClickedButton", [](NativeCall& c) { return Value::of_int(c.th.ev.property); });
    bind_room("EventKeyShift", [](NativeCall& c) { return Value::of_bool((c.th.ev.property & kKeyShift) != 0); });
    bind_room("EventKeyControl", [](NativeCall& c) { return Value::of_bool((c.th.ev.property & kKeyControl) != 0); });
    bind_room("EventKeyAlt", [](NativeCall& c) { return Value::of_bool((c.th.ev.property & kKeyAlt) != 0); });
    vm.bind_since(script::kRunVersion, "EventPlayerPropertyChangeFixed", [](NativeCall& c) { return Value::of_fixed(c.th.ev.amount); });
}

void MissionScript::fire_ability_event(std::int64_t handle, const std::string& abil, int cmd, int stage, std::int64_t target) {
    if (rt_.vm().first_run_version() || native_switch("OMC_SCRIPT_EVENTS_OLD") || abil.empty()) return;
    const sim::Unit* u = unit(handle);
    if (!u) return;
    auto o = std::make_unique<OrderObj>();
    o->ability = abil;
    o->cmd = cmd;
    o->target = target;
    script::EventContext ev;
    ev.unit = handle;
    ev.player = script_player(u->player);
    ev.target = target;
    ev.property = stage;
    ev.order = rt_.vm().add_object(std::move(o));
    const std::string want = lowered(abil);
    if (const auto it = std::find_if(step_casts_.said.begin(), step_casts_.said.end(), [&](const auto& x) { return x.unit == handle && x.ability == want && x.stage == stage; }); it != step_casts_.said.end()) {
        step_casts_.said.erase(it);
        return;
    }
    unit_event_fires_["UnitAbility"] += rt_.fire(
        "UnitAbility",
        [this, handle, &want, cmd, stage](const script::EventReg& r) {
            if (r.args.size() > 1 && r.args[1].i != 0 && rt_.resolve_unitref(r.args[1].i) != handle) return false;
            if (r.args.size() > 3 && r.args[3].i != kAbilAll && r.args[3].i != stage) return false;
            if (r.args.size() < 3 || r.args[2].i == 0) return true;
            const script::AbilCmdObj* ac = rt_.vm().as<script::AbilCmdObj>(r.args[2].i);
            if (!ac || ac->ability.empty()) return true;
            return lowered(ac->ability) == want && (cmd < 0 || ac->index == cmd);
        },
        ev);
}

void MissionScript::script_hit(std::uint32_t attacker, std::uint32_t target) {
    if (rt_.vm().first_run_version() || native_switch("OMC_SCRIPT_EVENTS_OLD") || attacker >= world_.units().size() || target >= world_.units().size()) return;
    const std::int64_t now = rt_.vm().now();
    const auto [it, first] = natives_.attacks.try_emplace(attacker);
    const bool fresh = first || it->second.target != target || now - it->second.tick > kAttackGapTicks;
    it->second = {target, now};
    if (!fresh) return;
    const std::int64_t ah = unit_handle(attacker), th = unit_handle(target);
    script::EventContext ev;
    ev.unit = ah;
    ev.player = script_player(world_.units()[attacker].player);
    ev.target = th;
    ev.other_unit = th;
    unit_event_fires_["UnitStartedAttack"] += rt_.fire(
        "UnitStartedAttack",
        [this, ah](const script::EventReg& r) {
            return r.args.size() < 2 || r.args[1].i == 0 || rt_.resolve_unitref(r.args[1].i) == ah;
        },
        ev);
}

void MissionScript::scan_script_events() {
    scan_unit_creations();
    scan_unit_targets();
    std::vector<sim::World::TapCast> casts = std::exchange(step_casts_.casts, {});
    std::vector<sim::TapStage> stages = std::exchange(step_casts_.stages, {});
    for (const sim::TapCast& c : world_.take_tap_casts()) casts.push_back(c);
    for (sim::TapStage& s : sim::ScriptAccess::take_stages(world_)) stages.push_back(std::move(s));
    if (rt_.vm().first_run_version() || native_switch("OMC_SCRIPT_EVENTS_OLD")) return;
    bool units = false, props = false;
    for (const script::EventReg& r : rt_.registrations()) {
        if (r.event == "PlayerPropChange") props = true;
        else if (r.event == "UnitConstructProgress" || r.event == "UnitTrainProgress" || r.event == "UnitBecomesIdle" ||
                 r.event == "UnitAbility")
            units = true;
    }
    if (props) scan_player_props();
    if (!units) return;
    const bool watching = natives_.watching;
    scan_unit_states(std::move(casts));
    raise_morph_stages(stages, watching);
    scan_ability_stages(std::move(stages), watching);
    step_casts_.said.clear();
}

void MissionScript::raise_casts_before_hits(const std::vector<sim::TapDamage>& damages) {
    static const bool old = native_switch("OMC_SCRIPT_CAST_ORDER_OLD");
    if (old || damages.empty() || rt_.vm().first_run_version() || !natives_.watching || !ability_namer_) return;
    const auto& regs = rt_.registrations();
    if (std::none_of(regs.begin(), regs.end(), [](const script::EventReg& r) { return r.event == "UnitAbility"; })) return;
    step_casts_.casts = world_.take_tap_casts();
    step_casts_.stages = sim::ScriptAccess::take_stages(world_);
    std::set<std::uint32_t> hitters;
    for (const sim::TapDamage& d : damages) hitters.insert(d.attacker);
    std::vector<SaidStage> said;
    const auto raise = [&](std::uint32_t id, std::uint32_t ability, int stage, std::uint32_t target) {
        const std::string name = ability_namer_(ability);
        const std::int64_t at = target < world_.units().size() ? unit_handle(target) : 0;
        fire_ability_event(unit_handle(id), name, -1, stage, at);
        said.push_back({unit_handle(id), lowered(name), stage});
    };
    for (const sim::TapCast& c : step_casts_.casts) {
        if (!hitters.count(c.id) || c.id >= world_.units().size()) continue;
        const bool fresh = c.id >= natives_.watch.size() || natives_.watch[c.id].cast_ability != int(c.ability) || natives_.watch[c.id].cast_done;
        if (fresh) raise(c.id, c.ability, kAbilQueue, c.target);
        raise(c.id, c.ability, kAbilExecute, c.target);
        if (sim::harvest_stages_old()) continue;
        const auto known = natives_.stages.find(c.id);
        bool walked = known != natives_.stages.end() && known->second.waiting == int(c.ability) && known->second.walked;
        for (const sim::TapStage& s : step_casts_.stages) {
            if (s.id != c.id || s.ability != c.ability || s.command >= 0) continue;
            if (s.stage == sim::kStageCast || (s.stage == sim::kStageApproach && !walked)) raise(s.id, s.ability, s.stage, s.target);
            walked = walked || s.stage == sim::kStageApproach;
            if (s.stage == sim::kStageCast) break;
        }
    }
    step_casts_.said = std::move(said);
}

void MissionScript::scan_player_props() {
    const std::int64_t any = script_const("c_playerAny", 16);
    std::set<std::pair<int, int>> wanted;
    for (const script::EventReg& r : rt_.registrations()) {
        if (r.event != "PlayerPropChange" || r.args.size() < 3) continue;
        const int p = int(r.args[1].i), prop = int(r.args[2].i);
        for (int k = 0; k < 16; ++k)
            if ((p < 0 || p == any || p == k) && world_player(k) >= 0) wanted.insert({k, prop});
    }
    for (const auto& key : wanted) {
        const std::int64_t value =
            rt_.vm().call_native("PlayerGetPropertyInt", {Value::of_int(key.first), Value::of_int(key.second)}).i;
        const auto [it, first] = natives_.props.try_emplace(key, value);
        if (first || it->second == value) continue;
        it->second = value;
        script::EventContext ev;
        ev.player = key.first;
        ev.property = key.second;
        ev.amount = double(value);
        unit_event_fires_["PlayerPropChange"] += rt_.fire(
            "PlayerPropChange",
            [&key, any](const script::EventReg& r) {
                return r.args.size() > 2 && (r.args[1].i < 0 || r.args[1].i == any || r.args[1].i == key.first) && r.args[2].i == key.second;
            },
            ev);
    }
}

void MissionScript::fire_progress(const char* event, std::int64_t handle, std::int64_t other, int stage, const std::string& type) {
    const sim::Unit* u = unit(handle);
    if (!u) return;
    auto o = std::make_unique<OrderObj>();
    o->ability = type;
    script::EventContext ev;
    ev.unit = handle;
    ev.player = script_player(u->player);
    ev.other_unit = other;
    ev.property = stage;
    ev.order = rt_.vm().add_object(std::move(o));
    unit_event_fires_[event] += rt_.fire(
        event,
        [this, handle, stage](const script::EventReg& r) {
            if (r.args.size() > 1 && r.args[1].i != 0 && rt_.resolve_unitref(r.args[1].i) != handle) return false;
            return r.args.size() < 3 || r.args[2].i == stage;
        },
        ev);
}

bool unload_command_old() {
    static const bool old = native_switch("OMC_SCRIPT_UNLOAD_COMMAND_OLD") || native_switch("OMC_SCRIPT_TRANSPORT_EVENT_OLD");
    return old;
}

void MissionScript::note_unload(std::uint32_t id, int command) {
    if (unload_command_old() || rt_.vm().first_run_version() || id >= natives_.watch.size()) return;
    natives_.watch[id].unloading = std::uint8_t(command);
}

int MissionScript::unload_command(const sim::Unit& u, const sim::Order& o) const {
    if (o.target == u.id || (u.attributes & sim::kAttrStructure) != 0) return 1;
    if (unload_command_old() || rt_.vm().first_run_version()) return o.tx == u.x && o.ty == u.y ? 1 : 2;
    if (u.id < natives_.watch.size() && natives_.watch[u.id].unloading == 2) return 2;
    const sim::Fixed dx = o.tx - u.x, dy = o.ty - u.y, reach = u.speed * sim::World::dt();
    return dx * dx + dy * dy <= reach * reach ? 1 : 2;
}

void MissionScript::watch_transport(const sim::Unit& u, std::int64_t handle, UnitWatch& w, bool fire) {
    const bool aloft = u.alive && (u.attributes & sim::kAttrStructure) != 0 && (u.flying || u.land_pending);
    const sim::Order* front = u.alive && !u.orders.empty() && u.orders.front().type == sim::OrderType::Unload ? &u.orders.front() : nullptr;
    if (fire && u.alive && cat_ && aloft != w.aloft) {
        const std::string air = cat_->liftoff_target(u.catalog_id);
        fire_ability_event(handle, aloft ? cat_->liftoff_ability(u.catalog_id) : cat_->land_ability(air.empty() ? u.catalog_id : air), 0, kAbilComplete, 0);
    }
    const bool just_landed = w.aloft && !aloft;
    if (fire && u.alive && w.unloading != 0 && !front && !just_landed) {
        sim::Order done;
        done.type = sim::OrderType::Unload;
        fire_ability_event(handle, order_ability(u, done), w.unloading, world_.cargo_used(u.id) > 0 ? kAbilCancel : kAbilComplete, 0);
    }
    w.aloft = aloft;
    if (!front && !just_landed) w.unloading = 0;
    else if (front && w.unloading == 0) w.unloading = std::uint8_t(unload_command(u, *front));
}

void MissionScript::scan_unit_states(std::vector<sim::World::TapCast> casts) {
    const std::size_t n = world_.units().size();
    std::stable_sort(casts.begin(), casts.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    auto carried = casts.cbegin();
    const bool baseline = !natives_.watching;
    natives_.watching = true;
    static const bool transport_old = native_switch("OMC_SCRIPT_TRANSPORT_EVENT_OLD");

    std::map<std::pair<std::uint32_t, std::string>, int> queued;
    world_.each_pending([&](std::uint32_t producer, const std::string& type, int count) {
        if (producer < n && world_.units()[producer].alive) queued[{producer, type}] += count;
    });

    std::map<std::pair<int, std::string>, std::vector<std::uint32_t>> born;
    for (std::uint32_t id = 0; id < n; ++id) {
        const sim::Unit& u = world_.units()[id];
        const bool fresh = id >= natives_.watch.size();
        if (fresh) natives_.watch.resize(std::size_t(id) + 1);
        UnitWatch& w = natives_.watch[id];
        const bool idle = u.alive && (u.orders.empty() || u.orders.front().type == sim::OrderType::Idle);
        const bool building = u.alive && u.constructing;
        const std::int64_t handle = unit_handle(id);

        if (!baseline && fresh && u.alive && !building) born[{u.player, u.catalog_id}].push_back(id);

        if (!baseline) {
            const std::int64_t builder = u.builder != sim::kNoTarget && u.builder < n ? unit_handle(u.builder) : handle;
            if (building && !w.constructing)
                fire_progress("UnitConstructProgress", builder, handle, kProgressStart, u.catalog_id);
            else if (!building && w.constructing)
                fire_progress("UnitConstructProgress", builder, handle, u.alive ? kProgressComplete : kProgressCancel,
                              u.catalog_id);
            if (const auto warp = natives_.warps.find(id); warp != natives_.warps.end() && building != w.constructing)
                fire_progress("UnitTrainProgress", unit_handle(warp->second), handle,
                              building ? kProgressStart : u.alive ? kProgressComplete : kProgressCancel, u.catalog_id);
        }

        if (!baseline && !fresh && u.alive && idle != w.idle)
            unit_event_fires_["UnitBecomesIdle"] += fire_idle(handle, idle);

        const sim::Order* cast = u.alive && !u.orders.empty() && u.orders.front().type == sim::OrderType::Cast
                                     ? &u.orders.front()
                                     : nullptr;
        const int now_ability = cast ? int(cast->ability) : -1;
        const std::int64_t target = cast && cast->target != sim::kNoTarget ? unit_handle(cast->target) : 0;
        if (ability_namer_ && !baseline) {
            const auto fire = [&](int ability, int stage, std::int64_t at) {
                fire_ability_event(handle, ability_namer_(std::uint32_t(ability)), -1, stage, at);
            };
            const auto close = [&] {
                if (w.cast_ability >= 0) fire(w.cast_ability, w.cast_done ? kAbilComplete : kAbilCancel, 0);
                w.cast_ability = -1;
                w.cast_done = false;
            };
            for (; carried != casts.end() && carried->id == id; ++carried) {
                const int ability = int(carried->ability);
                const std::int64_t at = carried->target < n ? unit_handle(carried->target) : 0;
                if (w.cast_ability != ability && w.cast_ability >= 0 && !w.cast_done && now_ability == w.cast_ability) {
                    for (const int stage : {kAbilQueue, kAbilExecute, kAbilComplete}) fire(ability, stage, at);
                    continue;
                }
                if (w.cast_ability != ability || w.cast_done) {
                    close();
                    fire(ability, kAbilQueue, at);
                    w.cast_ability = ability;
                }
                fire(ability, kAbilExecute, at);
                w.cast_done = true;
            }
            if (now_ability != w.cast_ability || (w.cast_done && cast->phase < 2)) {
                close();
                if (now_ability >= 0) fire(now_ability, kAbilQueue, target);
            }
        }
        if (!transport_old) watch_transport(u, handle, w, !baseline && !fresh);
        w.cast_ability = now_ability;
        if (now_ability < 0) w.cast_done = false;
        w.idle = idle;
        w.constructing = building;
        w.alive = u.alive;
    }

    for (auto it = natives_.warps.begin(); it != natives_.warps.end();)
        it = world_.units()[it->first].alive && world_.units()[it->first].constructing ? std::next(it) : natives_.warps.erase(it);

    if (!baseline && queued != natives_.queued) {
        std::set<std::pair<std::uint32_t, std::string>> keys;
        for (const auto& [k, v] : queued) keys.insert(k);
        for (const auto& [k, v] : natives_.queued) keys.insert(k);
        for (const auto& key : keys) {
            const auto before_it = natives_.queued.find(key);
            const auto after_it = queued.find(key);
            const int before = before_it == natives_.queued.end() ? 0 : before_it->second;
            const int after = after_it == queued.end() ? 0 : after_it->second;
            const std::int64_t producer = unit_handle(key.first);
            for (int k = before; k < after; ++k) fire_progress("UnitTrainProgress", producer, 0, kProgressStart, key.second);
            if (after >= before) continue;
            std::vector<std::uint32_t>& made = born[{world_.units()[key.first].player, key.second}];
            for (int k = after; k < before; ++k) {
                if (made.empty()) {
                    fire_progress("UnitTrainProgress", producer, 0, kProgressCancel, key.second);
                    continue;
                }
                fire_progress("UnitTrainProgress", producer, unit_handle(made.front()), kProgressComplete, key.second);
                made.erase(made.begin());
            }
        }
    }
    natives_.queued = std::move(queued);
}

std::size_t MissionScript::fire_idle(std::int64_t handle, bool idle) {
    const sim::Unit* u = unit(handle);
    if (!u) return 0;
    script::EventContext ev;
    ev.unit = handle;
    ev.player = script_player(u->player);
    return rt_.fire(
        "UnitBecomesIdle",
        [this, handle, idle](const script::EventReg& r) {
            if (r.args.size() > 1 && r.args[1].i != 0 && rt_.resolve_unitref(r.args[1].i) != handle) return false;
            return r.args.size() < 3 || (r.args[2].i != 0) == idle;
        },
        ev);
}

std::int64_t MissionScript::key_code(const std::string& key) {
    if (key.empty()) return -1;
    std::vector<std::string> names{key};
    if (key == "Enter") names.push_back("Return");
    if (key == "Backspace") names.push_back("BackSpace");
    if (key == "BackSlash") names.push_back("Backslash");
    for (const std::string& name : names)
        if (const script::Value* v = rt_.vm().global("c_key" + name)) return v->i;
    return -1;
}

bool MissionScript::wants_key(const std::string& key, int modifiers, int script_player) {
    const std::int64_t code = key_code(key);
    if ((code < 0 && native_switch("OMC_NAMELESS_KEY_OLD")) || rt_.vm().first_run_version() || native_switch("OMC_SCRIPT_CLIENT_EVENTS_OLD")) return false;
    for (const script::EventReg& r : rt_.registrations())
        if (!r.done && r.event == "KeyPressed" && key_matches(r, code, modifiers, script_player)) return true;
    return false;
}

bool MissionScript::key_matches(const script::EventReg& r, std::int64_t code, int modifiers, int script_player) const {
    const auto arg = [&r](std::size_t k, std::int64_t other) { return k < r.args.size() ? r.args[k].i : other; };
    if (const std::int64_t p = arg(1, -1); p >= 0 && p != kAnyPlayer && p != script_player) return false;
    if (const std::int64_t k = arg(2, -1); k >= 0 && (k != code || (modifiers & kKeySpent) != 0)) return false;
    const bool up = (modifiers & kKeyUp) != 0;
    if ((arg(3, 1) == 0) != up || (up && native_switch("OMC_SCRIPT_KEY_UP_OLD"))) return false;
    const std::pair<std::size_t, int> held[] = {{4, kKeyShift}, {5, kKeyControl}, {6, kKeyAlt}};
    for (const auto& [at, bit] : held) {
        const std::int64_t want = arg(at, kModifierIgnore);
        if (want != kModifierIgnore && (want == kModifierHeld) != ((modifiers & bit) != 0)) return false;
    }
    return true;
}

void MissionScript::raise_key(const std::string& key, int modifiers, int script_player) {
    const std::int64_t code = key_code(key);
    if ((code < 0 && native_switch("OMC_NAMELESS_KEY_OLD")) || rt_.vm().first_run_version()) return;
    script::EventContext ev;
    ev.player = script_player;
    ev.property = int(code * 8) + (modifiers & ~(kKeyUp | kKeySpent));
    rt_.fire("KeyPressed", [&](const script::EventReg& r) { return key_matches(r, code, modifiers, script_player); }, ev);
}

void MissionScript::raise_abort_mission(int script_player) {
    if (rt_.vm().first_run_version() || native_switch("OMC_SCRIPT_CLIENT_EVENTS_OLD")) return;
    const StepGuard guard(in_step_);
    script::EventContext ev;
    ev.player = script_player;
    rt_.fire(
        "AbortMission",
        [script_player](const script::EventReg& r) {
            return r.args.size() < 2 || r.args[1].i < 0 || r.args[1].i == kAnyPlayer || r.args[1].i == script_player;
        },
        ev);
    rt_.vm().run_ready();
}

void MissionScript::raise_load_done() {
    if (rt_.vm().first_run_version() || native_switch("OMC_SCRIPT_CLIENT_EVENTS_OLD")) return;
    if (hub_.screens.save_banks.open && !native_switch("OMC_SAVE_BANKS_KEPT_OLD")) {
        const StepGuard guard(in_step_);
        rt_.vm().run_ready();
    }
    drop_save_banks();
    rt_.fire("LoadGameDone", [](const script::EventReg&) { return true; }, script::EventContext{});
}

void MissionScript::raise_save(bool done) {
    if (rt_.vm().first_run_version() || native_switch("OMC_SCRIPT_CLIENT_EVENTS_OLD")) return;
    script::EventContext ev;
    ev.player = 1;
    hub_.screens.save_banks = {!done, {}};
    rt_.fire(done ? "SaveGameDone" : "SaveGame", [](const script::EventReg&) { return true; }, ev);
}

void MissionScript::raise_movie_marker(int script_player, const std::string& name) {
    if (rt_.vm().first_run_version() || native_switch("OMC_SCRIPT_CLIENT_EVENTS_OLD")) return;
    auto o = std::make_unique<OrderObj>();
    o->ability = name;
    script::EventContext ev;
    ev.player = script_player;
    ev.order = rt_.vm().add_object(std::move(o));
    rt_.fire(
        "MovieFunction",
        [script_player, &name](const script::EventReg& r) {
            if (r.args.size() > 1 && r.args[1].i >= 0 && r.args[1].i != kAnyPlayer && r.args[1].i != script_player) return false;
            return r.args.size() < 3 || r.args[2].str() == name;
        },
        ev);
}

}
