#include <algorithm>
#include <cctype>
#include <memory>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/rules/ability.hpp"
#include "omc/sim/damage_tap.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

struct DamageKind {
    const char* name;
    std::uint8_t bit;
};

constexpr DamageKind kDamageKinds[] = {{"c_unitDamageTypeSpell", sim::kDamageKindSpell},
                                       {"c_unitDamageTypeMelee", sim::kDamageKindMelee},
                                       {"c_unitDamageTypeRanged", sim::kDamageKindRanged},
                                       {"c_unitDamageTypeSplash", sim::kDamageKindSplash}};

bool same_id(const std::string& a, const std::string& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

}

bool MissionScript::damage_events() const { return !sim::damage_events_old() && !rt_.vm().first_run_version(); }

const std::string& MissionScript::damage_effect_name(const sim::TapDamage& d) {
    static const std::string kNone;
    if (!cat_) return kNone;
    if (d.effect != 0) {
        if (effect_names_.empty())
            for (const std::string& id : cat_->ids("CEffect")) effect_names_.emplace(app::behavior_id_hash(id), id);
        const auto it = effect_names_.find(d.effect);
        return it == effect_names_.end() ? kNone : it->second;
    }
    if (d.slot > 1 || d.attacker >= world_.units().size()) return kNone;
    const sim::Unit& a = world_.units()[d.attacker];
    const std::string& weapon = d.slot == 1 ? a.wpn2_id : a.wpn_id;
    if (weapon.empty()) return kNone;
    const auto [it, first] = weapon_effect_names_.try_emplace(weapon);
    if (first) it->second = cat_->weapon_damage_effect_id(weapon).value_or("");
    return it->second;
}

void MissionScript::raise_damages(const std::vector<sim::TapDamage>& damages) {
    const std::int64_t fatal_id = script_const("c_unitDamageFatal", -1), nonfatal_id = script_const("c_unitDamageNonFatal", -1);
    const auto& regs = rt_.registrations();
    const bool wanted = std::any_of(regs.begin(), regs.end(), [](const script::EventReg& r) { return r.event == "UnitDamaged"; });
    for (const sim::TapDamage& d : damages) {
        const std::size_t n = world_.units().size();
        if (d.target >= n) continue;
        const bool known = d.attacker < n;
        if (known) note_town_hit(d.attacker, d.target);
        if (!wanted) continue;
        const std::int64_t handle = unit_handle(d.target);
        const std::string effect = damage_effect_name(d);
        auto o = std::make_unique<OrderObj>();
        o->ability = effect;
        script::EventContext ev;
        ev.unit = ev.target = handle;
        ev.player = script_player(world_.units()[d.target].player);
        ev.other_unit = known ? unit_handle(d.attacker) : 0;
        ev.source_player = known || d.player >= 0 ? script_player(d.player) : -1;
        ev.amount = d.amount.to_double();
        ev.property = std::max(d.attempted.raw(), 0);
        ev.order = rt_.vm().add_object(std::move(o));
        unit_event_fires_["UnitDamaged"] += rt_.fire(
            "UnitDamaged",
            [&](const script::EventReg& r) {
                if (r.args.size() > 1 && r.args[1].i != 0 && rt_.resolve_unitref(r.args[1].i) != handle) return false;
                if (r.args.size() > 2 && r.args[2].i >= 0)
                    for (const DamageKind& k : kDamageKinds)
                        if (script_const(k.name, -1) == r.args[2].i && !(d.kind & k.bit)) return false;
                if (r.args.size() > 3 && fatal_id >= 0 && r.args[3].i == fatal_id && !d.fatal) return false;
                if (r.args.size() > 3 && nonfatal_id >= 0 && r.args[3].i == nonfatal_id && d.fatal) return false;
                return r.args.size() < 5 || r.args[4].str().empty() || same_id(r.args[4].str(), effect);
            },
            ev);
    }
}

void MissionScript::bind_damage_natives() {
    if (sim::damage_events_old()) return;
    bind_room("EventUnitDamageEffect", [this](NativeCall& c) {
        const OrderObj* o = rt_.vm().as<OrderObj>(c.th.ev.order);
        return Value::of_string(o ? o->ability : std::string());
    });
}

}
