#include "omc/core/env_once.hpp"
#include "omc/data/catalog.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace omc::data {

using core::XmlNode;

std::optional<Catalog::BehaviorBuff> Catalog::behavior_buff(const std::string& behavior_id) const {
    const Entry* e = find("CBehavior", behavior_id);
    if (!e || e->tag.rfind("CBehaviorBuff", 0) != 0) return std::nullopt;
    BehaviorBuff bb;
    bool any = false;
    if (auto d = scalar_num("CBehavior", behavior_id, "Duration")) { bb.duration = *d; bb.duration_authored = true; any = true; }
    if (auto ms = scalar_num("CBehavior", behavior_id, "MaxStackCount")) bb.max_stack = int(*ms);
    if (auto mc = scalar_num("CBehavior", behavior_id, "MaxStackCountPerCaster")) bb.max_stack_caster = int(*mc);
    for (const core::XmlNode& n : resolved("CBehavior", behavior_id))
        if (n.name == "BuffFlags" && n.attr_or("index", "") == "RefreshStack") bb.refresh_stack = n.attr_or("value", "0") != "0";
    if (auto p =scalar_num("CBehavior", behavior_id, "Period")) bb.dmg_period = *p;
    static const bool kBlindBuffOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    static const bool kZonesOld = std::getenv("OMC_ZONES_OLD") != nullptr;
    auto own_id = [&](std::string v) {
        if (kZonesOld) return v;
        for (std::size_t at = v.find("##id##"); at != std::string::npos; at = v.find("##id##", at + behavior_id.size()))
            v.replace(at, 6, behavior_id);
        return v;
    };
    if (auto pe = scalar("CBehavior", behavior_id, "PeriodicEffect"); pe && !pe->empty()) {
        *pe = own_id(*pe);
        if (auto d = effect_damage_f(*pe)) { bb.dmg_per_tick = *d; any = true; }
        if (!kBlindBuffOld && bb.dmg_period > 0.0) any = true;
    }
    bb.initial_effect = own_id(scalar("CBehavior", behavior_id, "InitialEffect").value_or(""));
    bb.periodic_effect = own_id(scalar("CBehavior", behavior_id, "PeriodicEffect").value_or(""));
    bb.expire_effect = own_id(scalar("CBehavior", behavior_id, "ExpireEffect").value_or(""));
    bb.final_effect = own_id(scalar("CBehavior", behavior_id, "FinalEffect").value_or(""));
    for (const core::XmlNode& n : resolved("CBehavior", behavior_id)) {
        if (n.name != "Modification") continue;
        any = true;
        if (const std::string* v = n.attr("MoveSpeedMultiplier"); v && !v->empty())
            bb.move_speed_mult = std::strtod(v->c_str(), nullptr);
        if (const std::string* v = n.attr("DecelerationMultiplier"); v && !v->empty())
            bb.decel_mult *= std::strtod(v->c_str(), nullptr);
        for (const core::XmlNode& g : n.children)
            if (g.name == "DecelerationMultiplier")
                if (const std::string v2 = g.attr_or("value", ""); !v2.empty())
                    bb.decel_mult *= std::strtod(v2.c_str(), nullptr);
        if (const std::string* v = n.attr("AccelerationMultiplier"); v && !v->empty())
            bb.accel_mult *= std::strtod(v->c_str(), nullptr);
        for (const core::XmlNode& g : n.children) {
            if (g.name == "AccelerationMultiplier")
                if (const std::string v2 = g.attr_or("value", ""); !v2.empty())
                    bb.accel_mult *= std::strtod(v2.c_str(), nullptr);
            if (g.name == "DamageDealtAttributeScaled") {
                const std::string idx = g.attr_or("index", "");
                const std::string v2 = g.attr_or("value", "");
                if (idx.empty() || v2.empty()) continue;
                const double amt = std::strtod(v2.c_str(), nullptr);
                bool put = false;
                for (auto& [a, x] : bb.damage_attr_bonus)
                    if (a == idx) { x = amt; put = true; }
                if (!put) bb.damage_attr_bonus.emplace_back(idx, amt);
            }
        }
        if (const std::string* v = n.attr("MoveSpeedMaximum"); v && !v->empty())
            bb.move_speed_max = std::strtod(v->c_str(), nullptr);
        if (!std::getenv("OMC_SPEED_BONUS_OLD")) {
            static const bool kBonusSumOld = std::getenv("OMC_BONUS_OVERRIDE_OLD") != nullptr;
            auto put = [&](double& field, const std::string& text) {
                const double v = std::strtod(text.c_str(), nullptr);
                if (kBonusSumOld) field += v;
                else field = v;
            };
            if (const std::string* v = n.attr("MoveSpeedBonus"); v && !v->empty()) put(bb.move_speed_bonus, *v);
            if (const std::string* v = n.attr("AccelerationBonus"); v && !v->empty()) put(bb.accel_bonus, *v);
            if (const std::string* v = n.attr("DecelerationBonus"); v && !v->empty()) put(bb.decel_bonus, *v);
            for (const core::XmlNode& g : n.children) {
                const std::string v2 = g.attr_or("value", "");
                if (v2.empty()) continue;
                if (g.name == "MoveSpeedBonus") put(bb.move_speed_bonus, v2);
                if (g.name == "AccelerationBonus") put(bb.accel_bonus, v2);
                if (g.name == "DecelerationBonus") put(bb.decel_bonus, v2);
            }
        }
        for (const core::XmlNode& g : n.children)
            if (g.name == "MoveSpeedMaximum")
                if (const std::string v2 = g.attr_or("value", ""); !v2.empty())
                    bb.move_speed_max = std::strtod(v2.c_str(), nullptr);
        static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
        if (const std::string* v = n.attr("WeaponRange"); v && !v->empty()) {
            if (kBlindOld) bb.weapon_range_bonus += std::strtod(v->c_str(), nullptr);
            else bb.weapon_range_bonus = std::strtod(v->c_str(), nullptr);
        }
        if (const std::string* v = n.attr("WeaponScanBonus"); v && !v->empty())
            bb.weapon_scan_bonus = std::strtod(v->c_str(), nullptr);
        if (const std::string* v = n.attr("RangedWeaponRange"); v && !v->empty())
            bb.ranged_weapon_range_bonus = std::strtod(v->c_str(), nullptr);
        if (const std::string* v = n.attr("DetectArc"); v && !v->empty() && std::strtod(v->c_str(), nullptr) == 0.0)
            bb.no_detect = true;
        for (const core::XmlNode& g : n.children)
            if (g.name == "WeaponRange")
                if (const std::string v2 = g.attr_or("value", ""); !v2.empty())
                    bb.weapon_range_bonus += std::strtod(v2.c_str(), nullptr);
        if (const std::string* v = n.attr("AttackSpeedMultiplier"); v && !v->empty())
            bb.attack_speed_mult = std::strtod(v->c_str(), nullptr);
        if (const std::string* v = n.attr("Food"); v && !v->empty()) bb.food = std::strtod(v->c_str(), nullptr);
        for (const core::XmlNode& g : n.children) {
            const std::string v2 = g.attr_or("value", "");
            if (v2.empty()) continue;
            if (g.name == "Food") bb.food = std::strtod(v2.c_str(), nullptr);
            else if (g.name == "VitalMaxArray" && g.attr_or("index", "") == "Life")
                bb.life_max_bonus = std::strtod(v2.c_str(), nullptr);
        }
        if (const std::string* v = n.attr("LifeArmorBonus"); v && !v->empty())
            bb.life_armor_bonus = std::strtod(v->c_str(), nullptr);
        if (const std::string* v = n.attr("ShieldArmorBonus"); v && !v->empty())
            bb.shield_armor_bonus = std::strtod(v->c_str(), nullptr);
        for (const core::XmlNode& g : n.children) {
            const std::string* v = g.attr("value");
            if (!v || v->empty()) continue;
            if (g.name == "LifeArmorBonus") bb.life_armor_bonus = std::strtod(v->c_str(), nullptr);
            if (g.name == "ShieldArmorBonus") bb.shield_armor_bonus = std::strtod(v->c_str(), nullptr);
        }
        for (const core::XmlNode& g : n.children)
            if (g.name == "RateMultiplierArray")
                if (const std::string* v = g.attr("value"); v && !v->empty()) {
                    const double r = std::strtod(v->c_str(), nullptr);
                    if (r > bb.rate_mult) bb.rate_mult = r;
                }
        for (const core::XmlNode& g : n.children)
            if (g.name == "StateFlags") {
                const std::string idx = g.attr_or("index", "");
                if (idx == "CanAttack" && g.attr_or("value", "") == "0") bb.root = false;
                const bool on = g.attr_or("value", "") == "1";
                if (idx == "Stun" && on) bb.stun = true;
                if (idx == "SuppressAttack" && on) bb.suppress_attack = true;
                if (idx == "Invulnerable" && on) bb.invulnerable = true;
                if (idx == "Uncommandable" && on) bb.uncommandable = true;
                if (idx == "Untargetable" && on) bb.untargetable = true;
                if (idx == "SuppressCloak" && on) bb.suppress_cloak = true;
                if (idx == "Cloak" && on) bb.cloak = true;
                if (idx == "SuppressCollision" && on) bb.suppress_collision = true;
                if (idx == "SuppressPassenger" && on) bb.suppress_passenger = true;
                if (idx == "Benign" && on) bb.benign = true;
                if (idx == "Summoned" && on) bb.summoned = true;
                if (idx == "Passive" && on) bb.passive = true;
                if (idx == "Stasis" && on) bb.stasis = true;
                if (idx == "SuppressLifeRegen" && on) bb.no_life_regen = true;
                if (idx == "SuppressShieldsRegen" && on) bb.no_shield_regen = true;
                if (idx == "SuppressEnergyRegen" && on) bb.no_energy_regen = true;
                if (idx == "NoDraw" && on && !std::getenv("OMC_NODRAW_OLD")) { bb.no_draw = true; any = true; }
            }
        for (const core::XmlNode& g : n.children)
            if (g.name == "ModifyFlags" && g.attr_or("value", "") == "1") {
                const std::string idx = g.attr_or("index", "");
                if (idx == "DisableAbils") { bb.disable_abils = true; any = true; }
                if (idx == "SuppressMoving") { bb.root = true; any = true; }
                if (idx == "Reveal" && !std::getenv("OMC_SCAN_VISION_OLD")) { bb.reveal = true; any = true; }
            }
        for (const core::XmlNode& g : n.children)
            if (g.name == "AbilClassDisableArray" && g.attr_or("value", "") == "1") {
                const std::string idx = g.attr_or("index", "");
                if (idx == "CAbilAttack") bb.suppress_attack = true;
                if (idx == "CAbilMove") bb.root = true;
                if (idx == "CAbilTrain" || idx == "CAbilQueue" || idx == "CAbilWarpTrain") bb.disable_production = true;
                if (idx == "CAbilResearch" && !std::getenv("OMC_CONTAMINATE_RESEARCH_OLD")) bb.disable_research = true;
                if (idx == "CAbilMorph" || idx == "CAbilMorphPlacement") bb.disable_morph = true;
                if (idx == "CAbilTransport") bb.disable_transport = true;
            } else if (g.name == "BehaviorLinkDisableArray" && g.attr_or("value", "") == "SpawnLarva") {
                bb.disable_spawner = true;
            } else if (g.name == "WeaponDisableArray") {
                const std::string v = g.attr_or("value", "");
                if (!v.empty()) bb.disabled_weapons.push_back(v);
            } else if (g.name == "AbilLinkDisableArray") {
                const std::string v = g.attr_or("value", "");
                if (!v.empty()) bb.disabled_abils.push_back(v);
            }
    }
    if (bb.move_speed_mult == 0.0) bb.root = true;
    for (const core::XmlNode& n : resolved("CBehavior", behavior_id)) {
        if (n.name != "Player") continue;
        const std::string* v = n.attr("Value");
        if (!v) v = n.attr("value");
        if (v && *v == "Caster") { bb.control_transfer = true; any = true; }
    }
    return any ? std::optional<BehaviorBuff>(bb) : std::nullopt;
}

