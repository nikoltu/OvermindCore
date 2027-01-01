#include "catalog_walk.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "omc/core/env_once.hpp"

namespace omc::data {

using core::XmlNode;

std::optional<int> Catalog::weapon_damage(const std::string& weapon_id) const {
    const Entry* w = find("CWeapon", weapon_id);
    if (!w) return std::nullopt;
    const int hits = weapon_hit_count(weapon_id).value_or(1);
    if (auto leaf = weapon_damage_effect_id(weapon_id))
        if (auto amount = effect_amount(*leaf)) return int(*amount) * hits;
    return std::nullopt;
}

std::optional<double> Catalog::weapon_radius_split_no_splash(const std::string& weapon_id) const {
    const std::string eff = weapon_effect_id(weapon_id);
    const Entry* e = find("CEffect", eff);
    if (!e || e->tag != "CEffectSwitch") return std::nullopt;
    std::string large_eff, small_eff;
    double threshold = 0.0;
    for (const XmlNode& n : resolved("CEffect", eff)) {
        if (n.name != "CaseArray") continue;
        const std::string val = n.attr_or("Validator", "");
        const std::string ce = n.attr_or("Effect", "");
        if (val.empty() || ce.empty()) continue;
        const Entry* ve = find("CValidator", val);
        if (!ve || ve->tag != "CValidatorUnitCompareField") continue;
        const auto field = scalar("CValidator", val, "Field");
        const auto cmp = scalar("CValidator", val, "Compare");
        const auto value = scalar_num("CValidator", val, "Value");
        if (!field || *field != "Radius" || !cmp) continue;
        if (*cmp == "GE" && value) { large_eff = ce; threshold = *value; }
        else if (*cmp == "LT") { small_eff = ce; }
    }
    if (large_eff.empty() || threshold <= 0.0) return std::nullopt;
    auto rings = [&](const std::string& id) {
        int r = 0;
        for (const XmlNode& n : resolved("CEffect", id))
            if (n.name == "AreaArray") ++r;
        return r;
    };
    const int large_r = rings(large_eff);
    const int small_r = small_eff.empty() ? 1 : rings(small_eff);
    return large_r < small_r ? std::optional<double>(threshold) : std::nullopt;
}

std::optional<Catalog::PointDefense> Catalog::point_defense_of(const std::string& unit_id) const {
    std::function<std::optional<double>(const std::string&, int)> energy_drain =
        [&](const std::string& effect_id, int depth) -> std::optional<double> {
        return walk_effect_first<double>(
            effect_id, depth,
            [this](const std::string& id, const std::string& tag, int,
                   bool& terminal) -> std::optional<double> {
                if (tag != "CEffectModifyUnit") return std::nullopt;
                std::optional<double> change;
                for (const core::XmlNode& n : resolved("CEffect", id)) {
                    if (n.name != "VitalArray" || n.attr_or("index", "") != "Energy") continue;
                    if (const std::string* v = n.attr("Change"); v && !v->empty())
                        change = std::strtod(v->c_str(), nullptr);
                    for (const core::XmlNode& c : n.children)
                        if (c.name == "Change")
                            if (const std::string* v = c.attr("value"); v && !v->empty())
                                change = std::strtod(v->c_str(), nullptr);
                }
                if (change && *change != 0.0) terminal = true;
                return change;
            },
            std::function<std::optional<double>(const std::string&, int)>(
                [&](const std::string& id, int nd) -> std::optional<double> {
                    for (const core::XmlNode& n : resolved("CEffect", id))
                        if (n.name == "AreaArray")
                            if (const std::string* ef = n.attr("Effect"); ef && !ef->empty())
                                if (auto d = energy_drain(*ef, nd + 1)) return d;
                    return std::nullopt;
                }));
    };
    for (const std::string& w : array_links("CUnit", unit_id, "WeaponArray")) {
        if (w.empty()) continue;
        auto tf = scalar("CWeapon", w, "TargetFilters");
        if (!tf) continue;
        std::string req = *tf;
        if (auto sc = req.find(';'); sc != std::string::npos) req.resize(sc);
        if (req.find("Missile") == std::string::npos) continue;
        PointDefense pd;
        pd.radius = scalar_num("CWeapon", w, "Range").value_or(0.0);
        if (auto c = energy_drain(weapon_effect_id(w), 0)) {
            const double cost = std::fabs(*c);
            const double energy = scalar_num("CUnit", unit_id, "EnergyStart").value_or(0.0);
            if (cost > 0.0 && energy > 0.0) pd.max = int(energy / cost);
        }
        if (pd.radius > 0.0 && pd.max > 0) return pd;
    }
    return std::nullopt;
}

static int repeated_strikes(const Catalog& cat, const std::string& effect) {
    static const bool kOld = std::getenv("OMC_WEAPON_REPEAT_OLD") != nullptr;
    if (kOld || cat.effect_subclass(effect) != "CreatePersistent" || !cat.array_links("CEffect", effect, "PeriodicOffsetArray").empty() ||
        !cat.array_links("CEffect", effect, "PeriodicValidator").empty())
        return 1;
    const std::vector<std::string> strikes = cat.array_links("CEffect", effect, "PeriodicEffectArray");
    if (strikes.size() != 1 || cat.effect_subclass(strikes.front()) != "Damage" || cat.array_links("CEffect", effect, "PeriodicPeriodArray").empty()) return 1;
    for (const char* other : {"InitialEffect", "ExpireEffect", "FinalEffect"})
        if (!cat.scalar("CEffect", effect, other).value_or("").empty()) return 1;
    return std::max(1, int(cat.scalar_num("CEffect", effect, "PeriodCount").value_or(1)));
}

std::optional<int> Catalog::weapon_hit_count(const std::string& weapon_id) const {
    if (!find("CWeapon", weapon_id)) return std::nullopt;
    if (auto d = scalar_num("CWeapon", weapon_id, "DisplayAttackCount"); d && *d > 1) return int(*d);
    return repeated_strikes(*this, weapon_effect_id(weapon_id));
}

std::map<std::string, int>
Catalog::weapon_attribute_bonus(const std::string& weapon_id) const {
    std::map<std::string, int> out;
    auto did = weapon_damage_effect_id(weapon_id);
    if (!did) return out;
    for (const core::XmlNode& n : resolved("CEffect", *did)) {
        if (n.name != "AttributeBonus") continue;
        const std::string* idx = n.attr("index");
        const std::string* val = n.attr("value");
        if (!idx || !val) continue;
        try {
            out[*idx] = std::stoi(*val);
        } catch (...) {
        }
    }
    return out;
}

std::string Catalog::weapon_effect_id(const std::string& weapon_id) const {
    std::string effect = scalar("CWeapon", weapon_id, "Effect").value_or("");
    if (effect.empty()) effect = weapon_id;
    return effect;
}

std::optional<std::string> Catalog::weapon_damage_effect_id(const std::string& weapon_id) const {
    if (auto d = damage_effect_id(weapon_effect_id(weapon_id), 0)) return d;
    if (auto disp = scalar("CWeapon", weapon_id, "DisplayEffect"); disp && !disp->empty())
        return damage_effect_id(*disp, 0);
    return std::nullopt;
}

double Catalog::weapon_armor_reduction(const std::string& weapon_id) const {
    if (auto id = weapon_damage_effect_id(weapon_id))
        if (auto v = scalar_num("CEffect", *id, "ArmorReduction")) return *v;
    return 1.0;
}

std::pair<double, double> Catalog::weapon_random_delay(const std::string& weapon_id) const {
    const Entry* e = find("CWeapon", weapon_id);
    auto read = [&](const char* f) {
        if (auto v = scalar_num("CWeapon", weapon_id, f)) return *v;
        if (e)
            if (auto d = tag_default_scalar(e->tag, f); d && !d->empty()) return std::strtod(d->c_str(), nullptr);
        return 0.0;
    };
    return {read("RandomDelayMin"), read("RandomDelayMax")};
}

double Catalog::weapon_fire_arc_deg(const std::string& weapon_id) const {
    const double arc = scalar_num("CWeapon", weapon_id, "Arc").value_or(0.0);
    const double slop = scalar_num("CWeapon", weapon_id, "ArcSlop").value_or(11.25);
    return arc * 0.5 + slop;
}

std::optional<BounceSpec> Catalog::weapon_bounce(const std::string& weapon_id) const {
    const std::string root = weapon_effect_id(weapon_id);
    if (effect_subclass(root) != "LaunchMissile") return std::nullopt;
    BounceSpec spec;
    std::string cur = scalar("CEffect", root, "ImpactEffect").value_or("");
    bool primary = true;
    for (int hop = 0; hop < 8 && !cur.empty(); ++hop) {
        std::string dmg_effect, enum_effect;
        const std::string sc = effect_subclass(cur);
        if (sc == "Set") {
            for (const std::string& c : effect_set_children(cur)) {
                const std::string cs = effect_subclass(c);
                if (cs == "Damage" && dmg_effect.empty()) dmg_effect = c;
                else if (cs == "EnumArea" && enum_effect.empty()) enum_effect = c;
            }
        } else if (sc == "Damage") {
            dmg_effect = cur;
        } else {
            break;
        }
        if (dmg_effect.empty()) break;
        const double amt = effect_damage_f(dmg_effect).value_or(0.0);
        if (!primary) spec.amounts.push_back(amt);
        primary = false;
        if (enum_effect.empty()) break;
        auto ea = effect_enum_area(enum_effect);
        if (!ea) break;
        if (effect_subclass(ea->child) != "LaunchMissile") break;
        if (spec.range == 0) spec.range = ea->radius;
        cur = scalar("CEffect", ea->child, "ImpactEffect").value_or("");
    }
    if (spec.amounts.empty() || spec.range == 0) return std::nullopt;
    return spec;
}

SplashFilters Catalog::weapon_splash_filters(const std::string& weapon_id) const {
    SplashFilters f;
    auto did = damage_effect_id(weapon_effect_id(weapon_id), 0);
    if (!did) return f;
    f.affiliation = effect_search_affiliation(*did);
    f.planes = effect_search_planes(*did);
    f.excludes_structure = effect_search_excludes_structure(*did);
    f.offset_by_radius = effect_search_offset_by_radius(*did);
    f.same_cliff = effect_search_same_cliff(*did);
    return f;
}

std::optional<Catalog::AttackSpawnSpec> Catalog::attack_spawn_of(const std::string& unit_id) const {
    std::string mag;
    for (const std::string& a : array_links("CUnit", unit_id, "AbilArray")) {
        const Entry* ae = a.empty() ? nullptr : find("CAbil", a);
        if (ae && ae->tag == "CAbilArmMagazine") { mag = a; break; }
    }
    if (mag.empty()) return std::nullopt;
    std::string escort;
    int count = 0;
    for (const XmlNode& info : resolved("CAbil", mag)) {
        if (info.name != "InfoArray") continue;
        if (const std::string* u = info.attr("Unit"); u && !u->empty()) escort = *u;
        if (const std::string* c = info.attr("CountStart"); c && !c->empty()) count = std::atoi(c->c_str());
        if (!escort.empty()) break;
    }
    if (escort.empty() || count <= 0) return std::nullopt;
    const auto wl = array_links("CUnit", escort, "WeaponArray");
    if (wl.empty() || wl[0].empty()) return std::nullopt;
    std::string spawn_unit, spawn_effect;
    std::function<bool(const std::string&, int)> find_cu = [&](const std::string& eid, int d) -> bool {
        if (d > 32 || eid.empty()) return false;
        const Entry* e = find("CEffect", eid);
        if (!e) return false;
        if (e->tag == "CEffectCreateUnit") {
            if (auto u = scalar("CEffect", eid, "SpawnUnit"); u && !u->empty()) {
                spawn_unit = *u;
                if (auto f = scalar("CEffect", eid, "SpawnEffect"); f && !f->empty()) spawn_effect = *f;
                return true;
            }
        }
        for (const char* f :
             {"ImpactEffect", "FinishEffect", "InitialEffect", "FinalEffect", "ExpireEffect", "SpawnEffect"})
            if (auto l = scalar("CEffect", eid, f); l && !l->empty())
                if (find_cu(*l, d + 1)) return true;
        for (const XmlNode& n : resolved("CEffect", eid)) {
            if (n.name != "EffectArray" && n.name != "CaseArray" && n.name != "CaseDefault") continue;
            const std::string* v = n.attr("Effect");
            if (!v) v = n.attr("Link");
            if (!v) v = n.attr("value");
            if (v && !v->empty() && find_cu(*v, d + 1)) return true;
        }
        return false;
    };
    if (!find_cu(weapon_effect_id(wl[0]), 0) || spawn_unit.empty()) return std::nullopt;
    AttackSpawnSpec s;
    s.unit = spawn_unit;
    s.count = count;
    if (!spawn_effect.empty())
        if (auto dur = apply_behavior_duration(spawn_effect, 0)) s.life = *dur;
    return s;
}

std::optional<Catalog::InterceptorMagSpec> Catalog::interceptor_magazine_of(
    const std::string& unit_id) const {
    std::string mag;
    for (const std::string& a : array_links("CUnit", unit_id, "AbilArray")) {
        const Entry* ae = a.empty() ? nullptr : find("CAbil", a);
        if (ae && ae->tag == "CAbilArmMagazine") { mag = a; break; }
    }
    if (mag.empty()) return std::nullopt;
    const auto& nodes = resolved("CAbil", mag);
    std::string slot;
    for (const XmlNode& info : nodes) {
        if (info.name != "InfoArray") continue;
        const std::string* u = info.attr("Unit");
        if (u && !u->empty()) { slot = info.attr_or("index", ""); break; }
    }
    if (slot.empty()) return std::nullopt;
    std::string escort, required;
    int count = 0;
    double build_time = 0;
    for (const XmlNode& info : nodes) {
        if (info.name != "InfoArray" || info.attr_or("index", "") != slot) continue;
        if (const std::string* u = info.attr("Unit"); u && !u->empty()) escort = *u;
        if (const std::string* c = info.attr("CountStart"); c && !c->empty()) count = std::atoi(c->c_str());
        if (const std::string* t = info.attr("Time"); t && !t->empty())
            build_time = std::strtod(t->c_str(), nullptr);
        for (const XmlNode& b : info.children)
            if (const std::string* r = b.name == "Button" ? b.attr("Requirements") : nullptr) required = *r;
    }
    if (escort.empty()) return std::nullopt;
    InterceptorMagSpec s;
    s.unit = escort;
    s.count = count;
    s.count_max = int(scalar_num("CAbil", mag, "MaxCount").value_or(std::max(count, required.empty() ? 0 : requirement_ceiling(required))));
    const std::string limit_ref = "Abil," + mag + ",InfoArray[" + slot + "].Button.Requirements";
    for (const std::string& up : ids("CUpgrade"))
        for (const XmlNode& n : resolved("CUpgrade", up)) {
            if (n.name != "EffectArray" || n.attr_or("Reference", "") != limit_ref || n.attr_or("Operation", "Set") != "Set") continue;
            if (const int most = requirement_ceiling(n.attr_or("Value", "")); most > 0) s.limit_upgrades.emplace_back(up, most);
        }
    if (auto l = scalar_num("CAbil", mag, "Leash")) s.leash = *l;
    else if (const Entry* me = find("CAbil", mag))
        if (auto d = tag_default_scalar(me->tag, "Leash"); d && !d->empty()) s.leash = std::strtod(d->c_str(), nullptr);
    s.build_time = build_time;
    for (const std::string& wl : array_links("CUnit", unit_id, "WeaponArray"))
        if (!wl.empty()) {
            s.launch_range = scalar_num("CWeapon", wl, "Range").value_or(0);
            s.launch_scan = scalar_num("CWeapon", wl, "MinScanRange").value_or(0);
            s.launch_weapon = wl;
            if (auto le = scalar("CWeapon", wl, "Effect"); le && !le->empty()) {
                s.launch_periods = effect_launch_periods(*le);
                s.launch_count = int(scalar_num("CEffect", *le, "PeriodCount").value_or(0));
            }
            if (!s.launch_periods.empty()) {
                const std::string ref = "Weapon," + wl + ",Effect";
                for (const std::string& up : ids("CUpgrade"))
                    for (const XmlNode& n : resolved("CUpgrade", up)) {
                        if (n.name != "EffectArray") continue;
                        const std::string* r = n.attr("Reference");
                        const std::string* v = n.attr("Value");
                        if (!r || !v || *r != ref || n.attr_or("Operation", "Set") != "Set") continue;
                        s.launch_upgrade = up;
                        s.launch_periods_up = effect_launch_periods(*v);
                    }
            }
            break;
        }
    s.ability = mag;
    s.command = slot;
    auto flag_of = [&](const auto& ns, const std::string& name, bool& on) {
        for (const XmlNode& n : ns)
            if (n.name == "Flags" && n.attr_or("index", "") == name) on = n.attr_or("value", "1") != "0";
    };
    if (const Entry* me = find("CAbil", mag)) {
        if (const std::vector<XmlNode>* d = tag_default_indexed_nodes(me->tag)) flag_of(*d, "ShowStatus", s.show_status);
        s.activity = tag_default_scalar(me->tag, "Activity").value_or("");
    }
    flag_of(nodes, "ShowStatus", s.show_status);
    if (s.activity.empty()) s.activity = tag_default_scalar("CAbilQueueable", "Activity").value_or("");
    if (auto a = scalar("CAbil", mag, "Activity"); a && !a->empty()) s.activity = *a;
    for (const XmlNode& info : nodes) {
        if (info.name != "InfoArray" || info.attr_or("index", "") != slot) continue;
        flag_of(info.children, "AutoBuild", s.auto_build);
        flag_of(info.children, "AutoBuildOn", s.auto_build_on);
        flag_of(info.children, "External", s.external);
    }
    for (const XmlNode& n : nodes)
        if (n.name == "ExternalAngle")
            if (const std::string* v = n.attr("value"); v && !v->empty()) s.external_angles.push_back(std::strtod(v->c_str(), nullptr));
    if (const auto row = ability_info_row(mag, slot); row && (row->minerals > 0 || row->gas > 0)) {
        s.minerals = row->minerals;
        s.gas = row->gas;
    } else {
        for (const XmlNode& n : resolved("CUnit", escort)) {
            if (n.name != "CostResource") continue;
            const std::string idx = n.attr_or("index", "");
            const int v = std::atoi(n.attr_or("value", "0").c_str());
            if (idx == "Minerals") s.minerals = v;
            else if (idx == "Vespene") s.gas = v;
        }
    }
    for (const std::string& a : array_links("CUnit", unit_id, "AbilArray")) {
        const Entry* qe = a.empty() ? nullptr : find("CAbil", a);
        if (!qe || qe->tag != "CAbilQueue") continue;
        s.queue_ability = a;
        s.queue_size = int(scalar_num("CAbil", a, "QueueSize").value_or(0));
        s.queue_count = int(scalar_num("CAbil", a, "QueueCount").value_or(
            std::strtod(tag_default_scalar("CAbilQueue", "QueueCount").value_or("1").c_str(), nullptr)));
        break;
    }
    return s;
}

std::optional<Catalog::NovaLaunchSpec> Catalog::nova_launch_of(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        const Entry* ae = ab.empty() ? nullptr : find("CAbil", ab);
        if (!ae || ae->tag != "CAbilEffectTarget") continue;
        std::string eff;
        for (const XmlNode& n : resolved("CAbil", ab))
            if (n.name == "Effect")
                if (const std::string* v = n.attr("value"); v && !v->empty()) eff = *v;
        if (eff.empty()) continue;
        const auto cu = effect_create_unit(eff);
        if (!cu || cu->unit.empty() || cu->spawn_effect.empty()) continue;
        const double base_speed = scalar_num("CUnit", cu->unit, "Speed").value_or(0.0);
        if (base_speed <= 0) continue;
        const auto beh = effect_apply_behavior(cu->spawn_effect);
        if (!beh) continue;
        const double dur = scalar_num("CBehavior", *beh, "Duration").value_or(0.0);
        if (dur <= 0) continue;
        const auto expire = scalar("CBehavior", *beh, "ExpireEffect");
        if (!expire || expire->empty()) continue;
        const auto ar = area_damage_radius(*expire, 0);
        if (!ar) continue;
        double speed_bonus = 0.0;
        for (const XmlNode& n : resolved("CBehavior", *beh))
            if (n.name == "Modification")
                if (const std::string* v = n.attr("MoveSpeedBonus"); v && !v->empty())
                    speed_bonus = std::strtod(v->c_str(), nullptr);
        double shield_bonus = 0.0;
        std::function<std::string(const std::string&, int)> area_dmg = [&](const std::string& eid,
                                                                           int d) -> std::string {
            if (d > 32 || eid.empty()) return "";
            for (const XmlNode& n : resolved("CEffect", eid))
                if (n.name == "AreaArray")
                    if (const std::string* ef = n.attr("Effect"); ef && !ef->empty()) return *ef;
            for (const XmlNode& n : resolved("CEffect", eid)) {
                if (n.name != "EffectArray") continue;
                const std::string* v = n.attr("Effect");
                if (!v) v = n.attr("value");
                if (v && !v->empty())
                    if (std::string r = area_dmg(*v, d + 1); !r.empty()) return r;
            }
            return "";
        };
        if (std::string dmg_root = area_dmg(*expire, 0); !dmg_root.empty())
            if (const auto did = damage_effect_id(dmg_root, 0))
                shield_bonus = scalar_num("CEffect", *did, "ShieldBonus").value_or(0.0);
        NovaLaunchSpec s;
        s.ability = ab;
        s.unit = cu->unit;
        s.speed = base_speed + speed_bonus;
        s.damage = ar->first;
        s.radius = ar->second;
        s.shield_bonus = shield_bonus;
        s.duration = dur;
        s.expire = *expire;
        return s;
    }
    return std::nullopt;
}

