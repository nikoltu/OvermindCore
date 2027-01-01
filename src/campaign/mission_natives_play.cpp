#include <algorithm>
#include <cmath>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/abil_charge.hpp"
#include "omc/data/catalog.hpp"
#include "omc/rules/ability.hpp"
#include "omc/sim/script_access.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr std::int64_t kSpendAll = -1;
constexpr const char* kSpendPlaces[] = {"Ability", "Behavior", "Unit", "Player", "Global"};

std::uint8_t colour_part(std::int64_t packed, int shift) {
    const double pct = double((packed >> shift) & 0x3FFF) / 100.0;
    return std::uint8_t(std::clamp(std::lround(pct * 2.55), 0L, 255L));
}

std::string bare_link(const std::string& link) { return link.rfind("Abil/", 0) == 0 ? link.substr(5) : link; }

int charge_ticks(double seconds) { return int(seconds * double(sim::World::kTicksPerSecond) + 0.5); }

sim::CastChargeSpec cast_charge(const data::ChargeSpec& c, const std::string& ability) {
    sim::CastChargeSpec s;
    s.link = c.link.empty() ? ability : c.link;
    s.start = std::int32_t(c.cast_start());
    s.max = std::int32_t(c.count_max);
    s.start_ticks = charge_ticks(c.time_start);
    s.use_ticks = charge_ticks(c.time_use);
    return s;
}

std::string cooldown_place(const data::Catalog& cat, const std::string& ability) {
    std::string place;
    for (const core::XmlNode& n : cat.resolved("CAbil", ability)) {
        if (n.name != "Cost") continue;
        for (const core::XmlNode& c : n.children) {
            if (c.name != "Cooldown") continue;
            place = c.attr_or("Location", place);
            for (const core::XmlNode& f : c.children)
                if (f.name == "Location") place = f.attr_or("value", place);
        }
    }
    return place;
}

}

void MissionScript::add_charge_used(std::int64_t handle, const std::string& ability, std::int64_t used) {
    const sim::Unit* u = unit(handle);
    const data::ChargeSpec c = data::ability_cost_charge(*cat_, ability);
    if (!u || !c.found || c.count_max <= 0.0) return;
    const std::uint32_t tag = app::behavior_id_hash(ability);
    if (world_.unit_charge(tag)) {
        const std::int64_t most = std::int64_t(c.count_max);
        world_.give_unit_charge(u->id, tag, -std::int32_t(std::clamp(used, -most, most)));
        return;
    }
    if (c.location != "Player") note_unsupported("charge of " + ability + " kept per " + (c.location.empty() ? "default place" : c.location));
    sim::ScriptAccess::add_charges_used(world_, u->player, cast_charge(c, ability), used);
}

void MissionScript::spend_ability(std::int64_t handle, const std::string& ability, std::int64_t location) {
    if (!cat_ || !cat_->find("CAbil", ability) || location < kSpendAll || location > 4) return;
    const std::uint32_t id = std::uint32_t(handle - 1);
    const auto here = [&](const std::string& place, const char* what) {
        if (location == kSpendAll) return true;
        if (place.empty()) note_unsupported("UnitAbilitySpend " + ability + " " + what + " names no place");
        return place == kSpendPlaces[location];
    };
    const sim::Fixed energy = app::ability_energy_cost(*cat_, ability);
    if (energy.raw() > 0 && here("", "energy")) sim::ScriptAccess::spend_energy(world_, id, energy);
    const sim::Fixed cooldown = app::ability_cooldown_sec(*cat_, ability);
    if (cooldown.raw() > 0 && here(cooldown_place(*cat_, ability), "cooldown")) {
        if (ability_booker_) ability_booker_(id, ability);
        sim::ScriptAccess::set_ability_cooldown(world_, id, app::behavior_id_hash(ability), cooldown);
    }
    const data::ChargeSpec c = data::ability_cost_charge(*cat_, ability);
    if (c.found && c.count_max > 0.0 && here(c.location, "charge"))
        add_charge_used(handle, ability, std::max<std::int64_t>(1, std::int64_t(c.count_use)));
}