Catalog::DamageResponse Catalog::behavior_damage_response(const std::string& behavior_id) const {
    DamageResponse r;
    const Entry* e = find("CBehavior", behavior_id);
    if (!e) return r;
    auto field = [](const core::XmlNode& dr, const char* name) -> std::optional<double> {
        if (const std::string* v = dr.attr(name); v && !v->empty())
            return std::strtod(v->c_str(), nullptr);
        for (const core::XmlNode& c : dr.children)
            if (c.name == name)
                if (const std::string* v = c.attr("value"); v && !v->empty())
                    return std::strtod(v->c_str(), nullptr);
        return std::nullopt;
    };
    for (const core::XmlNode& n : resolved("CBehavior", behavior_id)) {
        if (n.name != "DamageResponse") continue;
        r.present = true;
        if (auto v = field(n, "ModifyFraction")) r.fraction = *v;
        if (auto v = field(n, "Chance")) r.chance = *v;
        if (auto v = field(n, "ModifyLimit")) r.modify_limit = *v;
        if (auto v = field(n, "ClampMaximum")) r.clamp_max = *v;
        if (auto v = field(n, "ClampMinimum")) r.clamp_min = *v;
        if (auto v = field(n, "Minimum")) r.minimum = *v;
        if (auto v = field(n, "ModifyMinimumDamage")) {
            static const bool kOld = std::getenv("OMC_RESP_MINIMUM_OLD") != nullptr;
            if (kOld) r.minimum = *v;
            else r.modify_minimum_damage = *v != 0.0;
        }
        if (auto v = field(n, "ModifyAmount")) r.modify_amount = *v;
        if (const std::string* h = n.attr("Handled"); h && !h->empty()) r.handled = *h;
        if (auto v = field(n, "Fatal")) r.fatal = *v != 0.0;
        for (const core::XmlNode& cost : n.children) {
            if (cost.name != "Cost") continue;
            for (const core::XmlNode& cd : cost.children) {
                if (cd.name != "Cooldown") continue;
                if (auto v = field(cd, "TimeUse")) r.cooldown = *v;
            }
        }
        for (const core::XmlNode& k : n.children) {
            if (k.name == "Handled" && !k.attr_or("value", "").empty()) r.handled = k.attr_or("value", "");
            if (k.name == "Kind" && k.attr_or("index", "") == "Spell" && k.attr_or("value", "") == "0")
                r.excludes_spell = true;
            if (k.name != "Kind") continue;
            const std::string idx = k.attr_or("index", "");
            const std::uint8_t bit = idx == "Spell" ? 1 : idx == "Melee" ? 2 : idx == "Ranged" ? 4 : idx == "Splash" ? 8 : 0;
            if (bit) { if (k.attr_or("value", "1") == "0") r.kinds &= std::uint8_t(~bit); else r.kinds |= bit; }
        }
    }
    return r;
}

