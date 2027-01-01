#include "omc/data/catalog.hpp"

#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

namespace omc::data {

Catalog::UnitStats Catalog::unit_stats(const std::string& unit_id) const {
    UnitStats s;
    s.life_max = scalar_num("CUnit", unit_id, "LifeMax").value_or(0);
    s.life_armor = scalar_num("CUnit", unit_id, "LifeArmor").value_or(0);
    s.shields_max = scalar_num("CUnit", unit_id, "ShieldsMax").value_or(0);
    s.speed = scalar_num("CUnit", unit_id, "Speed").value_or(0);
    s.radius = scalar_num("CUnit", unit_id, "Radius");
    if (!s.radius && find("CUnit", unit_id)) s.radius = 0.5;
    if (s.radius) s.radius = unit_body_radius(unit_id, *s.radius);
    bool primary_weapon = true;
    for (const std::string& wl : array_links("CUnit", unit_id, "WeaponArray"))
        if (!wl.empty()) {
            if (auto d = weapon_damage(wl)) s.weapon_damage.push_back(*d);
            if (primary_weapon) {
                s.weapon_period = scalar_num("CWeapon", wl, "Period").value_or(0);
                s.weapon_range = scalar_num("CWeapon", wl, "Range").value_or(0);
                primary_weapon = false;
            }
        }
    return s;
}

bool Catalog::unit_type_validator_rejects(const std::string& validator_id, const std::string& unit_id) const {
    const Entry* e = find("CValidator", validator_id);
    if (!e || e->tag != "CValidatorUnitType") return false;
    const auto value = scalar("CValidator", validator_id, "Value");
    const auto want = scalar("CValidator", validator_id, "Find");
    const bool find_mode = !want || *want != "0";
    const bool is_type = value && *value == unit_id;
    return is_type != find_mode;
}

bool Catalog::watchtower_same_cliff() const {
    bool on = false;
    for (const core::XmlNode& n : resolved("CAbil", "TowerCapture"))
        if ((n.name == "Flags" || n.name == "FlagArray") && n.attr_or("index", "") == "SameCliffLevel")
            on = n.attr_or("value", "1") != "0";
    return on;
}

double Catalog::detector_range(const std::string& unit_id) const {
    double best = 0;
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        for (const core::XmlNode& n : resolved("CBehavior", beh))
            if (n.name == "Modification")
                if (const std::string* v = n.attr("Detect")) {
                    const double d = std::atof(v->c_str());
                    if (d > best) best = d;
                }
    }
    return best;
}

int Catalog::race_food_ceiling(const std::string& race_id) const {
    if (auto v = scalar("CRace", race_id, "FoodCeiling")) return std::atoi(v->c_str());
    if (auto v = tag_default_scalar("CRace", "FoodCeiling")) return std::atoi(v->c_str());
    return 200;
}

int Catalog::race_starting_resource(const std::string& race_id, const char* resource) const {
    int value = 0;
    for (const core::XmlNode& n : resolved("CRace", race_id))
        if (n.name == "StartingResource" && n.attr_or("index", "") == resource)
            value = std::atoi(n.attr_or("value", "0").c_str());
    return value;
}

static constexpr std::size_t kMaxStartSlots = 256;