bool Catalog::weapon_hidden(const std::string& id) const {
    bool set = false;
    for (const core::XmlNode& c : resolved("CWeapon", id))
        if (c.name == "Options" && c.attr_or("index", "") == "Hidden")
            set = c.attr_or("value", "0") != "0";
    return set;
}

std::vector<std::string> Catalog::equipped_weapons(const std::string& unit_id,
                                          bool include_disabled) const {
    std::vector<std::string> out;
    for (const std::string& w : array_links("CUnit", unit_id, "WeaponArray"))
        if (!w.empty() && !weapon_hidden(w) && (include_disabled || !weapon_disabled(w)))
            out.push_back(w);
    if (out.empty() && !OMC_ENV_ONCE("OMC_HIDDEN_ONLY_WEAPON_OFF"))
        for (const std::string& w : array_links("CUnit", unit_id, "WeaponArray"))
            if (!w.empty() && weapon_hidden(w) && (include_disabled || !weapon_disabled(w)))
                out.push_back(w);
    return out;
}

std::vector<std::string> Catalog::equipped_weapons(const std::string& unit_id, const std::vector<WeaponSwitch>& active) const {
    const auto listed = [&](std::vector<std::string> WeaponSwitch::* list, const std::string& w) {
        for (const WeaponSwitch& s : active)
            if (std::find((s.*list).begin(), (s.*list).end(), w) != (s.*list).end()) return true;
        return false;
    };
    std::vector<std::string> out;
    for (const std::string& w : array_links("CUnit", unit_id, "WeaponArray")) {
        if (w.empty() || listed(&WeaponSwitch::disable, w)) continue;
        if (listed(&WeaponSwitch::enable, w) || (!weapon_hidden(w) && !weapon_disabled(w))) out.push_back(w);
    }
    return out;
}