Catalog::DeathResponse Catalog::behavior_death_response(const std::string& behavior_id) const {
    DeathResponse r;
    if (!find("CBehavior", behavior_id)) return r;
    std::vector<std::pair<std::string, bool>> types;
    auto read_type = [&](const core::XmlNode& c) {
        if (c.name != "Type") return;
        const std::string idx = c.attr_or("index", "");
        if (idx.empty()) return;
        const bool on = c.attr_or("value", "1") != "0";
        for (auto& t : types)
            if (t.first == idx) { t.second = on; return; }
        types.emplace_back(idx, on);
    };
    for (const core::XmlNode& n : singleton_fields(family_of("SDeathResponse"))) read_type(n);
    auto take = [&](const core::XmlNode& dr) {
        r.present = true;
        if (const std::string* e = dr.attr("Effect"); e && !e->empty()) r.effect = *e;
        if (const std::string* c = dr.attr("Chance"); c && !c->empty()) r.chance = std::strtod(c->c_str(), nullptr);
        for (const core::XmlNode& c : dr.children) {
            if (c.name == "Effect")
                if (const std::string* v = c.attr("value"); v && !v->empty()) r.effect = *v;
            if (c.name == "Chance")
                if (const std::string* v = c.attr("value"); v && !v->empty()) r.chance = std::strtod(v->c_str(), nullptr);
            read_type(c);
        }
    };
    for (const core::XmlNode& n : resolved("CBehavior", behavior_id)) {
        if (n.name == "DeathResponse") take(n);
        if (n.name == "Modification")
            for (const core::XmlNode& m : n.children)
                if (m.name == "DeathResponse") take(m);
    }
    for (const auto& t : types)
        if (!t.second) r.off_types.push_back(t.first);
    return r;
}

