#include <algorithm>
#include <cctype>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/rules/ability.hpp"
#include "omc/sim/script_access.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

bool same_id(const std::string& a, const std::string& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

std::string known_id(const data::Catalog& cat, const char* kind, const std::string& id) {
    if (cat.find(kind, id)) return id;
    for (const std::string& k : cat.ids(kind))
        if (same_id(k, id)) return k;
    return {};
}

bool creation_fits(const data::Catalog& cat, const sim::World& world, const sim::TapCreated& t, const std::string& ability,
                   const std::string& behavior) {
    if (ability.empty() && behavior.empty()) return true;
    const std::string abil = ability.empty() ? ability : known_id(cat, "CAbil", ability);
    const std::string beh = behavior.empty() ? behavior : known_id(cat, "CBehavior", behavior);
    if (abil.empty() != ability.empty() || beh.empty() != behavior.empty()) return false;
    const std::string& maker = world.units()[t.creator].catalog_id;
    switch (t.by) {
        case sim::TapCreated::By::Spawner: {
            if (!abil.empty() || !cat.spawn_behavior(beh)) return false;
            const std::vector<std::string> own = cat.array_links("CUnit", maker, "BehaviorArray");
            return std::find(own.begin(), own.end(), beh) != own.end();
        }
        case sim::TapCreated::By::Train: {
            if (!beh.empty()) return false;
            const std::string& made = world.units()[t.unit].catalog_id;
            const auto rows = cat.ability_info_rows(abil);
            return std::any_of(rows.begin(), rows.end(), [&made](const auto& r) { return r.unit == made; });
        }
        case sim::TapCreated::By::Effect:
            return sim::ScriptAccess::created_through(world, t.node, abil.empty() ? 0 : app::behavior_id_hash(abil),
                                                      beh.empty() ? 0 : app::behavior_id_hash(beh));
        case sim::TapCreated::By::Unknown: break;
    }
    return false;
}

}

sim::EffectRef MissionScript::script_effect(const std::string& id) {
    if (!cat_ || id.empty()) return sim::kNoEffect;
    const std::string key = "effect:" + id;
    const auto it = beh_refs_.find(key);
    if (it != beh_refs_.end()) return it->second;
    std::vector<std::string> gaps;
    const sim::EffectRef ref = app::effect_by_id(*cat_, world_, id, &gaps);
    if (ref == sim::kNoEffect) note_unsupported("effect " + id + (gaps.empty() ? " not built" : " not built: " + gaps.front()));
    beh_refs_.emplace(key, ref);
    return ref;
}

void MissionScript::run_script_effect(std::int64_t player, const std::string& id, sim::EffectContext ctx) {
    if (player < 0 || player >= 16) return;
    const sim::EffectRef ref = script_effect(id);
    if (ref == sim::kNoEffect) return;
    ctx.origin = world_player(int(player));
    ctx.sx = ctx.cast_x = ctx.tx;
    ctx.sy = ctx.cast_y = ctx.ty;
    ctx.has_cast_point = true;
    sim::ScriptAccess::run_effect(world_, ref, ctx);
}

void MissionScript::bind_effect_natives() {
    if (native_switch("OMC_SCRIPT_EFFECTS_OLD")) return;
    bind_room("PlayerCreateEffectPoint", [this](NativeCall& c) {
        const auto* p = rt_.vm().as<script::PointObj>(c.i(2));
        if (!p) return Value{};
        sim::EffectContext ctx;
        ctx.tx = sim::Fixed::from_double(p->x);
        ctx.ty = sim::Fixed::from_double(p->y);
        run_script_effect(c.i(0), c.s(1), ctx);
        return Value{};
    });
    bind_room("PlayerCreateEffectUnit", [this](NativeCall& c) {
        const sim::Unit* u = unit(c.i(2));
        if (!u) return Value{};
        sim::EffectContext ctx;
        ctx.target = u->id;
        ctx.tx = u->x;
        ctx.ty = u->y;
        run_script_effect(c.i(0), c.s(1), ctx);
        return Value{};
    });
    if (!native_switch("OMC_EFFECTS_CLEAR_OLD"))
        rt_.vm().bind_since(script::kRunVersion, "ActorWorldParticleFXDestroy", [this](NativeCall&) {
            ++natives_.effects_cleared;
            return Value{};
        });
    bind_room("GameDestroyEffects", [this](NativeCall& c) {
        const auto* p = rt_.vm().as<script::PointObj>(c.i(0));
        if (!p || c.s(3).empty()) return Value{};
        sim::ScriptAccess::destroy_effects(world_, app::behavior_id_hash(c.s(3)), sim::Fixed::from_double(p->x), sim::Fixed::from_double(p->y),
                                           sim::Fixed::from_double(double(c.i(1)) / double(script::kFixedOne)), std::int32_t(std::clamp<std::int64_t>(c.i(2), 0, INT32_MAX)));
        return Value{};
    });
    bind_room("EventUnitCreatedUnit", [](NativeCall& c) { return Value::of_handle(c.th.ev.other_unit); });
}