bool Catalog::weapon_links_cooldown(const std::string& id) const {
    bool linked = scalar("CWeapon", id, "LinkedCooldown").value_or("1") != "0";
    for (const core::XmlNode& c : resolved("CWeapon", id))
        if (c.name == "Options" && c.attr_or("index", "") == "LinkedCooldown") linked = c.attr_or("value", "1") != "0";
    return linked;
}

bool Catalog::hidden_sibling_covers_min_range(const std::string& unit_id, const std::string& weapon) const {
    auto num = [&](const std::string& w, const char* f, double dflt) {
        const auto v = scalar("CWeapon", w, f);
        return v && !v->empty() ? std::atof(v->c_str()) : dflt;
    };
    auto planes = [&](const std::string& w) {
        const std::string tf = scalar("CWeapon", w, "TargetFilters").value_or("");
        const std::string req = tf.substr(0, tf.find(';'));
        if (req.empty()) return 3;
        return (req.find("Ground") != std::string::npos ? 1 : 0) | (req.find("Air") != std::string::npos ? 2 : 0);
    };
    const double min_r = num(weapon, "MinimumRange", 0.0);
    if (min_r <= 0.0) return false;
    for (const std::string& h : array_links("CUnit", unit_id, "WeaponArray"))
        if (!h.empty() && h != weapon && weapon_hidden(h) && !weapon_disabled(h) &&
            num(h, "MinimumRange", 0.0) <= 0.0 && num(h, "Range", 5.0) >= min_r && (planes(h) & planes(weapon)) != 0)
            return true;
    return false;
}