bool Catalog::behavior_buff_flag(const std::string& behavior_id, const std::string& flag) const {
    bool on = false;
    for (const core::XmlNode& n : resolved("CBehavior", behavior_id))
        if (n.name == "BuffFlags" && n.attr_or("index", "") == flag) on = n.attr_or("value", "1") != "0";
    return on;
}

bool Catalog::behavior_no_damage_dealt(const std::string& behavior_id) const {
    bool saw = false;
    for (const core::XmlNode& n : resolved("CBehavior", behavior_id)) {
        if (n.name != "Modification") continue;
        for (const core::XmlNode& m : n.children) {
            if (m.name != "DamageDealtMaximum") continue;
            saw = true;
            if (m.attr_or("value", "0") != "0") return false;
        }
    }
    return saw;
}

std::optional<Catalog::SpawnBehavior> Catalog::spawn_behavior(const std::string& behavior_id) const {
    const Entry* e = find("CBehavior", behavior_id);
    if (!e || e->tag != "CBehaviorSpawn") return std::nullopt;
    SpawnBehavior sb;
    bool any = false;
    int autopos = 0;
    for (const XmlNode& info : resolved("CBehavior", behavior_id)) {
        if (info.name != "InfoArray") continue;
        const std::string* idxa = info.attr("index");
        const int slot = idxa ? std::atoi(idxa->c_str()) : autopos++;
        auto field = [&](const char* key) -> const std::string* {
            if (const std::string* a = info.attr(key)) return a;
            for (const XmlNode& c : info.children)
                if (c.name == key) if (const std::string* v = c.attr("value")) return v;
            return nullptr;
        };
        if (slot == 1) {
            if (const std::string* d = field("Delay"); d && field("Effect")) sb.release_period = std::atof(d->c_str());
            continue;
        }
        if (slot != 0) continue;
        if (const std::string* u = field("Unit"); u && !u->empty()) { sb.unit = *u; any = true; }
        if (const std::string* m = field("MaxCount")) { sb.max_count = std::atoi(m->c_str()); any = true; }
        if (const std::string* d = field("Delay")) { sb.period = std::atof(d->c_str()); any = true; }
    }
    if (!any || sb.unit.empty()) return std::nullopt;
    if (auto lim = scalar_num("CBehavior", behavior_id, "Limit")) sb.hard_cap = int(*lim);
    {
        auto parse_xy = [](const std::string& v, std::pair<double, double>& out) {
            const std::size_t c = v.find(',');
            if (c == std::string::npos) return false;
            out.first = std::atof(v.substr(0, c).c_str());
            out.second = std::atof(v.substr(c + 1).c_str());
            return true;
        };
        int seq = 0;
        for (const XmlNode& n : resolved("CBehavior", behavior_id)) {
            const std::string* v = n.attr("value");
            if (!v || v->empty()) continue;
            if (n.name == "Center") {
                parse_xy(*v, sb.center);
            } else if (n.name == "Offset") {
                const std::string* idxa = n.attr("index");
                const int slot = idxa ? std::atoi(idxa->c_str()) : seq++;
                if (slot < 0 || slot > 4095) continue;
                if (int(sb.offsets.size()) <= slot) sb.offsets.resize(std::size_t(slot) + 1);
                parse_xy(*v, sb.offsets[std::size_t(slot)]);
            }
        }
    }
    return sb;
}