void MissionScript::bind_play_natives() {
    if (native_switch("OMC_SCRIPT_PLAY_OLD")) return;
    bind_room("PowerLevel", [this](NativeCall& c) {
        const std::int64_t player = c.i(0);
        const auto* p = rt_.vm().as<script::PointObj>(c.i(1));
        if (!p || player < 0 || player >= 16 || c.s(2) != "PowerSource") return Value::of_int(0);
        return Value::of_int(world_.power_level_at(sim::Fixed::from_double(p->x), sim::Fixed::from_double(p->y), world_player(int(player))));
    });
    bind_room("MinimapPing", [this](NativeCall& c) {
        const auto* g = rt_.vm().as<script::PlayerGroupObj>(c.i(0));
        const auto* p = rt_.vm().as<script::PointObj>(c.i(1));
        if (!g || !p) return Value{};
        const std::int64_t ticks = (c.i(2) * script::Vm::kTicksPerSecond + script::kFixedOne - 1) / script::kFixedOne;
        const std::int64_t col = c.i(3);
        pings_.create_minimap(g->players, sim::Fixed::from_double(p->x), sim::Fixed::from_double(p->y), rt_.vm().now(), ticks, colour_part(col, 42),
                              colour_part(col, 28), colour_part(col, 14));
        return Value{};
    });
    bind_room("UnitAddChargeUsed", [this](NativeCall& c) {
        const std::string want = bare_link(c.s(1));
        if (!unit(c.i(0)) || !cat_ || want.empty()) return Value{};
        if (c.i(2) % script::kFixedOne != 0) note_unsupported("UnitAddChargeUsed " + want + " with a part of a charge");
        const auto fits = [&](const std::string& ability) {
            const data::ChargeSpec s = data::ability_cost_charge(*cat_, ability);
            return s.found && bare_link(s.link.empty() ? ability : s.link) == want;
        };
        std::vector<std::string> own = unit_ability_ids(c.i(0));
        auto it = std::find_if(own.begin(), own.end(), fits);
        if (it == own.end()) {
            own = cat_->ids("CAbil");
            it = std::find_if(own.begin(), own.end(), fits);
        }
        if (it == own.end()) note_unsupported("UnitAddChargeUsed " + c.s(1) + " names no charge");
        else add_charge_used(c.i(0), *it, c.i(2) / script::kFixedOne);
        return Value{};
    });
    bind_room("UnitAbilityShow", [this](NativeCall& c) {
        const std::string ability = c.s(1);
        if (!unit(c.i(0)) || ability.empty()) return Value{};
        if (!c.b(2)) {
            room_.hidden_abilities[c.i(0)].insert(ability);
        } else if (const auto it = room_.hidden_abilities.find(c.i(0)); it != room_.hidden_abilities.end()) {
            it->second.erase(ability);
            if (it->second.empty()) room_.hidden_abilities.erase(it);
        }
        return Value{};
    });
    bind_room("UnitAbilitySpend", [this](NativeCall& c) {
        const auto* a = rt_.vm().as<script::AbilCmdObj>(c.i(1));
        if (a && unit(c.i(0))) spend_ability(c.i(0), a->ability, c.i(2));
        return Value{};
    });
    bind_room("UnitControlGroupAddUnit", [this](NativeCall& c) {
        const std::int64_t player = c.i(0), group = c.i(1);
        if (player >= 0 && player < 16 && group >= 0 && group < 10 && unit(c.i(2))) room_.join_group(std::int32_t(player), std::int32_t(group), c.i(2));
        return Value{};
    });
    bind_room("RegionSetCenter", [this](NativeCall& c) {
        auto* r = rt_.vm().as<RegionObj>(c.i(0));
        const auto* p = rt_.vm().as<script::PointObj>(c.i(1));
        if (!r || !p || r->entire_map) return Value{};
        move_region(r->region, p->x, p->y);
        if (regions_.count(r->region.id)) note_unsupported("RegionSetCenter of placed region " + std::to_string(r->region.id) + " moves one handle");
        return Value{};
    });
    bind_room("PlayerRace", [this](NativeCall& c) {
        const std::int64_t player = c.i(0);
        if (player < 0 || player >= 16) return Value::of_string("");
        const std::string& race = player_race_[std::size_t(player)];
        if (race.empty()) note_unsupported("PlayerRace of player " + std::to_string(player) + " not in the map");
        return Value::of_string(race);
    });
    bind_room("UnitSetProgressComplete", [this](NativeCall& c) {
        static const bool queue_only = std::getenv("OMC_SCRIPT_CREATE_BUILDING_OLD") != nullptr;
        const sim::Unit* u = unit(c.i(0));
        if (u && u->constructing && !queue_only)
            sim::ScriptAccess::set_building_progress(world_, std::uint32_t(c.i(0) - 1), std::int32_t(c.i(2)));
        else if (u && c.i(1) > 0)
            sim::ScriptAccess::set_queue_progress(world_, std::uint32_t(c.i(0) - 1), std::int32_t(c.i(1) - 1), std::int32_t(c.i(2)));
        return Value{};
    });
    bind_room("CameraFollowUnitGroup", [this](NativeCall& c) {
        const std::int64_t player = c.i(0);
        const auto* g = rt_.vm().as<script::UnitGroupObj>(c.i(1));
        if (player < 0 || player >= 16) return Value{};
        if (!c.b(2) || !g) room_.follows.erase(std::int32_t(player));
        else room_.follows[std::int32_t(player)] = GroupFollow{++room_.play_seq, g->units, c.b(3)};
        return Value{};
    });
}

}