bool Catalog::weapon_disabled(const std::string& id) const {
    bool set = false;
    for (const core::XmlNode& c : resolved("CWeapon", id))
        if (c.name == "Options" && c.attr_or("index", "") == "Disabled")
            set = c.attr_or("value", "0") != "0";
    return set;
}

std::optional<TurretSpec> Catalog::turret(const std::string& turret_id) const {
    if (!find("CTurret", turret_id)) return std::nullopt;
    auto str = [&](const char* f) -> std::string {
        if (auto v = scalar("CTurret", turret_id, f)) return *v;
        if (auto d = tag_default_scalar("CTurret", f)) return *d;
        return {};
    };
    auto num = [&](const char* f) {
        const std::string v = str(f);
        return v.empty() ? 0.0 : std::strtod(v.c_str(), nullptr);
    };
    TurretSpec ts{num("YawArc"), num("YawRate"), num("YawIdleRate"), num("YawStart"), str("Idle")};
    std::map<std::string, double> chance;
    auto scan = [&](const auto& nodes) {
        for (const core::XmlNode& fn : nodes) {
            if (fn.name != "Fidget") continue;
            auto take = [&](const char* a, double& out) {
                if (const std::string* s = fn.attr(a)) out = std::strtod(s->c_str(), nullptr);
            };
            take("DelayMin", ts.fidget_delay_min);
            take("DelayMax", ts.fidget_delay_max);
            take("TurnAngle", ts.fidget_turn_angle);
            take("TurningRate", ts.fidget_turning_rate);
            for (const core::XmlNode& c : fn.children)
                if (c.name == "ChanceArray")
                    if (const std::string* s = c.attr("value")) chance[c.attr_or("index", "")] = std::strtod(s->c_str(), nullptr);
        }
    };
    if (const auto* d = tag_default_nodes("CTurret")) scan(*d);
    scan(resolved("CTurret", turret_id));
    double total = 0;
    for (const auto& kv : chance) total += kv.second;
    if (total > 0) ts.fidget_turn_chance = chance["Turn"] / total;
    return ts;
}