std::optional<SpawnBehavior> Catalog::unit_spawn_behavior(const std::string& unit_id) const {
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (!e || e->tag != "CBehaviorSpawn") continue;
        if (auto sb = spawn_behavior(beh)) return sb;
    }
    return std::nullopt;
}

bool Catalog::behavior_has_state(const std::string& beh, const char* name) const {
    for (const core::XmlNode& m : resolved("CBehavior", beh)) {
        if (m.name != "Modification") continue;
        for (const core::XmlNode& s : m.children)
            if (s.name == "StateFlags" && s.attr_or("index", "") == name &&
                s.attr_or("value", "0") != "0")
                return true;
    }
    return false;
}

bool Catalog::behavior_raises_air(const std::string& beh) const {
    for (const core::XmlNode& m : resolved("CBehavior", beh)) {
        if (m.name != "Modification") continue;
        for (const core::XmlNode& s : m.children)
            if (s.name == "PlaneDelta" && s.attr_or("index", "") == "Air" &&
                s.attr_or("value", "0") != "0")
                return true;
    }
    return false;
}

bool Catalog::behavior_is_permanent(const std::string& beh_id) const {
    for (const core::XmlNode& n : resolved("CBehavior", beh_id))
        if (n.name == "BehaviorFlags" && n.attr_or("index", "") == "Permanent")
            return n.attr_or("value", "") == "1";
    return false;
}