std::vector<StartSlot> Catalog::race_start_roster(const std::string& race_id) const {
    std::vector<StartSlot> slots;
    for (const core::XmlNode& n : resolved("CRace", race_id)) {
        if (n.name != "StartingUnitArray") continue;
        const std::string* ix = n.attr("index");
        std::size_t at = ix ? std::size_t(std::atoi(ix->c_str())) : slots.size();
        if (at >= kMaxStartSlots) continue;
        if (slots.size() <= at) slots.resize(at + 1);
        StartSlot& sl = slots[at];
        if (const std::string* u = n.attr("Unit")) sl.unit = *u;
        if (const std::string* c = n.attr("Count")) sl.count = std::atoi(c->c_str());
        std::size_t next = 0;
        for (const core::XmlNode& ch : n.children) {
            if (ch.name == "Flags" && ch.attr_or("index", "") == "ResourceRally")
                sl.resource_rally = ch.attr_or("value", "0") == "1";
            if (ch.name != "Offset") continue;
            const std::string* oi = ch.attr("index");
            const std::size_t k = oi ? std::size_t(std::atoi(oi->c_str())) : next;
            if (k >= kMaxStartSlots) continue;
            next = k + 1;
            const std::string v = ch.attr_or("value", "");
            const std::size_t comma = v.find(',');
            if (comma == std::string::npos) continue;
            if (sl.offsets.size() <= k) sl.offsets.resize(k + 1);
            sl.offsets[k] = {std::atoi(v.substr(0, comma).c_str()), std::atoi(v.substr(comma + 1).c_str())};
        }
    }
    return slots;
}

int Catalog::race_starting_unit_count(const std::string& race_id, const std::string& unit_id) const {
    struct Slot { std::string unit; int count = 1; };
    std::vector<Slot> slots;
    for (const core::XmlNode& n : resolved("CRace", race_id)) {
        if (n.name != "StartingUnitArray") continue;
        const std::string* ix = n.attr("index");
        std::size_t at = slots.size();
        if (ix) at = std::size_t(std::atoi(ix->c_str()));
        if (at >= kMaxStartSlots) continue;
        if (slots.size() <= at) slots.resize(at + 1);
        if (const std::string* u = n.attr("Unit")) slots[at].unit = *u;
        if (const std::string* c = n.attr("Count")) slots[at].count = std::atoi(c->c_str());
    }
    int total = 0;
    for (const Slot& sl : slots)
        if (sl.unit == unit_id) total += sl.count;
    return total;
}

bool Catalog::unit_flag(const std::string& unit_id, const char* name) const {
    bool on = false;
    for (const core::XmlNode& n : resolved("CUnit", unit_id))
        if (n.name == "FlagArray" && n.attr_or("index", "") == name) on = n.attr_or("value", "") == "1";
    return on;
}

std::optional<int> Catalog::resource_ideal_harvesters(const std::string& unit_id) const {
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (!e || e->tag != "CBehaviorResource") continue;
        if (auto a2 = scalar_num("CBehavior", beh, "IdealHarvesterCount")) return int(*a2);
        return std::nullopt;
    }
    return std::nullopt;
}

std::optional<double> Catalog::resource_return_delay(const std::string& unit_id) const {
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (!e || e->tag != "CBehaviorResource") continue;
        if (auto d = scalar_num("CBehavior", beh, "ReturnDelay")) return *d;
        return std::nullopt;
    }
    return std::nullopt;
}

int Catalog::resource_harvest_amount(const std::string& unit_id) const {
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (!e || e->tag != "CBehaviorResource") continue;
        if (auto a = scalar_num("CBehavior", beh, "HarvestAmount")) return int(*a);
        return 5;
    }
    return 0;
}

std::optional<double> Catalog::resource_harvest_time(const std::string& unit_id) const {
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (!e || e->tag != "CBehaviorResource") continue;
        return scalar_num("CBehavior", beh, "HarvestTime");
    }
    return std::nullopt;
}

int Catalog::resource_content(const std::string& unit_id) const {
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (!e || e->tag != "CBehaviorResource") continue;
        if (auto a = scalar_num("CBehavior", beh, "Contents")) return int(*a);
        return 0;
    }
    return 0;
}

std::string Catalog::resource_carry_behavior(const std::string& unit_id) const {
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (!e || e->tag != "CBehaviorResource") continue;
        std::string carry = scalar("CBehavior", beh, "CarryResourceBehavior").value_or("");
        if (carry.empty()) carry = tag_default_scalar(e->tag, "CarryResourceBehavior").value_or("");
        for (std::size_t at = carry.find("##id##"); at != std::string::npos; at = carry.find("##id##", at + beh.size()))
            carry.replace(at, 6, beh);
        return carry;
    }
    return {};
}