std::string Catalog::weapon_turret(const std::string& unit_id, const std::string& weapon_id) const {
    std::string t;
    for (const core::XmlNode& n : resolved("CUnit", unit_id))
        if (n.name == "WeaponArray" && n.attr_or("Link", "") == weapon_id)
            if (const std::string* v = n.attr("Turret")) t = *v;
    return t;
}

std::vector<std::pair<double, double>>
Catalog::weapon_splash(const std::string& weapon_id) const {
    std::vector<std::pair<double, double>> rings;
    const Entry* w = find("CWeapon", weapon_id);
    if (!w) return rings;
    auto did = damage_effect_id(weapon_effect_id(weapon_id), 0);
    if (!did) return rings;
    for (const core::XmlNode& n : resolved("CEffect", *did)) {
        if (n.name != "AreaArray") continue;
        const std::string* r = n.attr("Radius");
        const std::string* f = n.attr("Fraction");
        if (!r) continue;
        double radius = 0, frac = 1.0;
        try { radius = std::stod(*r); } catch (...) { continue; }
        if (f) { try { frac = std::stod(*f); } catch (...) {} }
        rings.emplace_back(radius, frac);
    }
    return rings;
}

std::vector<Catalog::ArcSplash>
Catalog::weapon_arc_splash(const std::string& weapon_id) const {
    std::vector<ArcSplash> arcs;
    const Entry* w = find("CWeapon", weapon_id);
    if (!w) return arcs;
    auto did = damage_effect_id(weapon_effect_id(weapon_id), 0);
    if (!did) return arcs;
    for (const core::XmlNode& n : resolved("CEffect", *did)) {
        if (n.name != "AreaArray") continue;
        const std::string* a = n.attr("Arc");
        const std::string* r = n.attr("Radius");
        if (!a || !r) continue;
        ArcSplash e;
        e.frac = 1.0;
        try { e.arc_deg = std::stod(*a); e.radius = std::stod(*r); } catch (...) { continue; }
        if (const std::string* f = n.attr("Fraction")) { try { e.frac = std::stod(*f); } catch (...) {} }
        arcs.push_back(e);
    }
    return arcs;
}

std::optional<double> Catalog::missile_speed(const std::string& weapon_id) const {
    const std::string eff = weapon_effect_id(weapon_id);
    if (eff.empty()) return std::nullopt;
    if (auto v = effect_missile_speed(eff)) return v;
    static const bool kSwitchOld = std::getenv("OMC_MISSILE_SWITCH_OLD") != nullptr;
    if (!kSwitchOld) {
        const Entry* se = find("CEffect", eff);
        if (se && se->tag == "CEffectSwitch") {
            std::string pick;
            for (const core::XmlNode& n : resolved("CEffect", eff))
                if (n.name == "CaseDefault")
                    if (const std::string* v = n.attr("value"); v && !v->empty()) pick = *v;
            const Entry* pe2 = pick.empty() ? nullptr : find("CEffect", pick);
            if (pe2 && pe2->tag == "CEffectSet")
                for (const std::string& c : array_links("CEffect", pick, "EffectArray"))
                    if (auto v = effect_missile_speed(c)) return v;
        }
    }
    static const bool kSetSwitchOld = std::getenv("OMC_MISSILE_SET_SWITCH_OLD") != nullptr;
    if (!kSetSwitchOld) {
        auto switch_speed = [&](const std::string& sw) -> std::optional<double> {
            std::string dflt;
            for (const core::XmlNode& n : resolved("CEffect", sw)) {
                if (n.name == "CaseArray")
                    if (const std::string* e = n.attr("Effect"); e && !e->empty())
                        if (auto v = effect_missile_speed(*e)) return v;
                if (n.name == "CaseDefault")
                    if (const std::string* v = n.attr("value"); v && !v->empty()) dflt = *v;
            }
            if (!dflt.empty()) return effect_missile_speed(dflt);
            return std::nullopt;
        };
        const Entry* se = find("CEffect", eff);
        if (se && se->tag == "CEffectSwitch")
            if (auto v = switch_speed(eff)) return v;
        if (se && se->tag == "CEffectSet")
            for (const std::string& c : array_links("CEffect", eff, "EffectArray")) {
                const Entry* ce = find("CEffect", c);
                if (ce && ce->tag == "CEffectSwitch")
                    if (auto v = switch_speed(c)) return v;
            }
    }
    static const bool no_burst = [] { const char* e = std::getenv("OMC_NO_BURST_MISSILE"); return e && e[0] == '1'; }();
    if (no_burst) return std::nullopt;
    const Entry* pe = find("CEffect", eff);
    if (!pe || pe->tag != "CEffectCreatePersistent") return std::nullopt;
    for (const std::string& lm : array_links("CEffect", eff, "PeriodicEffectArray"))
        if (auto v = effect_missile_speed(lm)) return v;
    return std::nullopt;
}

std::optional<double> Catalog::effect_missile_speed(const std::string& eff) const {
    const std::vector<MissileMover> movers = effect_missile_movers(eff);
    if (movers.empty()) return std::nullopt;
    const MissileMover& m = movers.front();
    if (m.max_speed > 0.0) return m.max_speed;
    if (m.speed > 0.0) return m.speed;
    return std::nullopt;
}