void MissionScript::scan_unit_creations() {
    const std::vector<sim::TapCreated> made = world_.take_tap_creations();
    if (run_report_) run_report_->made(made);
    note_rebuild_trained(made);
    if (rt_.vm().first_run_version() || native_switch("OMC_SCRIPT_EFFECTS_OLD")) return;
    const std::size_t n = world_.units().size();
    const auto& heard = rt_.registrations();
    const bool warps_heard = !made.empty() && !native_switch("OMC_SCRIPT_WARP_EVENT_OLD") &&
                             std::any_of(heard.begin(), heard.end(), [](const script::EventReg& r) { return r.event == "UnitTrainProgress"; });
    for (const sim::TapCreated& t : made) {
        if (t.creator >= n || t.unit >= n) continue;
        if (const sim::Unit& u = world_.units()[t.unit]; warps_heard && u.warp_forming && u.constructing) natives_.warps[t.unit] = t.creator;
        const std::int64_t creator = unit_handle(t.creator);
        script::EventContext ev;
        ev.unit = creator;
        ev.player = script_player(world_.units()[t.creator].player);
        ev.other_unit = unit_handle(t.unit);
        unit_event_fires_["UnitCreated"] += rt_.fire(
            "UnitCreated",
            [this, creator, &t](const script::EventReg& r) {
                if (r.args.size() > 1 && r.args[1].i != 0 && rt_.resolve_unitref(r.args[1].i) != creator) return false;
                const std::string ability = r.args.size() > 2 ? r.args[2].str() : std::string();
                const std::string behavior = r.args.size() > 3 ? r.args[3].str() : std::string();
                if (ability.empty() && behavior.empty()) return true;
                return cat_ && creation_fits(*cat_, world_, t, ability, behavior);
            },
            ev);
    }
}

void MissionScript::scan_unit_targets() {
    if (rt_.vm().first_run_version() || native_switch("OMC_SCRIPT_EFFECTS_OLD")) return;
    const auto& regs = rt_.registrations();
    if (std::none_of(regs.begin(), regs.end(), [](const script::EventReg& r) { return r.event == "UnitAcquiredTarget"; })) return;
    const bool baseline = !natives_.targeting;
    natives_.targeting = true;
    const std::size_t n = world_.units().size();
    for (std::uint32_t id = 0; id < n; ++id) {
        const sim::Unit& u = world_.units()[id];
        if (!u.alive) {
            natives_.targets.erase(id);
            continue;
        }
        const std::uint32_t target = u.target;
        if (target >= n || !world_.units()[target].alive) continue;
        const auto [it, first] = natives_.targets.try_emplace(id, target);
        if (!first && it->second == target) continue;
        it->second = target;
        if (baseline) continue;
        const std::int64_t handle = unit_handle(id);
        script::EventContext ev;
        ev.unit = handle;
        ev.player = script_player(u.player);
        ev.target = ev.other_unit = unit_handle(target);
        unit_event_fires_["UnitAcquiredTarget"] += rt_.fire(
            "UnitAcquiredTarget",
            [this, handle](const script::EventReg& r) {
                return r.args.size() < 2 || r.args[1].i == 0 || rt_.resolve_unitref(r.args[1].i) == handle;
            },
            ev);
    }
}

}