std::string Catalog::resource_exhausted_alert(const std::string& unit_id) const {
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (!e || e->tag != "CBehaviorResource") continue;
        if (auto a = scalar("CBehavior", beh, "ExhaustedAlert"); a && !a->empty()) return *a;
        return {};
    }
    return {};
}

std::string Catalog::transport_ability(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* e = find("CAbil", ab);
        if (e && e->tag == "CAbilTransport") return ab;
    }
    return {};
}

LoadRule Catalog::transport_load_rule(const std::string& unit_id) const {
    LoadRule r;
    const std::string ab = transport_ability(unit_id);
    if (ab.empty()) return r;
    std::vector<std::string> todo = array_links("CAbil", ab, "LoadValidatorArray");
    for (std::size_t i = 0; i < todo.size(); ++i) {
        const std::string& vid = todo[i];
        if (vid.empty()) continue;
        const Entry* v = find("CValidator", vid);
        if (!v) { ++r.unknown; continue; }
        if (v->tag == "CValidatorCombine") {
            for (const std::string& m : array_links("CValidator", vid, "CombineArray"))
                if (!m.empty()) todo.push_back(m);
            continue;
        }
        if (v->tag == "CValidatorUnitType") {
            const auto val = scalar("CValidator", vid, "Value");
            if (!val || val->empty()) { ++r.unknown; continue; }
            const auto find_s = scalar("CValidator", vid, "Find");
            const bool want = !find_s || find_s->empty() || *find_s != "0";
            (want ? r.require_types : r.exclude_types).push_back(*val);
            continue;
        }
        if (v->tag == "CValidatorUnitCompareField") {
            const auto fld = scalar("CValidator", vid, "Field");
            const auto val = scalar("CValidator", vid, "Value");
            if (fld && val && *fld == "Race") {
                r.require_race = *val == "Terr" ? 0 : *val == "Prot" ? 1 : *val == "Zerg" ? 2 : -1;
                if (r.require_race < 0) ++r.unknown;
            } else {
                ++r.unknown;
            }
            continue;
        }
        if (v->tag == "CValidatorUnitCompareBehaviorCount") {
            const auto beh = scalar("CValidator", vid, "Behavior");
            const auto cmp = scalar("CValidator", vid, "Compare");
            if (beh && !beh->empty() && (!cmp || cmp->empty())) r.block_behaviors.push_back(*beh);
            else ++r.unknown;
            continue;
        }
        ++r.unknown;
    }
    return r;
}

bool Catalog::transport_flag(const std::string& unit_id, const char* name) const {
    const std::string ab = transport_ability(unit_id);
    if (ab.empty()) return false;
    bool on = false;
    for (const core::XmlNode& n : resolved("CAbil", ab))
        if (n.name == "Flags" && n.attr_or("index", "") == name)
            on = n.attr_or("value", "1") != "0";
    return on;
}

bool unload_card_old() {
    static const bool old = std::getenv("OMC_UNLOAD_CARD_OLD") != nullptr;
    return old;
}

bool Catalog::transport_unload_targeted(const std::string& unit_id) const {
    const std::string ab = transport_ability(unit_id);
    if (ab.empty()) return false;
    bool at_hidden = false, all_hidden = false;
    for (const core::XmlNode& n : resolved("CAbil", ab)) {
        if (n.name != "CmdButtonArray") continue;
        const std::string idx = n.attr_or("index", "");
        for (const core::XmlNode& c : n.children) {
            if (c.name != "Flags" || c.attr_or("index", "") != "Hidden") continue;
            const bool h = c.attr_or("value", "1") != "0";
            if (idx == "UnloadAt") at_hidden = h;
            else if (idx == "UnloadAll") all_hidden = h;
        }
    }
    if (at_hidden || all_hidden || unload_card_old()) return !at_hidden && all_hidden;
    bool at_shown = false, all_shown = false;
    for (const AbilityCardButton& b : unit_ability_card_buttons(unit_id)) {
        if (b.ability != ab) continue;
        at_shown = at_shown || b.command == "UnloadAt";
        all_shown = all_shown || b.command == "UnloadAll";
    }
    return at_shown && !all_shown;
}