std::string Catalog::weapon_missile_effect(const std::string& weapon_id) const {
    const std::string eff = weapon_effect_id(weapon_id);
    if (eff.empty()) return std::string();
    if (effect_missile_speed(eff)) return eff;
    const Entry* se = find("CEffect", eff);
    if (se && se->tag == "CEffectSwitch") {
        std::string pick;
        for (const core::XmlNode& n : resolved("CEffect", eff))
            if (n.name == "CaseDefault")
                if (const std::string* v = n.attr("value"); v && !v->empty()) pick = *v;
        const Entry* pe = pick.empty() ? nullptr : find("CEffect", pick);
        if (pe && pe->tag == "CEffectSet")
            for (const std::string& c : array_links("CEffect", pick, "EffectArray"))
                if (effect_missile_speed(c)) return c;
    }
    auto switch_effect = [&](const std::string& sw) -> std::string {
        std::string dflt;
        for (const core::XmlNode& n : resolved("CEffect", sw)) {
            if (n.name == "CaseArray")
                if (const std::string* e = n.attr("Effect"); e && !e->empty() && effect_missile_speed(*e)) return *e;
            if (n.name == "CaseDefault")
                if (const std::string* v = n.attr("value"); v && !v->empty()) dflt = *v;
        }
        if (!dflt.empty() && effect_missile_speed(dflt)) return dflt;
        return std::string();
    };
    if (se && se->tag == "CEffectSwitch") return switch_effect(eff);
    if (se && se->tag == "CEffectSet")
        for (const std::string& c : array_links("CEffect", eff, "EffectArray")) {
            const Entry* ce = find("CEffect", c);
            if (ce && ce->tag == "CEffectSwitch") {
                const std::string r = switch_effect(c);
                if (!r.empty()) return r;
            }
        }
    return std::string();
}

std::vector<Catalog::MissileMover> Catalog::effect_missile_movers(const std::string& eff, const char* field) const {
    std::vector<MissileMover> out;
    const Entry* ee = find("CEffect", eff);
    static const bool kPhasesOld = std::getenv("OMC_MOVER_PHASES_OLD") != nullptr;
    if (ee && ee->tag == "CEffectCreatePersistent" && !kPhasesOld && std::string(field ? field : "Movers") == "Movers") {
        for (const std::string& lm : array_links("CEffect", eff, "PeriodicEffectArray"))
            if (!lm.empty() && lm != eff) {
                out = effect_missile_movers(lm);
                if (!out.empty()) return out;
            }
        return out;
    }
    if (!ee || ee->tag != "CEffectLaunchMissile") return out;
    auto kinematics = [&](const std::string& mover, double range_lte) {
        struct Phase {
            std::string driver;
            std::string rotation;
            double speed = 0.0, max_speed = 0.0, accel = 0.0, outro = 0.0, gravity = 0.0;
            double vec_len = 0.0;
        };
        std::map<int, Phase> phases;
        int ordinal = 0;
        for (const core::XmlNode& n : resolved("CMover", mover)) {
            if (n.name != "MotionPhases") continue;
            int phase = ordinal++;
            if (const std::string* ix = n.attr("index")) {
                try { phase = std::stoi(*ix); } catch (...) {}
                --ordinal;
            }
            Phase& ph = phases[phase];
            auto field_of = [&ph](const std::string& name, const std::string& v) {
                if (v.empty()) return;
                if (name == "Driver") { ph.driver = v; return; }
                if (name == "ThrowRotationType") { ph.rotation = v; return; }
                if (name == "ThrowVector") {
                    double x = 0.0, y = 0.0, z = 0.0;
                    if (std::sscanf(v.c_str(), "%lf,%lf,%lf", &x, &y, &z) >= 2) ph.vec_len = std::sqrt(x * x + y * y + z * z);
                    return;
                }
                if (name == "Outro") {
                    double lo = 0.0, hi = 0.0;
                    if (std::sscanf(v.c_str(), "%lf,%lf", &lo, &hi) < 2) hi = lo;
                    ph.outro = (lo + hi) / 2.0;
                    return;
                }
                double d = 0.0;
                try { d = std::stod(v); } catch (...) { return; }
                if (name == "Speed") ph.speed = d;
                else if (name == "MaxSpeed") ph.max_speed = d;
                else if (name == "Acceleration") ph.accel = d;
                else if (name == "Gravity") ph.gravity = d;
            };
            if (!kPhasesOld)
                for (const auto& [k, v] : n.attrs)
                    if (k != "index") field_of(k, v);
            for (const core::XmlNode& c : n.children)
                if (const std::string* v = c.attr("value")) field_of(c.name, *v);
        }
        if (!kPhasesOld) {
            std::string last, last_rot;
            for (auto& [ix, ph] : phases) {
                if (ph.driver.empty()) {
                    ph.driver = last;
                    if (ph.rotation.empty()) ph.rotation = last_rot;
                }
                last = ph.driver;
                last_rot = ph.rotation;
            }
        }
        static const bool kThrowTimeOld = std::getenv("OMC_THROW_TIME_OLD") != nullptr;
        int k = 0;
        double pre = 0.0, from = 0.0, carried = 0.0;
        if (!kPhasesOld && phases.size() > 1)
            while (phases.count(k) && phases[k].driver == "Throw" && phases[k].outro > from && phases.count(k + 1)) {
                const Phase& ph = phases[k];
                const double v0 = std::max(carried, ph.speed);
                const double a = ph.accel + ph.gravity;
                const double dd = ph.outro - from;
                if (v0 <= 0.0 && a <= 0.0) break;
                const double len = (kThrowTimeOld || ph.vec_len <= 0.0) ? 1.0 : ph.vec_len;
                const double vp = v0 * len, ap = a * len;
                const double t = ap > 0.0 ? (std::sqrt(vp * vp + 2.0 * ap * dd) - vp) / ap : dd / vp;
                if (!kThrowTimeOld || ph.rotation != "ThrowForward" || ph.gravity > 0.0) pre += t;
                carried = v0 + a * t;
                if (ph.gravity <= 0.0 && ph.max_speed > 0.0) carried = std::min(carried, ph.max_speed);
                from = ph.outro;
                ++k;
            }
        const auto p0 = phases.find(0);
        if (p0 == phases.end() || (p0->second.speed <= 0.0 && p0->second.max_speed <= 0.0)) return;
        MissileMover m;
        m.range_lte = range_lte;
        m.speed = p0->second.speed;
        m.max_speed = p0->second.max_speed;
        m.accel = p0->second.accel;
        if (k > 0) {
            const auto it = phases.find(k);
            m.pre_time = pre;
            m.phased = true;
            m.g_speed = std::max(it->second.speed, carried);
            m.g_accel = it->second.accel;
            m.g_max = it->second.max_speed;
        }
        out.push_back(m);
    };
    const std::string fld = field ? field : "Movers";
    for (const core::XmlNode& n : resolved("CEffect", eff)) {
        if (n.name != fld) continue;
        const std::string* link = n.attr("Link");
        if (!link || link->empty()) link = n.attr("value");
        if (!link || link->empty()) continue;
        double lte = 0.0;
        if (const std::string* r = n.attr("IfRangeLTE")) { try { lte = std::stod(*r); } catch (...) {} }
        kinematics(*link, lte);
    }
    if (!out.empty() || fld != "Movers") return out;
    std::string mover;
    {
        std::string au = scalar("CEffect", eff, "AmmoUnit").value_or("");
        if (au.empty()) au = eff + "Weapon";
        if (find("CUnit", au)) {
            if (auto m = scalar("CUnit", au, "Mover"); m && !m->empty()) mover = *m;
            else if (find("CMover", au)) mover = au;
        }
    }
    if (!mover.empty()) kinematics(mover, 0.0);
    return out;
}