std::string Catalog::warpable_power_behavior(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* e = find("CAbil", ab);
        if (!e || e->tag != "CAbilWarpable") continue;
        if (auto pu = scalar("CAbil", ab, "PowerUserBehavior")) return *pu;
    }
    return {};
}

std::string Catalog::power_link(const std::string& beh) const {
    const auto v = scalar("CBehavior", beh, "PowerLink");
    if (!v || v->empty() || v->find("##") != std::string::npos) return beh;
    return *v;
}

int Catalog::power_source_level(const std::string& beh) const {
    const auto v = scalar_num("CBehavior", beh, "PowerLevel");
    return v && *v >= 1 ? int(*v) : 1;
}

bool Catalog::power_field_link(const std::string& link) const {
    if (!power_field_links_built_) {
        for (const std::string& id : ids("CBehavior")) {
            const Entry* e = find("CBehavior", id);
            if (!e || e->tag != "CBehaviorPowerUser") continue;
            const auto lvl = scalar_num("CBehavior", id, "PlacementMinPowerLevel");
            if (lvl && *lvl > 0) power_field_links_.insert(power_link(id));
        }
        power_field_links_built_ = true;
    }
    return power_field_links_.count(link) != 0;
}

Catalog::UnitPower Catalog::unit_power(const std::string& unit_id) const {
    UnitPower out;
    std::vector<std::string> field_sources;
    std::unordered_set<std::string> base_off, boost_on, boost_off;
    int boost_min = 0;
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (!e) continue;
        if (e->tag == "CBehaviorPowerSource") {
            if (power_field_link(power_link(beh))) {
                field_sources.push_back(beh);
                if (auto r = scalar_num("CBehavior", beh, "Radius"); r && *r > out.radius) out.radius = *r;
            } else if (!scalar("CBehavior", beh, "Requirements")) {
                if (auto r = scalar_num("CBehavior", beh, "Radius"); r && *r > out.enabler_radius)
                    out.enabler_radius = *r;
                out.enabler_level = std::max(out.enabler_level, power_source_level(beh));
            }
            continue;
        }
        if (e->tag != "CBehaviorPowerUser" || power_field_link(power_link(beh))) continue;
        for (const XmlNode& st : resolved("CBehavior", beh)) {
            if (st.name != "PowerStageArray") continue;
            const int min_level = std::atoi(st.attr_or("MinPowerLevel", "0").c_str());
            for (const XmlNode& m : st.children) {
                if (m.name != "Modification") continue;
                for (const XmlNode& f : m.children) {
                    const std::string v = f.attr_or("value", "");
                    if (v.empty()) continue;
                    const bool on = f.name == "BehaviorLinkEnableArray";
                    if (!on && f.name != "BehaviorLinkDisableArray") continue;
                    if (min_level <= 0) {
                        if (!on) base_off.insert(v);
                    } else {
                        (on ? boost_on : boost_off).insert(v);
                        boost_min = boost_min == 0 ? min_level : std::min(boost_min, min_level);
                    }
                }
            }
        }
    }
    for (const std::string& s : field_sources) {
        if (!base_off.count(s)) out.level = std::max(out.level, power_source_level(s));
        const bool boosted_on = boost_on.count(s) || (!base_off.count(s) && !boost_off.count(s));
        if (boosted_on) out.boosted_level = std::max(out.boosted_level, power_source_level(s));
    }
    if (out.radius > 0 && out.level == 0 && out.boosted_level == 0) out.level = 1;
    if (boost_min > 0 && out.boosted_level > out.level) out.boost_min_level = boost_min;
    else out.boosted_level = out.level;
    return out;
}