double Catalog::transport_field(const std::string& unit_id, const char* field) const {
    const std::string ab = transport_ability(unit_id);
    if (ab.empty()) return 0.0;
    return scalar_num("CAbil", ab, field).value_or(0.0);
}

double Catalog::transport_load_range(const std::string& unit_id) const {
    const std::string ab = transport_ability(unit_id);
    if (ab.empty()) return 0.0;
    if (auto v = scalar_num("CAbil", ab, "Range")) return *v;
    if (auto d = tag_default_scalar("CAbilTransport", "Range"); d && !d->empty())
        return std::strtod(d->c_str(), nullptr);
    return 0.0;
}

int Catalog::transport_capacity(const std::string& unit_id, const char* limit) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* e = find("CAbil", ab);
        if (!e || e->tag != "CAbilTransport") continue;
        if (auto s = scalar_num("CAbil", ab, limit)) return int(*s);
        return 0;
    }
    return 0;
}

int Catalog::unit_fog_visibility(const std::string& unit_id) const {
    auto v = scalar("CUnit", unit_id, "FogVisibility");
    if (!v || v->empty()) return 0;
    if (*v == "Snapshot") return 1;
    if (*v == "Dimmed") return 2;
    return 0;
}

bool Catalog::unit_commandable(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* e = find("CAbil", ab);
        if (!e) continue;
        if (e->tag == "CAbilMove" || e->tag == "CAbilAttack" || e->tag == "CAbilStop")
            return true;
    }
    return false;
}

bool Catalog::radar_disabled_while_constructing(const std::string& unit_id) const {
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        bool grants_radar = false, disabled = false;
        for (const core::XmlNode& n : resolved("CBehavior", beh)) {
            if (n.name == "Modification" && n.attr("Radar")) grants_radar = true;
            if (n.name == "BuffFlags" &&
                n.attr_or("index", "") == "DisableWhileUnderConstruction" &&
                n.attr_or("value", "0") != "0")
                disabled = true;
        }
        if (grants_radar && disabled) return true;
    }
    return false;
}

double Catalog::radar_range(const std::string& unit_id) const {
    double best = 0;
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        for (const core::XmlNode& n : resolved("CBehavior", beh))
            if (n.name == "Modification")
                if (const std::string* v = n.attr("Radar")) {
                    const double d = std::atof(v->c_str());
                    if (d > best) best = d;
                }
    }
    return best;
}

int Catalog::unit_race_index(const std::string& unit_id) const {
    const auto r = scalar("CUnit", unit_id, "Race");
    if (!r) return -1;
    if (*r == "Prot") return 1;
    if (*r == "Zerg") return 2;
    if (*r == "Terr" || *r == "Neut") return 0;
    return -1;
}

HarvestSpec Catalog::harvest_spec(const std::string& unit_id, const std::string& resource) const {
    HarvestSpec out;
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        const Entry* e = ab.empty() ? nullptr : find("CAbil", ab);
        if (!e || e->tag != "CAbilHarvest") continue;
        out.found = true;
        for (const core::XmlNode& n : resolved("CAbil", ab)) {
            if (n.attr_or("index", "") != resource) continue;
            const std::string* v = n.attr("value");
            if (!v) continue;
            if (n.name == "ResourceAmountRequest") out.amount_request = std::atoi(v->c_str());
            else if (n.name == "ResourceTimeMultiplier") out.time_mult = std::strtod(v->c_str(), nullptr);
        }
        break;
    }
    return out;
}

}