double Catalog::weapon_turret_yaw_rate(const std::string& unit_id) const {
    for (const std::string& w : array_links("CUnit", unit_id, "WeaponArray")) {
        const std::string tid = weapon_turret(unit_id, w);
        if (tid.empty()) continue;
        if (const auto ts = turret(tid)) return ts->yaw_rate;
    }
    return 0.0;
}

double Catalog::weapon_turret_yaw_start(const std::string& unit_id) const {
    for (const std::string& w : array_links("CUnit", unit_id, "WeaponArray")) {
        const std::string tid = weapon_turret(unit_id, w);
        if (tid.empty()) continue;
        if (const auto ts = turret(tid)) return ts->yaw_start;
    }
    return 0.0;
}

std::optional<std::string> Catalog::weapon_missile_model_id(const std::string& weapon_id) const {
    return weapon_missile_model_id(weapon_id, nullptr);
}

std::optional<std::string> Catalog::weapon_missile_model_id(const std::string& weapon_id, std::string* actor_out) const {
    const std::string eff = weapon_effect_id(weapon_id);
    if (eff.empty()) return std::nullopt;
    const Entry* ee = find("CEffect", eff);
    if (!ee || ee->tag != "CEffectLaunchMissile") return std::nullopt;
    for (const std::string& act : ids("CActorAction")) {
        std::string launch;
        for (const Entry* e = find("CActorAction", act); e && launch.empty();
             e = e->parent.empty() ? nullptr : find("CActorAction", e->parent))
            if (const std::string* v = e->attr("effectLaunch")) launch = *v;
        if (launch != eff) continue;
        auto missile = scalar("CActorAction", act, "Missile");
        static const bool kTrace = std::getenv("OMC_SHOT_TRACE") != nullptr;
        if (kTrace)
            std::fprintf(stderr, "[shotmodel] weapon '%s' effect '%s' action '%s' Missile '%s' model '%s'\n", weapon_id.c_str(), eff.c_str(), act.c_str(),
                         missile ? missile->c_str() : "(none)", missile ? scalar("CActorMissile", *missile, "Model").value_or("(none)").c_str() : "-");
        if (!missile || missile->empty()) continue;
        auto model = scalar("CActorMissile", *missile, "Model");
        if (!model || model->empty()) continue;
        std::string id = *model;
        const std::string tok = "##unitName##";
        for (std::size_t at = id.find(tok); at != std::string::npos; at = id.find(tok, at))
            id.replace(at, tok.size(), actor_unit_name(*missile, "CActorMissile"));
        if (auto path = scalar("CModel", id, "Model"); path && !path->empty()) {
            if (actor_out) *actor_out = *missile;
            return id;
        }
    }
    static const bool kAmmoOld = std::getenv("OMC_EFFECT_MISSILE_OLD") != nullptr;
    const std::string ammo = kAmmoOld ? std::string() : scalar("CEffect", eff, "AmmoUnit").value_or("");
    if (!ammo.empty())
        for (const std::string& act : ids("CActorMissile")) {
            if (actor_unit_name(act, "CActorMissile") != ammo) continue;
            auto model = scalar("CActorMissile", act, "Model");
            if (!model || model->empty()) continue;
            std::string id = *model;
            const std::string tok = "##unitName##";
            for (std::size_t at = id.find(tok); at != std::string::npos; at = id.find(tok, at)) id.replace(at, tok.size(), ammo);
            if (auto path = scalar("CModel", id, "Model"); path && !path->empty()) {
                if (actor_out) *actor_out = act;
                return id;
            }
        }
    return std::nullopt;
}

std::optional<Catalog::MissileAnim> Catalog::weapon_missile_anim(const std::string& weapon_id) const {
    std::string actor;
    if (!weapon_missile_model_id(weapon_id, &actor) || actor.empty()) return std::nullopt;
    auto split = [](const std::string& in, char sep) {
        std::vector<std::string> out;
        std::size_t at = 0;
        while (at <= in.size()) {
            const std::size_t e = in.find(sep, at);
            const std::string w = in.substr(at, e == std::string::npos ? std::string::npos : e - at);
            if (!w.empty()) out.push_back(w);
            if (e == std::string::npos) break;
            at = e + 1;
        }
        return out;
    };
    MissileAnim out;
    bool have_creation = false;
    for (const core::XmlNode& n : resolved("CActorMissile", actor)) {
        if (n.name != "On") continue;
        const std::string terms = n.attr_or("Terms", "");
        const std::vector<std::string> words = split(n.attr_or("Send", ""), ' ');
        if (words.empty()) continue;
        if (terms == "ActorCreation" && !have_creation) {
            std::string flags;
            std::vector<std::string> props;
            if (words[0].size() > 1 && words[0][0] == '$') {
                props.push_back(words[0].substr(1));
                if (words.size() > 1) flags = words[1];
            } else if (words[0] == "AnimPlay" && words.size() >= 3) {
                props = split(words[2], ',');
                if (words.size() > 3) flags = words[3];
            }
            if (!props.empty()) {
                out.props = props;
                out.forever = flags.find("PlayForever") != std::string::npos;
                have_creation = true;
            }
        } else if (terms.rfind("UnitBirth", 0) == 0 && words[0] == "AnimBracketStart" && words.size() >= 3 && out.opening.empty()) {
            out.opening = split(words[2], ',');
            if (words.size() >= 4 && words[3] != "IGNORE") out.content = split(words[3], ',');
        }
    }
    if (out.props.empty() && out.opening.empty() && out.content.empty()) return std::nullopt;
    return out;
}