bool Catalog::power_source_reaches_higher(const std::string& unit_id) const {
    bool reaches = true;
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (!e || e->tag != "CBehaviorPowerSource") continue;
        if (!power_field_link(power_link(beh))) continue;
        for (const core::XmlNode& n : resolved("CBehavior", beh))
            if (n.name == "CliffLevelFlags" && n.attr_or("index", "") == "Higher")
                reaches = n.attr_or("value", "1") != "0";
    }
    return reaches;
}

std::vector<std::string> Catalog::unpowered_enabled_abilities(const std::string& unit_id) const {
    std::vector<std::string> out;
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (!e || e->tag != "CBehaviorPowerUser") continue;
        for (const core::XmlNode& n : resolved("CBehavior", beh)) {
            if (n.name != "PowerStageArray") continue;
            if (n.attr("MinPowerLevel")) continue;
            for (const core::XmlNode& m : n.children) {
                if (m.name != "Modification") continue;
                for (const core::XmlNode& f : m.children)
                    if (f.name == "AbilLinkEnableArray")
                        if (const std::string* v = f.attr("value"))
                            if (!v->empty() &&
                                std::find(out.begin(), out.end(), *v) == out.end())
                                out.push_back(*v);
            }
        }
    }
    return out;
}

bool Catalog::disables_abils_unpowered(const std::string& unit_id) const {
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (!e || e->tag != "CBehaviorPowerUser") continue;
        for (const core::XmlNode& n : resolved("CBehavior", beh)) {
            if (n.name != "PowerStageArray" || n.attr("MinPowerLevel")) continue;
            for (const core::XmlNode& m : n.children) {
                if (m.name != "Modification") continue;
                for (const core::XmlNode& f : m.children)
                    if (f.name == "ModifyFlags" && f.attr_or("index", "") == "DisableAbils" &&
                        f.attr_or("value", "") == "1")
                        return true;
            }
        }
    }
    return false;
}

ShieldRegen Catalog::shield_regen(const std::string& unit_id) const {
    ShieldRegen s;
    s.rate = scalar_num("CUnit", unit_id, "ShieldRegenRate").value_or(0.0);
    s.delay = scalar_num("CUnit", unit_id, "ShieldRegenDelay").value_or(0.0);
    return s;
}

std::string Catalog::behavior_weapon_enable(const std::string& behavior_id) const {
    for (const core::XmlNode& n : resolved("CBehavior", behavior_id)) {
        if (n.name != "Modification") continue;
        for (const core::XmlNode& v : n.children)
            if (v.name == "WeaponEnableArray")
                if (const std::string* val = v.attr("value"); val && !val->empty()) return *val;
    }
    return {};
}

const std::vector<Catalog::WeaponSwitch>& Catalog::weapon_switches(const std::string& unit_id) const {
    static const bool old = std::getenv("OMC_WEAPON_SWITCH_READ_OLD") != nullptr;
    const auto [at, fresh] = weapon_switches_.try_emplace(unit_id);
    if (fresh || old || field_read_log_ || field_touch_log_) at->second = read_weapon_switches(unit_id);
    return at->second;
}

std::vector<Catalog::WeaponSwitch> Catalog::read_weapon_switches(const std::string& unit_id) const {
    std::vector<WeaponSwitch> out;
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty() || !find("CBehavior", beh)) continue;
        WeaponSwitch s;
        s.behavior = beh;
        for (const core::XmlNode& n : resolved("CBehavior", beh)) {
            if (n.name != "Modification") continue;
            for (const core::XmlNode& v : n.children) {
                const std::string w = v.attr_or("value", "");
                if (w.empty()) continue;
                if (v.name == "WeaponEnableArray") s.enable.push_back(w);
                else if (v.name == "WeaponDisableArray") s.disable.push_back(w);
            }
        }
        if (s.enable.empty() && s.disable.empty()) continue;
        s.requirement = scalar("CBehavior", beh, "Requirements").value_or("");
        s.conditional = !array_links("CBehavior", beh, "DisableValidatorArray").empty() ||
                        !array_links("CBehavior", beh, "RemoveValidatorArray").empty() ||
                        scalar_num("CBehavior", beh, "Duration").value_or(0.0) > 0.0;
        if (s.conditional && s.requirement.empty() && OMC_ENV_ONCE("OMC_WEAPON_SWITCH_LIVE_OLD")) continue;
        out.push_back(std::move(s));
    }
    return out;
}

}