static void replace_id_token(std::string& s, const std::string& act) {
    const std::string tok = "##id##";
    for (std::size_t at = s.find(tok); at != std::string::npos; at = s.find(tok, at)) s.replace(at, tok.size(), act);
}

static std::vector<std::string> effect_leaves(const Catalog& cat, const std::string& root) {
    std::vector<std::string> out;
    std::vector<std::pair<std::string, int>> todo{{root, 0}};
    while (!todo.empty()) {
        const auto [eff, depth] = todo.back();
        todo.pop_back();
        if (eff.empty() || std::find(out.begin(), out.end(), eff) != out.end()) continue;
        out.push_back(eff);
        if (depth >= 4) continue;
        const Catalog::Entry* e = cat.find("CEffect", eff);
        if (!e || (e->tag != "CEffectSwitch" && e->tag != "CEffectSet" && e->tag != "CEffectRandom")) continue;
        for (const core::XmlNode& n : cat.resolved("CEffect", eff)) {
            if (n.name == "CaseArray" || n.name == "CaseDefault" || n.name == "EffectArray") {
                const std::string* v = n.attr(n.name == "CaseArray" ? "Effect" : "value");
                if (v && !v->empty()) todo.push_back({*v, depth + 1});
            }
        }
    }
    return out;
}

static std::string impact_action_of(const Catalog& cat, const std::string& weapon_id, const std::function<bool(const std::string&)>& accept) {
    if (weapon_id.empty()) return std::string();
    const std::string eff = cat.weapon_effect_id(weapon_id);
    static const bool kLeafOld = std::getenv("OMC_IMPACT_LEAF_OLD") != nullptr;
    const std::vector<std::string> leaves = kLeafOld ? std::vector<std::string>{} : effect_leaves(cat, eff);
    for (const std::string& act : cat.ids("CActorAction")) {
        std::string attack, launch;
        for (const Catalog::Entry* e = cat.find("CActorAction", act); e; e = e->parent.empty() ? nullptr : cat.find("CActorAction", e->parent)) {
            if (const std::string* v = e->attr("effectAttack"); v && attack.empty()) attack = *v;
            if (const std::string* v = e->attr("effectLaunch"); v && launch.empty()) launch = *v;
        }
        static const bool kAttackOnly = std::getenv("OMC_IMPACT_ATTACK_ONLY") != nullptr;
        const bool by_attack = !attack.empty() && (attack == weapon_id || attack == eff || std::find(leaves.begin(), leaves.end(), attack) != leaves.end());
        const bool by_missile = !kAttackOnly && !launch.empty() && launch == eff;
        if (!by_attack && !by_missile) continue;
        if (accept(act)) return act;
    }
    return std::string();
}

std::optional<std::string> Catalog::weapon_impact_model_id(const std::string& weapon_id) const {
    std::string found;
    impact_action_of(*this, weapon_id, [&](const std::string& act) {
        std::string model;
        for (const XmlNode& n : resolved("CActorAction", act))
            if (n.name == "ImpactMap" && n.attr_or("index", "") == "None")
                if (const std::string* m = n.attr("Model")) model = *m;
        if (model.empty()) return false;
        replace_id_token(model, act);
        if (auto path = scalar("CModel", model, "Model"); !path || path->empty()) return false;
        found = model;
        return true;
    });
    if (found.empty()) return std::nullopt;
    return found;
}

std::string Catalog::weapon_impact_attach_methods(const std::string& weapon_id) const {
    std::string found;
    impact_action_of(*this, weapon_id, [&](const std::string& act) {
        std::string model;
        for (const XmlNode& n : resolved("CActorAction", act))
            if (n.name == "ImpactMap" && n.attr_or("index", "") == "None")
                if (const std::string* m = n.attr("Model")) model = *m;
        if (model.empty()) return false;
        replace_id_token(model, act);
        if (auto path = scalar("CModel", model, "Model"); !path || path->empty()) return false;
        for (const XmlNode& n : resolved("CActorAction", act))
            if (n.name == "ImpactAttachQuery")
                if (const std::string* m = n.attr("Methods")) found = *m;
        if (!found.empty() && found[0] == '$')
            if (const std::string* v = const_value(found)) found = *v;
        return true;
    });
    return found;
}

std::optional<std::string> Catalog::weapon_impact_reaction_id(const std::string& weapon_id, const std::string& surface) const {
    std::string found;
    impact_action_of(*this, weapon_id, [&](const std::string& act) {
        std::string none_reaction, pick;
        bool picked = false;
        for (const XmlNode& n : resolved("CActorAction", act)) {
            if (n.name != "ImpactMap") continue;
            const std::string idx = n.attr_or("index", "");
            const std::string* r = n.attr("ModelReaction");
            if (!r) continue;
            if (idx == "None") {
                none_reaction = *r;
            } else if (!surface.empty() && idx == surface && *r != "IGNORE") {
                pick = *r;
                picked = true;
            }
        }
        std::string reaction = picked ? pick : none_reaction;
        if (reaction.empty() || reaction == "IGNORE") return false;
        replace_id_token(reaction, act);
        if (auto path = scalar("CModel", reaction, "Model"); !path || path->empty()) return false;
        found = reaction;
        return true;
    });
    if (found.empty()) return std::nullopt;
    return found;
}

std::optional<std::string> Catalog::weapon_launch_model_id(const std::string& weapon_id) const {
    if (weapon_id.empty()) return std::nullopt;
    const std::string eff = weapon_effect_id(weapon_id);
    static const bool kLeafOld = std::getenv("OMC_IMPACT_LEAF_OLD") != nullptr;
    const std::vector<std::string> leaves = kLeafOld ? std::vector<std::string>{} : effect_leaves(*this, eff);
    for (const std::string& act : ids("CActorAction")) {
        std::string attack;
        for (const Entry* e = find("CActorAction", act); e && attack.empty();
             e = e->parent.empty() ? nullptr : find("CActorAction", e->parent))
            if (const std::string* v = e->attr("effectAttack")) attack = *v;
        if (attack.empty() || (attack != weapon_id && attack != eff && std::find(leaves.begin(), leaves.end(), attack) == leaves.end())) continue;
        std::string model;
        for (const XmlNode& n : resolved("CActorAction", act))
            if (n.name == "LaunchAssets")
                if (const std::string* m = n.attr("Model")) model = *m;
        if (model.empty()) continue;
        const std::string tok = "##id##";
        for (std::size_t at = model.find(tok); at != std::string::npos; at = model.find(tok, at))
            model.replace(at, tok.size(), act);
        if (auto path = scalar("CModel", model, "Model"); path && !path->empty()) return model;
    }
    return std::nullopt;
}

}
