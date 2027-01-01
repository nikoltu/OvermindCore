#include "ability_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <utility>

#include "omc/core/env_once.hpp"
#include "omc/sim/effect_shares.hpp"
#include "omc/core/xml.hpp"
#include "omc/rules/behavior_switch.hpp"
#include "omc/sim/fixed_math.hpp"

namespace omc::app {

namespace {

bool names_caster_location(const std::string& v) {
    return v == "CasterUnit" || v == "CasterPoint" || v == "SourceUnit" || v == "SourcePoint" ||
           v == "CasterUnitOrPoint" || v == "SourceUnitOrPoint";
}

void parse_search_tokens(const data::Catalog& cat, const std::string& eff, sim::EffectNode& n,
                         std::vector<std::string>& unknown) {
    const std::string sf = cat.scalar("CEffect", eff, "SearchFilters").value_or("");
    if (sf.empty()) return;
    const std::size_t semi = sf.find(';');
    const std::string halves[2] = {sf.substr(0, semi), semi == std::string::npos ? std::string() : sf.substr(semi + 1)};
    for (int h = 0; h < 2; ++h) {
        std::size_t s = 0;
        while (s < halves[h].size()) {
            std::size_t c = halves[h].find(',', s);
            if (c == std::string::npos) c = halves[h].size();
            const std::string t = halves[h].substr(s, c - s);
            s = c + 1;
            if (t.empty() || t == "-") continue;
            if (t == "Self" || t == "Player" || t == "Ally" || t == "Enemy" || t == "Neutral") continue;
            static const bool kVisOld = std::getenv("OMC_SEARCH_VISIBLE_OLD") != nullptr;
            if (t == "Visible" && !kVisOld) { n.search_visible = std::uint8_t((n.search_visible & 12u) | (h == 0 ? 1u : 2u)); continue; }
            if (t == "Destructible" && !OMC_ENV_ONCE("OMC_DESTRUCTIBLE_TARGET_OLD")) { n.search_visible |= h == 0 ? 4 : 8; continue; }
            if (t == "Missile" || t == "Dead" || t == "Hidden" || t == "Visible" || t == "Stasis" || t == "Item" ||
                t == "Destructible" || t == "RawResource" || t == "HarvestableResource" || t == "Invulnerable")
                continue;
            if (t == "Ground") { (h == 0 ? n.search_req_plane : n.search_exc_plane) |= 1; continue; }
            if (t == "Air") { (h == 0 ? n.search_req_plane : n.search_exc_plane) |= 2; continue; }
            if (const std::uint32_t bit = filter_attr_bit(t)) {
                (h == 0 ? n.search_req_attr : n.search_exc_attr) |= bit;
                continue;
            }
            unknown.push_back(t);
        }
    }
}

void unread_modification(const data::Catalog& cat, const std::string& beh, std::vector<std::string>& out,
                         std::vector<std::string>& tolerated, bool campaign) {
    static const char* const kAttrs[] = {"MoveSpeedMultiplier", "DecelerationMultiplier", "MoveSpeedMaximum",
                                         "WeaponRange", "AttackSpeedMultiplier", "LifeArmorBonus", "ShieldArmorBonus",
                                         "Food", "WeaponScanBonus"};
    static const char* const kState[] = {"Stun", "SuppressAttack", "Invulnerable", "Uncommandable", "Untargetable",
                                         "SuppressCloak", "SuppressCollision", "SuppressPassenger", "Benign", "Passive",
                                         "NoDraw", "Unselectable", "IsKiting", "Summoned", "SuppressLifeRegen",
                                         "SuppressShieldsRegen", "SuppressEnergyRegen", "Stasis", "Unstoppable"};
    static const char* const kAbilClass[] = {"CAbilAttack", "CAbilMove", "CAbilTrain", "CAbilQueue", "CAbilWarpTrain",
                                             "CAbilMorph", "CAbilMorphPlacement", "CAbilTransport", "CAbilResearch"};
    const std::size_t n_abil_class = sizeof(kAbilClass) / sizeof(kAbilClass[0]) - (OMC_ENV_ONCE("OMC_CONTAMINATE_RESEARCH_OLD") ? 1 : 0);
    auto in = [](const std::string& v, const char* const* list, std::size_t count) {
        for (std::size_t i = 0; i < count; ++i)
            if (v == list[i]) return true;
        return false;
    };
    static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    static const char* const kAttrsNew[] = {"RangedWeaponRange", "DetectArc", "RadarArc", "MoveSpeedBonus",
                                            "AccelerationBonus", "DecelerationBonus"};
    const std::size_t n_attrs = sizeof(kAttrs) / sizeof(kAttrs[0]) - (OMC_ENV_ONCE("OMC_LOCK_ON_OLD") ? 1 : 0);
    const std::size_t n_state = sizeof(kState) / sizeof(kState[0]) - (OMC_ENV_ONCE("OMC_REGEN_SUPPRESS_OLD") ? 5 : 0);
    bool has_radar = false, has_detect = false;
    for (const core::XmlNode& m : cat.resolved("CBehavior", beh))
        if (m.name == "Modification") {
            if (std::strtod(m.attr_or("Radar", "0").c_str(), nullptr) > 0.0) has_radar = true;
            if (std::strtod(m.attr_or("Detect", "0").c_str(), nullptr) > 0.0) has_detect = true;
        }
    static const bool kInertFiltersOld = std::getenv("OMC_MAGAZINE_OLD") != nullptr;
    for (const core::XmlNode& m : cat.resolved("CBehavior", beh)) {
        if (m.name != "Modification") continue;
        for (const auto& a : m.attrs)
            if (!kInertFiltersOld && ((a.first == "RadarFilters" && !has_radar) || (a.first == "DetectFilters" && !has_detect)))
                continue;
            else if (campaign && campaign_field(a.first, "", a.second, nullptr)) continue;
            else if (!in(a.first, kAttrs, n_attrs) &&
                (kBlindOld || !in(a.first, kAttrsNew, sizeof(kAttrsNew) / sizeof(kAttrsNew[0]) - (std::getenv("OMC_SPEED_BONUS_OLD") ? 3 : 0))))
                out.push_back("Modification." + a.first);
        for (const core::XmlNode& g : m.children) {
            const std::string idx = g.attr_or("index", ""), val = g.attr_or("value", "");
            if (in(g.name, kAttrs, n_attrs) || g.name == "RateMultiplierArray" ||
                g.name == "WeaponDisableArray" || g.name == "AbilLinkDisableArray")
                continue;
            if (campaign && campaign_field(g.name, idx, val, nullptr)) continue;
            if (g.name == "VitalMaxArray" && idx == "Life") continue;
            if (g.name == "DamageDealtAttributeScaled" && !OMC_ENV_ONCE("OMC_ATTR_SCALED_OLD")) continue;
            static const bool kWeaponRowOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
            if (!kWeaponRowOld && g.name == "WeaponArray") {
                bool removed = false;
                for (const core::XmlNode& mm : cat.resolved("CBehavior", beh))
                    if (mm.name == "Modification")
                        for (const core::XmlNode& w : mm.children)
                            if (w.name == "WeaponArray" && w.attr_or("removed", "") == "1") removed = true;
                if (removed) continue;
            }
            if (g.name == "StateFlags") {
                if (val == "0" || in(idx, kState, n_state)) continue;
                if (idx == "Cloak" && !OMC_ENV_ONCE("OMC_CLOAK_STATE_OLD")) continue;
                if (!kBlindOld && idx == "SuppressCombat") {
                    tolerated.push_back("Modification.StateFlags[SuppressCombat]");
                    continue;
                }
            } else if (g.name == "ModifyFlags") {
                if (val == "0" || idx == "DisableAbils" || idx == "SuppressMoving" || idx == "SuppressTurning") continue;
                if (!kBlindOld && (idx == "EnableAttack" || idx == "EnableMove")) continue;
                if (idx == "Reveal" && !std::getenv("OMC_SCAN_VISION_OLD")) continue;
            } else if (g.name == "AbilClassDisableArray") {
                if (val == "0" || in(idx, kAbilClass, n_abil_class)) continue;
            } else if (g.name == "BehaviorLinkDisableArray") {
                if (val == "SpawnLarva" || !behavior_switch_old()) continue;
            } else if (g.name == "BehaviorClassDisableArray" || g.name == "BehaviorLinkEnableArray") {
                if (!behavior_switch_old()) continue;
            }
            const std::string what = "Modification." + g.name + (idx.empty() ? std::string() : "[" + idx + "]");
            const bool soft = g.name == "AbilLinkEnableArray" || g.name == "AbilClassEnableArray" ||
                              g.name == "BehaviorLinkDisableArray" ||
                              (g.name == "StateFlags" && (idx == "SuppressDetection" || idx == "SuppressRadar"));
            (soft ? tolerated : out).push_back(what);
        }
    }
}

}

int32_t create_unit_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                         AbilityBuild& b, int depth) {
    bool precursor = false;
    for (const core::XmlNode& f : cat.resolved("CEffect", eff))
        if (f.name == "CreateFlags" && f.attr_or("index", "") == "Precursor") precursor = f.attr_or("value", "1") != "0";
    static const bool kKnockOld = std::getenv("OMC_KD8_OLD") != nullptr;
    if (precursor && !kKnockOld && b.full_tree && effect_cap_value(cat, eff, "TypeFallbackUnit") == "Target") {
        const std::size_t gaps_before = b.unbuilt.size();
        const int32_t r = build_effect_rec(cat, tb, cat.scalar("CEffect", eff, "SpawnEffect").value_or(""), b, depth + 1);
        if (r >= 0 && b.unbuilt.size() == gaps_before) return r;
        b.unbuilt.resize(gaps_before);
        sim::EffectNode n;
        n.kind = sim::EffectKind::Set;
        static const bool kPushOld = std::getenv("OMC_KD8_PUSH_OLD") != nullptr;
        double dist = 0.0, flight = 0.0;
        if (const std::string off = cat.scalar("CEffect", eff, "SpawnOffset").value_or(""); !kPushOld && !off.empty()) {
            const std::size_t comma = off.find(',');
            if (comma != std::string::npos) {
                const double ox = std::strtod(off.substr(0, comma).c_str(), nullptr);
                const double oy = std::strtod(off.substr(comma + 1).c_str(), nullptr);
                dist = sim::fixed_math_old()
                           ? std::sqrt(ox * ox + oy * oy)
                           : sim::fixed_length(sim::Fixed::from_double(ox), sim::Fixed::from_double(oy)).to_double();
            }
            const std::string se = cat.scalar("CEffect", eff, "SpawnEffect").value_or("");
            std::vector<std::string> parts{se};
            if (cat.effect_subclass(se) == "Set")
                for (const std::string& c : cat.effect_set_children(se)) parts.push_back(c);
            for (const std::string& part : parts) {
                if (cat.effect_subclass(part) != "LaunchMissile") continue;
                for (const core::XmlNode& mv : cat.resolved("CEffect", part)) {
                    if (mv.name != "Movers") continue;
                    for (const core::XmlNode& ph : cat.resolved("CMover", mv.attr_or("Link", "")))
                        if (ph.name == "MotionPhases")
                            for (const core::XmlNode& c : ph.children)
                                if (c.name == "FlightTime") flight = std::strtod(c.attr_or("value", "0").c_str(), nullptr);
                }
            }
        }
        if (dist > 0.0 && flight > 0.0) {
            n.kind = sim::EffectKind::Force;
            n.amount = sim::Fixed::from_double(dist);
            n.duration = sim::Fixed::from_double(flight);
        } else {
            b.tolerated.push_back("Knockback " + eff + " (target not moved)");
        }
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (precursor) return build_effect_rec(cat, tb, cat.scalar("CEffect", eff, "SpawnEffect").value_or(""), b, depth + 1);
    if (!b.full_tree) return -1;
    const std::string unit = cat.scalar("CEffect", eff, "SpawnUnit").value_or("");
    if (unit.empty() || !cat.find("CUnit", unit)) return -1;
    sim::EffectNode n;
    n.kind = sim::EffectKind::CreateUnit;
    n.spawn_count = std::max(1, int(cat.scalar_num("CEffect", eff, "SpawnCount").value_or(1)));
    n.spawn_neutral = effect_cap_value(cat, eff, "SpawnOwner") == "Neutral";
    static const bool kSpawnOwnerOld = std::getenv("OMC_SPAWN_OWNER_OLD") != nullptr;
    if (!kSpawnOwnerOld) {
        const std::string so = effect_cap_value(cat, eff, "SpawnOwner");
        n.spawn_owner_target = so == "Target" || so == "TargetUnit";
    }
    n.area_at_source = names_caster_location(effect_cap_value(cat, eff, "WhichLocation"));
    n.spawn_exact = true;
    if (tb.weapon_tree && !std::getenv("OMC_LURKER_SPINE_OLD") && effect_cap_value(cat, eff, "WhichLocation") == "TargetPoint") {
        const std::string se = cat.scalar("CEffect", eff, "SpawnEffect").value_or("");
        std::vector<std::string> parts{se};
        if (cat.effect_subclass(se) == "Set")
            for (const std::string& c : cat.effect_set_children(se)) parts.push_back(c);
        for (const std::string& part : parts) {
            if (cat.effect_subclass(part) != "Damage" || !cat.effect_flag_set(part, "Kill")) continue;
            const std::string at = effect_cap_value(cat, part, "ImpactLocation");
            if ((at.empty() || at == "TargetUnit") && cat.scalar("CEffect", part, "Death").value_or("") == "Remove")
                n.spawn_transient = true;
        }
    }
    static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    if (!kBlindOld) n.area_at_holder = effect_cap_value(cat, eff, "WhichLocation").rfind("Source", 0) == 0;
    if (const std::string se = cat.scalar("CEffect", eff, "SpawnEffect").value_or(""); !se.empty()) {
        n.initial = build_effect_rec(cat, tb, se, b, depth + 1);
        if (n.initial < 0) return -1;
    }
    if (!kBlindOld) {
        std::vector<int32_t> own;
        for (const std::string& ub : cat.array_links("CUnit", unit, "BehaviorArray")) {
            const auto ubb = ub.empty() ? std::nullopt : cat.behavior_buff(ub);
            if (!ubb || ubb->final_effect.empty()) continue;
            sim::EffectNode k;
            k.kind = sim::EffectKind::ApplyBehavior;
            k.behavior_tag = behavior_id_hash(ub);
            k.duration = sim::Fixed::from_double(ubb->duration);
            k.beh_self_caster = true;
            k.final_effect = build_effect_rec(cat, tb, ubb->final_effect, b, depth + 1);
            if (k.final_effect < 0) return -1;
            for (const std::string& vid : cat.array_links("CBehavior", ub, "DisableValidatorArray")) {
                const int r = compile_validator(cat, tb, vid, k.beh_disable_ops, 0, false);
                if (r < 0) return -1;
                k.beh_disable_roots.push_back(std::uint16_t(r));
            }
            b.tree.push_back(std::move(k));
            own.push_back(int32_t(b.tree.size()) - 1);
        }
        if (!own.empty()) {
            if (n.initial >= 0) own.insert(own.begin(), n.initial);
            sim::EffectNode both;
            both.kind = sim::EffectKind::Set;
            both.children = own;
            b.tree.push_back(std::move(both));
            n.initial = int32_t(b.tree.size()) - 1;
        }
    }
    static const bool kSelectOld = std::getenv("OMC_SELECT_SPAWN_OLD") != nullptr;
    if (!kSelectOld && effect_cap_value(cat, eff, "SelectUnit") == "Caster") n.spawn_select_caster = true;
    for (const core::XmlNode& f : cat.resolved("CEffect", eff))
        if (f.name == "CreateFlags" && f.attr_or("value", "1") != "0") {
            const std::string ix = f.attr_or("index", "");
            if (ix == "SelectControlGroups" && n.spawn_select_caster) {
                n.spawn_select_groups = true;
                continue;
            }
            if (ix == "SetFacing" && !OMC_ENV_ONCE("OMC_SPAWN_FACE_CASTER_OLD") && n.area_at_source) {
                n.spawn_face_source = true;
                continue;
            }
            if (ix == "SetFacing" && tb.weapon_tree && !std::getenv("OMC_BROOD_ESCORT_OLD")) {
                n.spawn_face_source = true;
                continue;
            }
            if (ix == "SetFacing" && tb.ability_tree) {
                n.spawn_face_source = true;
                continue;
            }
            if (ix == "SetFacing" || ix == "SetRallyPoint") b.unbuilt.push_back("CreateFlags " + ix + " on " + eff);
        }
    if (const std::string v = cat.scalar("CEffect", eff, "SpawnOffset").value_or(""); !v.empty() && v != "0,0") {
        static const bool kOffsetOld = std::getenv("OMC_SPAWN_OFFSET_OLD") != nullptr;
        const std::size_t comma = v.find(',');
        if (kOffsetOld || comma == std::string::npos) {
            b.unbuilt.push_back("SpawnOffset on " + eff);
        } else {
            n.spawn_off_x = sim::Fixed::from_double(std::strtod(v.substr(0, comma).c_str(), nullptr));
            n.spawn_off_y = sim::Fixed::from_double(std::strtod(v.substr(comma + 1).c_str(), nullptr));
        }
    }
    b.tree.push_back(std::move(n));
    b.tree_spawns.emplace_back(int32_t(b.tree.size()) - 1, unit);
    return int32_t(b.tree.size()) - 1;
}

int32_t launch_missile_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                            AbilityBuild& b, int depth) {
    const std::string impact = cat.scalar("CEffect", eff, "ImpactEffect").value_or("");
    int32_t child = -1;
    sim::EffectRef missile_interrupt = sim::kNoEffect;
    sim::EffectRef missile_launch = sim::kNoEffect;
    sim::EffectRef missile_launch_fx = sim::kNoEffect;
    static const bool kSwoopOld = std::getenv("OMC_LOCUST_SWOOP_OLD") != nullptr;
    const bool swoop = tb.weapon_tree && !kSwoopOld && b.full_tree;
    if (!impact.empty()) {
        child = build_effect_rec(cat, tb, impact, b, depth + 1);
        if (child < 0) return -1;
    }
    if (b.full_tree) {
        if (const std::string fin = cat.scalar("CEffect", eff, "FinishEffect").value_or(""); !fin.empty()) {
            const int32_t fk = build_effect_rec(cat, tb, fin, b, depth + 1);
            if (fk < 0) return -1;
            if (child < 0) {
                child = fk;
            } else {
                sim::EffectNode both;
                both.kind = sim::EffectKind::Set;
                both.children = {child, fk};
                b.tree.push_back(std::move(both));
                child = int32_t(b.tree.size()) - 1;
            }
        }
        static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
        for (const char* fld : {"LaunchEffect", "InterruptEffect"})
            if (const std::string v = cat.scalar("CEffect", eff, fld).value_or(""); !v.empty()) {
                if (!kBlindOld && std::string(fld) == "InterruptEffect") {
                    missile_interrupt = build_effect_rec(cat, tb, v, b, depth + 1);
                    if (missile_interrupt < 0) return -1;
                    continue;
                }
                if (swoop && std::string(fld) == "LaunchEffect") {
                    missile_launch_fx = build_effect_rec(cat, tb, v, b, depth + 1);
                    if (missile_launch_fx < 0) return -1;
                    continue;
                }
                static const bool kLaunchOld = std::getenv("OMC_LAUNCH_EFFECT_OLD") != nullptr;
                if (!kLaunchOld && !kBlindOld && std::string(fld) == "LaunchEffect") {
                    TreeBuild launch = tb;
                    launch.launch_effect = true;
                    missile_launch = build_effect_rec(cat, launch, v, b, depth + 1);
                    if (missile_launch < 0) return -1;
                    continue;
                }
                b.unbuilt.push_back(std::string(fld) + " " + v + " on " + eff);
            }
    }
    std::optional<double> speed = cat.effect_missile_speed(eff);
    double ammo_accel = 0.0;
    static const bool kBlindMoverOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    if (!kBlindMoverOld && b.full_tree)
        if (const auto movers = cat.effect_missile_movers(eff); !movers.empty()) ammo_accel = movers.front().accel;
    double ballistic = 0.0;
    static const bool kBallisticOld = std::getenv("OMC_SPAWN_OFFSET_OLD") != nullptr;
    if ((!speed || *speed <= 0.0) && !kBallisticOld && b.full_tree)
        for (const core::XmlNode& mv : cat.resolved("CEffect", eff)) {
            if (mv.name != "Movers") continue;
            const std::string link = mv.attr_or("Link", "");
            if (link.empty()) continue;
            for (const core::XmlNode& ph : cat.resolved("CMover", link)) {
                if (ph.name != "MotionPhases") continue;
                bool lob = false;
                double ft = 0.0;
                for (const core::XmlNode& c : ph.children) {
                    if (c.name == "Driver" && c.attr_or("value", "") == "Ballistic") lob = true;
                    if (c.name == "FlightTime") ft = std::strtod(c.attr_or("value", "0").c_str(), nullptr);
                }
                if (lob && ft > 0.0) ballistic = ft;
            }
        }
    if ((!speed || *speed <= 0.0) && ballistic <= 0.0) return child;
    sim::EffectNode n;
    n.kind = sim::EffectKind::LaunchMissile;
    n.missile_flight = sim::Fixed::from_double(ballistic);
    n.impact = child;
    n.missile_interrupt = missile_interrupt;
    n.missile_launch = missile_launch;
    n.missile_launch_fx = missile_launch_fx;
    static const bool kEscortOld = std::getenv("OMC_BROOD_ESCORT_OLD") != nullptr;
    if (swoop && (!kEscortOld || cat.scalar("CEffect", eff, "DeathType").value_or("") == "Unknown")) {
        std::string au = cat.scalar("CEffect", eff, "AmmoUnit").value_or("");
        if (const std::size_t at = au.find("##id##"); at != std::string::npos) au.replace(at, 6, eff);
        if (au.empty()) au = eff + "Weapon";
        bool launch_where = false;
        for (const core::XmlNode& x : cat.resolved("CEffect", eff))
            if (x.name == "LaunchLocation") {
                const std::string v = x.attr_or("Value", "");
                launch_where = kEscortOld || (v != "CasterUnit" && v != "SourceUnit");
            }
        n.missile_carry_source = !cat.find("CUnit", au) && !launch_where;
    }
    n.missile_speed = sim::Fixed::from_double(speed ? *speed : 0.0);
    n.missile_accel = sim::Fixed::from_double(ammo_accel);
    static const bool kStartSpeedOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
    if (!kStartSpeedOld && ammo_accel > 0.0)
        n.missile_start_speed = sim::Fixed::from_double(cat.effect_missile_movers(eff).front().speed);
    if (b.full_tree)
        if (const auto movers = cat.effect_missile_movers(eff); !movers.empty() && movers.front().phased) {
            const auto& g = movers.front();
            n.missile_pre = sim::Fixed::from_double(g.pre_time);
            n.missile_speed = sim::Fixed::from_double(g.g_max > 0.0 ? g.g_max : g.g_speed);
            n.missile_accel = sim::Fixed::from_double(g.g_accel);
            n.missile_start_speed = sim::Fixed::from_double(g.g_speed);
        }
    auto loc = [&](const char* fld, std::uint8_t def) {
        std::uint8_t out = def;
        for (const core::XmlNode& x : cat.resolved("CEffect", eff)) {
            if (x.name != fld) continue;
            const std::string* v = x.attr("Value");
            if (!v) continue;
            if (*v == "SourceUnit") out = 0;
            else if (*v == "SourcePoint") out = 1;
            else if (*v == "TargetUnit") out = 2;
            else if (*v == "TargetPoint") out = 3;
        }
        return out;
    };
    n.missile_launch_loc = loc("LaunchLocation", 0);
    n.missile_impact_loc = loc("ImpactLocation", 2);
    auto off_z = [&](const char* fld) {
        const auto s = cat.scalar("CEffect", eff, fld);
        if (!s || s->empty()) return sim::Fixed();
        const std::size_t c1 = s->find(','), c2 = c1 == std::string::npos ? c1 : s->find(',', c1 + 1);
        if (c2 == std::string::npos) return sim::Fixed();
        return sim::Fixed::from_double(std::strtod(s->c_str() + c2 + 1, nullptr));
    };
    n.missile_never_instant = b.full_tree;
    n.missile_drop = !cat.scalar("CEffect", eff, "PlaceholderUnit").value_or("").empty();
    n.missile_launch_z = off_z("LaunchOffset");
    n.missile_impact_z = off_z("ImpactOffset");
    b.tree.push_back(std::move(n));
    return int32_t(b.tree.size()) - 1;
}

int32_t enum_area_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                       AbilityBuild& b, int depth) {
    auto ea = cat.effect_enum_area(eff);
    if (!ea) return tb.ability_tree && search_without_child(cat, eff) ? nothing_node(b) : -1;
    const int32_t child = build_effect_rec(cat, tb, ea->child, b, depth + 1);
    if (child < 0) return -1;
    sim::EffectNode n;
    n.kind = sim::EffectKind::EnumArea;
    n.radius = sim::Fixed::from_double(ea->radius);
    n.search_max_count = ea->max_count;
    n.search_exclude_target = ea->exclude_target;
    n.search_affiliation = cat.effect_search_affiliation(eff);
    n.search_exclude_structure = cat.effect_search_excludes_structure(eff);
    n.search_visible = cat.effect_search_rocks(eff);
    if (b.full_tree) {
        std::vector<std::string> unknown;
        parse_search_tokens(cat, eff, n, unknown);
        for (const std::string& t : unknown) b.unbuilt.push_back("SearchFilters " + t + " on " + eff);
        n.area_at_source = names_caster_location(effect_cap_value(cat, eff, "ImpactLocation"));
        static const bool kIncludeOld = std::getenv("OMC_LURKER_SPINE_OLD") != nullptr;
        for (const core::XmlNode& a : cat.resolved("CEffect", eff)) {
            if (a.name != "IncludeArray" || kIncludeOld) continue;
            const std::string* fx = a.attr("Effect");
            if (tb.weapon_tree && fx && !fx->empty() && a.attr_or("Value", "") == "Target") {
                n.search_include_frames.push_back(behavior_id_hash(*fx));
                b.frame_refs.push_back(n.search_include_frames.back());
            } else {
                b.unbuilt.push_back("IncludeArray on " + eff);
            }
        }
        n.radius_bonus = sim::Fixed::from_double(area_radius_bonus(cat, eff));
        int rows = 0;
        for (const core::XmlNode& a : cat.resolved("CEffect", eff)) {
            if (a.name != "AreaArray") continue;
            if (!a.attr("index")) ++rows;
            for (const char* fld : {"RadiusBonus", "Arc", "Validator"})
                if (const std::string* v = a.attr(fld);
                    v && !v->empty() && *v != "0" && *v != "360" && (area_growth_old() || fld != std::string("RadiusBonus")))
                    b.unbuilt.push_back(std::string("AreaArray.") + fld + " on " + eff);
        }
        static const bool kRowsOld = std::getenv("OMC_AREA_ROWS_OLD") != nullptr;
        if (!kRowsOld && n.search_max_count == 0)
            n.search_max_count = int32_t(cat.scalar_num("CEffect", eff, "MaxCount").value_or(0));
        bool sorted = false;
        static const bool kSortsOld = std::getenv("OMC_TARGET_SORTS_OLD") != nullptr;
        for (const core::XmlNode& a : cat.resolved("CEffect", eff)) {
            if (a.name != "TargetSorts") continue;
            sorted = true;
            if (kSortsOld) continue;
            for (const core::XmlNode& sa : a.children) {
                if (sa.name != "SortArray") continue;
                const std::string sid = sa.attr_or("value", "");
                const data::Catalog::Entry* se = sid.empty() ? nullptr : cat.find("CTargetSort", sid);
                sim::EffectNode::SearchSort key;
                key.descending = cat.scalar("CTargetSort", sid, "Descending").value_or("0") != "0";
                bool known = se != nullptr;
                if (known && se->tag == "CTargetSortDistance") {
                    key.kind = 2;
                    const std::string wl = cat.scalar("CTargetSort", sid, "WhichLocation").value_or("");
                    if (!wl.empty() && wl != "CasterUnit" && wl != "CasterPoint" && wl != "SourceUnit" && wl != "SourcePoint")
                        known = false;
                } else if (known && se->tag == "CTargetSortPriority") {
                    key.kind = 1;
                } else if (known && se->tag == "CTargetSortValidator") {
                    key.kind = 0;
                    const int r = compile_validator(cat, tb, cat.scalar("CTargetSort", sid, "Validator").value_or(""), n.sort_ops, 0, false);
                    if (r < 0) known = false;
                    else key.root = std::uint16_t(r);
                } else {
                    known = false;
                }
                if (known) n.search_sorts.push_back(key);
                else b.tolerated.push_back("TargetSort " + sid + " on " + eff);
            }
        }
        static const bool kLeastOld = std::getenv("OMC_SEARCH_MINIMUM_OLD") != nullptr;
        if (const int32_t least = int32_t(cat.scalar_num("CEffect", eff, "MinCount").value_or(0)); least > 1) {
            if (kLeastOld || !tb.reads_effect_fields() || rows > 1) b.tolerated.push_back("MinCount on " + eff);
            else n.search_min_count = least;
            b.campaign_part = b.campaign_part || n.search_min_count > 0;
        }
        if (rows > 1 && !kRowsOld && (!sorted || !kSortsOld)) {
            struct Row { std::string effect; double radius = 0; int max_count = 0; bool removed = false; double bonus = 0; };
            std::map<long, Row> slots;
            long counter = 0;
            for (const core::XmlNode& a : cat.resolved("CEffect", eff)) {
                if (a.name != "AreaArray") continue;
                long idx = counter++;
                if (const std::string* ix = a.attr("index"); ix && !ix->empty()) {
                    idx = std::strtol(ix->c_str(), nullptr, 10);
                    counter = idx + 1;
                }
                Row& r = slots[idx];
                if (a.attr_or("removed", "0") != "0") {
                    r = Row{};
                    r.removed = true;
                    continue;
                }
                if (const std::string* v = a.attr("Effect")) r.effect = *v;
                if (const std::string* v = a.attr("Radius")) r.radius = std::strtod(v->c_str(), nullptr);
                if (const std::string* v = a.attr("MaxCount")) r.max_count = std::atoi(v->c_str());
                if (const std::string* v = a.attr("RadiusBonus"); v && !area_growth_old()) r.bonus = std::strtod(v->c_str(), nullptr);
            }
            std::vector<int32_t> kids;
            for (const auto& [idx, r] : slots) {
                if (r.removed || r.effect.empty()) continue;
                if (idx == 0) {
                    kids.push_back(-1);
                    continue;
                }
                const int32_t rc = build_effect_rec(cat, tb, r.effect, b, depth + 1);
                if (rc < 0) return -1;
                sim::EffectNode rn = n;
                rn.radius = sim::Fixed::from_double(r.radius);
                rn.radius_bonus = sim::Fixed::from_double(r.bonus);
                rn.search_max_count = r.max_count > 0 ? r.max_count
                                                      : int32_t(cat.scalar_num("CEffect", eff, "MaxCount").value_or(0));
                rn.children = {rc};
                b.tree.push_back(std::move(rn));
                kids.push_back(int32_t(b.tree.size()) - 1);
            }
            n.children = {child};
            b.tree.push_back(std::move(n));
            const int32_t first = int32_t(b.tree.size()) - 1;
            for (int32_t& k : kids)
                if (k < 0) k = first;
            sim::EffectNode set;
            set.kind = sim::EffectKind::Set;
            set.children = std::move(kids);
            b.tree.push_back(std::move(set));
            return int32_t(b.tree.size()) - 1;
        }
        if (rows > 1) b.unbuilt.push_back("AreaArray rows > 1 on " + eff);
    }
    n.children = {child};
    b.tree.push_back(std::move(n));
    return int32_t(b.tree.size()) - 1;
}

int32_t create_persistent_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                               AbilityBuild& b, int depth) {
    static const bool kSpineOld = std::getenv("OMC_LURKER_SPINE_OLD") != nullptr;
    const bool spine = tb.weapon_tree && !kSpineOld && b.full_tree && persistent_steps_from_source(cat, eff);
    decltype(cat.effect_persistent(eff)) per;
    if (!spine && !(tb.ability_tree && b.full_tree && field_filters(cat, eff))) per = cat.effect_persistent(eff);
    const std::size_t first_child = b.tree.size();
    sim::EffectNode n;
    n.kind = sim::EffectKind::CreatePersistent;
    if (per) {
        n.radius = sim::Fixed::from_double(per->radius);
        n.period = sim::Fixed::from_double(per->period);
        n.period_count = per->count;
        n.amount = sim::Fixed::from_double(per->amount);
        n.persist_affiliation = per->affiliation;
        n.persist_excludes_structure = per->excludes_structure;
        n.persist_rocks = per->rocks;
    } else {
        const auto pp = cat.array_links("CEffect", eff, "PeriodicPeriodArray");
        if (!pp.empty() && !pp[0].empty()) n.period = sim::Fixed::from_double(std::strtod(pp[0].c_str(), nullptr));
        else if (auto p0 = cat.scalar_num("CEffect", eff, "Period")) n.period = sim::Fixed::from_double(*p0);
        n.period_count = int32_t(cat.scalar_num("CEffect", eff, "PeriodCount").value_or(0));
    }
    if (auto idl = cat.scalar_num("CEffect", eff, "InitialDelay"); idl && *idl > 0)
        n.persist_initial_delay = sim::Fixed::from_double(*idl);
    if (auto ed = cat.scalar_num("CEffect", eff, "ExpireDelay"); ed && *ed > 0)
        n.persist_expire_delay = sim::Fixed::from_double(*ed);
    if (const std::string pv = cat.scalar("CEffect", eff, "PeriodicValidator").value_or(""); !pv.empty()) {
        const int r = compile_validator(cat, tb, pv, n.validators, 0, false);
        if (r >= 0) n.periodic_validator_roots.push_back(std::uint16_t(r));
    }
    static const bool countless_old = std::getenv("OMC_PERSIST_COUNTLESS_PERIODIC") != nullptr;
    const bool countless_timer = b.full_tree && !countless_old && !per && n.period_count <= 0 &&
                                 n.persist_expire_delay.raw() > 0 &&
                                 !cat.scalar("CEffect", eff, "ExpireEffect").value_or("").empty();
    for (const std::string& pe : cat.array_links("CEffect", eff, "PeriodicEffectArray")) {
        if (pe.empty() || countless_timer) continue;
        std::string leaf = pe;
        if (auto ea = cat.effect_enum_area(pe); ea && !(b.full_tree && !per)) {
            leaf = ea->child;
            if (cat.scalar_num("CEffect", pe, "MinCount").value_or(0) > 1) b.tolerated.push_back("MinCount on " + pe);
            if (b.full_tree) n.radius_bonus = sim::Fixed::from_double(area_radius_bonus(cat, pe));
        }
        const int32_t k = build_effect_rec(cat, tb, leaf, b, depth + 1);
        if (k < 0) return -1;
        n.periodic = k;
        break;
    }
    auto edge = [&](const char* field, sim::EffectRef& slot) -> bool {
        const std::string id = cat.scalar("CEffect", eff, field).value_or("");
        if (id.empty()) return true;
        const int32_t k = build_effect_rec(cat, tb, id, b, depth + 1);
        if (k < 0) return false;
        slot = k;
        return true;
    };
    if (!edge("InitialEffect", n.initial) || !edge("ExpireEffect", n.expire) || !edge("FinalEffect", n.final_effect))
        return -1;
    const bool until_destroyed = tb.until_destroyed && cat.effect_flag_set(eff, "PersistUntilDestroyed");
    if (!per && n.initial < 0 && n.expire < 0 && n.final_effect < 0 && !(b.full_tree && n.periodic >= 0) && !until_destroyed) {
        static const bool kRevealOld = std::getenv("OMC_REGEN_SUPPRESS_OLD") != nullptr;
        if (kRevealOld || !b.full_tree || !cat.scalar_num("CEffect", eff, "RevealRadius")) return -1;
        static const bool kScanVisionOld = std::getenv("OMC_SCAN_VISION_OLD") != nullptr;
        if (kScanVisionOld) {
            b.tolerated.push_back("RevealRadius on " + eff);
            sim::EffectNode nn;
            nn.kind = sim::EffectKind::Set;
            b.tree.push_back(std::move(nn));
            return int32_t(b.tree.size()) - 1;
        }
        sim::EffectNode nn;
        nn.kind = sim::EffectKind::Reveal;
        nn.radius = sim::Fixed::from_double(cat.scalar_num("CEffect", eff, "RevealRadius").value_or(0.0));
        nn.duration = sim::Fixed::from_double(cat.scalar_num("CEffect", eff, "ExpireDelay").value_or(0.0));
        for (const core::XmlNode& rf : cat.resolved("CEffect", eff))
            if (rf.name == "RevealFlags" && rf.attr_or("index", "") == "Detect") nn.reveal_detect = rf.attr_or("value", "1") != "0";
        nn.reveal_follow = effect_cap_value(cat, eff, "WhichLocation") == "TargetUnit";
        b.tree.push_back(std::move(nn));
        return int32_t(b.tree.size()) - 1;
    }
    n.persist_channeled = cat.effect_flag_set(eff, "Channeled");
    n.persist_of_weapon = tb.weapon_tree || tb.weapon_tag != 0 || tb.effect_fields;
    static const bool kLockOnOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
    n.persist_wait_first = !kLockOnOld && b.full_tree && !per && n.initial < 0 && n.periodic >= 0 && n.period.raw() > 0 &&
                           n.period_count > 0 && !n.periodic_validator_roots.empty();
    if (b.full_tree) {
        const std::string where = effect_cap_value(cat, eff, "WhichLocation");
        if (where == "TargetUnit") n.persist_follow_target = true;
        else if (where == "CasterUnit" || where == "SourceUnit") n.persist_follow_source = true;
        else if (spine && where == "SourcePoint") n.persist_caster_point = true;
        else if (where == "CasterPoint" && !std::getenv("OMC_REGEN_SUPPRESS_OLD")) n.persist_caster_point = true;
        else if (!where.empty() && where != "TargetPoint" && where != "TargetUnitOrPoint")
            b.unbuilt.push_back("WhichLocation " + where + " on " + eff);
        std::string first;
        bool varies = false;
        for (const std::string& pe : cat.array_links("CEffect", eff, "PeriodicEffectArray")) {
            if (pe.empty()) continue;
            if (first.empty()) first = pe;
            else if (pe != first) { varies = true; break; }
        }
        static const bool kRegenOld = std::getenv("OMC_REGEN_SUPPRESS_OLD") != nullptr;
        if (varies && kRegenOld) b.unbuilt.push_back("PeriodicEffectArray varies on " + eff);
        if (varies && !kRegenOld) {
            for (const std::string& pe : cat.array_links("CEffect", eff, "PeriodicEffectArray")) {
                const int32_t k = build_effect_rec(cat, tb, pe, b, depth + 1);
                if (k < 0) return -1;
                n.periodic_seq.push_back(k);
            }
            for (const std::string& pp : cat.array_links("CEffect", eff, "PeriodicPeriodArray"))
                n.period_seq.push_back(sim::Fixed::from_double(std::strtod(pp.c_str(), nullptr)));
            if (n.periodic_seq.empty() || n.period_seq.empty()) return -1;
            n.periodic = n.periodic_seq.front();
            n.period = n.period_seq.front();
            n.persist_wait_first = true;
        }
        static const bool kBlindCpOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
        if (!kBlindCpOld && n.period_count <= 0 && cat.effect_flag_set(eff, "PersistUntilDestroyed") &&
            (!n.periodic_validator_roots.empty() || n.persist_follow_target))
            n.period_count = 1 << 28;
        if (until_destroyed && n.period_count <= 0) n.period_count = 1 << 28;
        if (n.periodic >= 0 && n.period_count <= 0) b.unbuilt.push_back("PeriodCount absent on " + eff);
        n.persist_offsets_repeat = !spine && tb.ability_tree;
        if (spine || n.persist_offsets_repeat) {
            for (const std::string& off : cat.array_links("CEffect", eff, "PeriodicOffsetArray")) {
                const std::size_t c = off.find(',');
                const double ox = std::strtod(off.c_str(), nullptr);
                const double oy = c == std::string::npos ? 0.0 : std::strtod(off.c_str() + c + 1, nullptr);
                n.persist_offsets.emplace_back(sim::Fixed::from_double(-oy), sim::Fixed::from_double(-ox));
            }
            if (n.persist_offsets.empty()) n.persist_offsets_repeat = false;
        }
        if (spine || n.persist_offsets_repeat) {
            if (n.period_seq.empty())
                for (const std::string& pp : cat.array_links("CEffect", eff, "PeriodicPeriodArray"))
                    n.period_seq.push_back(sim::Fixed::from_double(std::strtod(pp.c_str(), nullptr)));
            if (n.period_seq.empty()) n.period_seq.push_back(n.period);
            n.period = n.period_seq.front();
        } else if (!cat.array_links("CEffect", eff, "PeriodicOffsetArray").empty()) {
            b.unbuilt.push_back("PeriodicOffsetArray on " + eff);
        }
    }
    n.persist_src = behavior_id_hash(eff);
    if (tb.reads_effect_fields() && read_edge_shifts(cat, eff, n)) b.campaign_part = true;
    if (tb.ability_tree) read_period_steps(cat, eff, n, b);
    if (tb.ability_tree) keep_frames(b, first_child, n);
    b.tree.push_back(std::move(n));
    return int32_t(b.tree.size()) - 1;
}

namespace {

void read_damage_rings_old(const data::Catalog& cat, const std::string& eff, sim::EffectNode& n) {
    for (const core::XmlNode& r : cat.resolved("CEffect", eff)) {
        if (r.name == "AreaArray" && r.attr_or("removed", "") == "1" && !OMC_ENV_ONCE("OMC_DAMAGE_AREA_FILTERS_OLD")) {
            const std::size_t k = std::size_t(std::strtoul(r.attr_or("index", "0").c_str(), nullptr, 10));
            if (k < n.area_ring_count) {
                for (std::size_t j = k; j + 1 < n.area_ring_count; ++j) {
                    n.area_ring_r[j] = n.area_ring_r[j + 1];
                    n.area_ring_frac[j] = n.area_ring_frac[j + 1];
                }
                --n.area_ring_count;
            }
        } else if (r.name == "AreaArray" && n.area_ring_count < 3) {
            const std::string rad = r.attr_or("Radius", "");
            if (rad.empty()) continue;
            n.area_ring_r[n.area_ring_count] = sim::Fixed::from_double(std::strtod(rad.c_str(), nullptr));
            const std::string fr = r.attr_or("Fraction", "1");
            n.area_ring_frac[n.area_ring_count] = sim::Fixed::from_double(std::strtod(fr.c_str(), nullptr));
            ++n.area_ring_count;
        }
    }
}

void read_damage_rings(const data::Catalog& cat, const std::string& eff, sim::EffectNode& n) {
    if (OMC_ENV_ONCE("OMC_DAMAGE_AREA_ROWS_OLD")) return read_damage_rings_old(cat, eff, n);
    struct Ring {
        sim::Fixed radius, part{sim::Fixed::from_int(1)};
    };
    std::map<long, Ring> rows;
    long next = 0;
    for (const core::XmlNode& r : cat.resolved("CEffect", eff)) {
        if (r.name != "AreaArray") continue;
        const std::string ix = r.attr_or("index", "");
        const long at = ix.empty() ? next : std::strtol(ix.c_str(), nullptr, 10);
        next = std::max(next, at + 1);
        if (r.attr_or("removed", "0") != "0") {
            rows.erase(at);
            continue;
        }
        Ring& row = rows[at];
        if (const std::string v = r.attr_or("Radius", ""); !v.empty()) row.radius = sim::Fixed::from_double(std::strtod(v.c_str(), nullptr));
        if (const std::string v = r.attr_or("Fraction", ""); !v.empty()) row.part = sim::Fixed::from_double(std::strtod(v.c_str(), nullptr));
    }
    for (const auto& [at, row] : rows) {
        if (row.radius.raw() <= 0 || n.area_ring_count >= 3) continue;
        n.area_ring_r[n.area_ring_count] = row.radius;
        n.area_ring_frac[n.area_ring_count] = row.part;
        ++n.area_ring_count;
    }
}

void read_attribute_bonuses(const data::Catalog& cat, const std::string& eff, sim::EffectNode& n) {
    std::vector<std::pair<std::uint32_t, sim::Fixed>> rows;
    for (const core::XmlNode& r : cat.resolved("CEffect", eff)) {
        if (r.name != "AttributeBonus") continue;
        const std::uint32_t bit = filter_attr_bit(r.attr_or("index", ""));
        const std::string v = r.attr_or("value", "");
        if (!bit || v.empty()) continue;
        rows.erase(std::remove_if(rows.begin(), rows.end(), [bit](const auto& e) { return e.first == bit; }), rows.end());
        rows.emplace_back(bit, sim::Fixed::from_double(std::strtod(v.c_str(), nullptr)));
    }
    if (rows.empty()) return;
    n.wpn_bonus_attr = rows.back().first;
    n.wpn_bonus_amount = rows.back().second;
    rows.pop_back();
    if (!OMC_ENV_ONCE("OMC_ATTRIBUTE_BONUSES_OLD")) n.other_bonuses = std::move(rows);
}

}

int32_t damage_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff, AbilityBuild& b) {
    auto d = cat.effect_damage(eff);
    const double sb = cat.scalar_num("CEffect", eff, "ShieldBonus").value_or(0.0);
    bool kill = false;
    for (const core::XmlNode& f : cat.resolved("CEffect", eff))
        if (f.name == "Flags" && f.attr_or("index", "") == "Kill" && f.attr_or("value", "1") != "0") kill = true;
    double frac_cur[3] = {0, 0, 0}, frac_max[3] = {0, 0, 0};
    bool unread_payload = false;
    sim::EffectNode n;
    if (b.full_tree)
        for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
            const double v = std::strtod(f.attr_or("value", "0").c_str(), nullptr);
            const bool of_max = f.name == "VitalFractionMax" && tb.ability_tree;
            if (f.name == "VitalFractionCurrent" || of_max) {
                const std::string ix = f.attr_or("index", "");
                const int k = ix == "Life" ? 0 : ix == "Shields" ? 1 : ix == "Energy" ? 2 : -1;
                if (k >= 0) (of_max ? frac_max : frac_cur)[k] = v;
            } else if (f.name == "LeechFraction" && tb.ability_tree && read_leech(f.attr_or("index", ""), v, n)) {
                continue;
            } else if ((f.name == "VitalFractionMax" || f.name == "VitalBonus" || f.name == "LeechFraction") && v != 0) {
                unread_payload = true;
                b.unbuilt.push_back(f.name + " on " + eff);
            }
        }
    const bool has_frac = frac_cur[0] != 0 || frac_cur[1] != 0 || frac_cur[2] != 0 ||
                          frac_max[0] != 0 || frac_max[1] != 0 || frac_max[2] != 0;
    if (!d && sb <= 0.0 && !kill && !has_frac && !unread_payload) {
        static const bool kBlindDummyOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
        if (cat.effect_flag_set(eff, "Notification") || (!kBlindDummyOld && b.full_tree)) {
            sim::EffectNode nn;
            nn.kind = sim::EffectKind::Set;
            b.tree.push_back(std::move(nn));
            return int32_t(b.tree.size()) - 1;
        }
        return -1;
    }
    n.kind = sim::EffectKind::Damage;
    n.damage_kill = kill;
    if (kill && (tb.weapon_tree || tb.launch_effect))
        n.kill_source = names_caster_location(effect_cap_value(cat, eff, "ImpactLocation"));
    static const bool kKillAtOld = std::getenv("OMC_DISGUISE_OLD") != nullptr;
    if (kill && !tb.weapon_tree && !kKillAtOld && b.full_tree) {
        const std::string at = effect_cap_value(cat, eff, "ImpactLocation");
        if (at == "CasterUnit" || at == "Caster") n.kill_source = true;
        else if (at == "SourceUnit" || at == "Source") n.kill_holder = true;
    }
    n.death_code = sim::death_code_of(cat.scalar("CEffect", eff, "Death").value_or(""));
    if (tb.weapon_tree && !std::getenv("OMC_LURKER_SPINE_OLD") && !tb.weapon_display.empty() && eff == tb.weapon_display)
        n.dmg_weapon_amount = true;
    if (tb.weapon_tag != 0 && eff == tb.weapon_display) {
        n.dmg_weapon_amount = true;
        n.dmg_weapon_tag = tb.weapon_tag;
    }
    {
        const std::string ks = cat.scalar("CEffect", eff, "Kind").value_or("");
        n.damage_kind = ks == "Melee"    ? sim::kDamageKindMelee
                        : ks == "Ranged" ? sim::kDamageKindRanged
                        : ks == "Splash" ? sim::kDamageKindSplash
                                         : sim::kDamageKindSpell;
    }
    read_damage_rings(cat, eff, n);
    read_attribute_bonuses(cat, eff, n);
    if (n.area_ring_count > 0) {
        std::uint8_t mask = 31;
        const std::string sf = cat.scalar("CEffect", eff, "SearchFilters").value_or("");
        const std::size_t semi = sf.find(';');
        const std::string exc = semi == std::string::npos ? std::string() : sf.substr(semi + 1);
        auto has = [&](const char* tok) {
            const std::string t = std::string(",") + exc + ",";
            return t.find(std::string(",") + tok + ",") != std::string::npos;
        };
        if (has("Self")) mask &= std::uint8_t(~1u);
        if (has("Player")) mask &= std::uint8_t(~2u);
        if (has("Ally")) mask &= std::uint8_t(~4u);
        if (has("Enemy")) mask &= std::uint8_t(~8u);
        if (has("Neutral")) mask &= std::uint8_t(~16u);
        n.area_affiliation = mask;
    }
    n.amount = sim::Fixed::from_double(cat.effect_amount(eff).value_or(double(d.value_or(0))));
    if (sb > 0.0) n.shield_bonus = sim::Fixed::from_double(sb);
    if (b.full_tree) {
        n.dmg_frac_cur_life = sim::Fixed::from_double(frac_cur[0]);
        n.dmg_frac_cur_shields = sim::Fixed::from_double(frac_cur[1]);
        n.dmg_frac_cur_energy = sim::Fixed::from_double(frac_cur[2]);
        n.dmg_frac_max_life = sim::Fixed::from_double(frac_max[0]);
        n.dmg_frac_max_shields = sim::Fixed::from_double(frac_max[1]);
        n.dmg_frac_max_energy = sim::Fixed::from_double(frac_max[2]);
        if (n.area_ring_count > 0) {
            n.area_at_source = names_caster_location(effect_cap_value(cat, eff, "ImpactLocation"));
            sim::EffectNode probe;
            std::vector<std::string> unknown;
            parse_search_tokens(cat, eff, probe, unknown);
            if (!OMC_ENV_ONCE("OMC_DAMAGE_AREA_FILTERS_OLD")) {
                n.search_req_attr = probe.search_req_attr;
                n.search_exc_attr = probe.search_exc_attr;
                n.search_req_plane = probe.search_req_plane;
                n.search_exc_plane = probe.search_exc_plane;
                n.search_visible = probe.search_visible;
                if (!unknown.empty()) b.unbuilt.push_back("Damage area SearchFilters on " + eff);
            } else if (probe.search_req_attr || probe.search_exc_attr || probe.search_req_plane ||
                       probe.search_exc_plane || !unknown.empty()) {
                b.unbuilt.push_back("Damage area SearchFilters on " + eff);
            }
            if (!OMC_ENV_ONCE("OMC_CLIFF_COMPARE_OLD")) {
                auto scan = [&](const auto& nodes) {
                    for (const core::XmlNode& f : nodes)
                        if (f.name == "SearchFlags" && f.attr_or("index", "") == "SameCliff")
                            n.area_same_cliff = f.attr_or("value", "1") != "0";
                };
                if (const auto* ee = cat.find("CEffect", eff))
                    if (const auto* d = cat.tag_default_indexed_nodes(ee->tag)) scan(*d);
                scan(cat.resolved("CEffect", eff));
            }
            const bool excluded = tb.ability_tree && read_area_excludes(cat, eff, n, b);
            n.area_on_unit = tb.ability_tree && !OMC_ENV_ONCE("OMC_AREA_ON_UNIT_OLD");
            n.area_spares_own = n.area_on_unit && !OMC_ENV_ONCE("OMC_AREA_SPARES_OWN_OLD") &&
                                cat.scalar("CEffect", eff, "SearchFilters").value_or("").empty();
            for (const core::XmlNode& f : cat.resolved("CEffect", eff))
                if (!excluded && f.name == "ExcludeArray" && f.attr_or("Value", "") != "Outer" &&
                    (OMC_ENV_ONCE("OMC_DAMAGE_AREA_FILTERS_OLD") || f.attr_or("removed", "") != "1"))
                    b.unbuilt.push_back("Damage area ExcludeArray on " + eff);
        }
    }
    n.armor_reduction = sim::Fixed::from_double(cat.effect_armor_reduction(eff));
    n.damage_hidden = cat.effect_damage_hidden(eff);
    n.gates = parse_effect_vital_gates(cat, eff, tb.outer_is_source);
    b.tree.push_back(std::move(n));
    return int32_t(b.tree.size()) - 1;
}

int32_t apply_behavior_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                            AbilityBuild& b, int depth) {
    auto beh = cat.effect_apply_behavior(eff);
    static const bool kBlindDefaultOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    if (!beh && !kBlindDefaultOld && b.full_tree && cat.find("CBehavior", eff)) beh = eff;
    if (!beh) {
        bool names_behavior = false;
        for (const core::XmlNode& f : cat.resolved("CEffect", eff))
            if (f.name == "Behavior" && !f.attr_or("value", "").empty()) names_behavior = true;
        if (names_behavior) return -1;
        sim::EffectNode nn;
        nn.kind = sim::EffectKind::Set;
        b.tree.push_back(std::move(nn));
        return int32_t(b.tree.size()) - 1;
    }
    auto bb = cat.behavior_buff(*beh);
    if (!bb && cat.find("CBehavior", *beh)) {
        bb = data::Catalog::BehaviorBuff{};
        static const bool kNoLifecycle = std::getenv("OMC_TAG_BUFF_NO_LIFECYCLE") != nullptr;
        if (!kNoLifecycle) {
            bb->initial_effect = cat.scalar("CBehavior", *beh, "InitialEffect").value_or("");
            bb->expire_effect = cat.scalar("CBehavior", *beh, "ExpireEffect").value_or("");
            bb->final_effect = cat.scalar("CBehavior", *beh, "FinalEffect").value_or("");
        }
        static const bool kStackOld = std::getenv("OMC_BEHAVIOR_STACK_OLD") != nullptr;
        const auto* be = cat.find("CBehavior", *beh);
        if (!kStackOld && be && be->tag.rfind("CBehaviorBuff", 0) == 0) {
            if (auto ms = cat.scalar_num("CBehavior", *beh, "MaxStackCount")) bb->max_stack = int(*ms);
            if (auto mc = cat.scalar_num("CBehavior", *beh, "MaxStackCountPerCaster")) bb->max_stack_caster = int(*mc);
            for (const core::XmlNode& f : cat.resolved("CBehavior", *beh))
                if (f.name == "BuffFlags" && f.attr_or("index", "") == "RefreshStack")
                    bb->refresh_stack = f.attr_or("value", "0") != "0";
        }
    }
    if (!bb) return -1;
    sim::EffectNode n;
    n.kind = sim::EffectKind::ApplyBehavior;
    n.duration = sim::Fixed::from_double(cat.effect_apply_duration(eff).value_or(bb->duration));
    fill_buff_fields(*bb, n);
    for (const std::string& vid : cat.array_links("CBehavior", *beh, "DisableValidatorArray")) {
        static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
        if (kBlindOld) break;
        const int r = compile_validator(cat, tb, vid, n.beh_disable_ops, 0, false);
        if (r >= 0) n.beh_disable_roots.push_back(std::uint16_t(r));
        else if (b.full_tree) b.unbuilt.push_back("Behavior " + *beh + " DisableValidator " + vid);
    }
    for (const core::XmlNode& f : cat.resolved("CBehavior", *beh))
        if (f.name == "BuffFlags" && f.attr_or("index", "") == "UpdateDurationWhileDisabled")
            n.beh_update_disabled = f.attr_or("value", "1") != "0";
    n.beh_max_stack = bb->max_stack;
    n.beh_max_stack_caster = bb->max_stack_caster;
    n.beh_refresh_stack = bb->refresh_stack;
    n.beh_apply_count = std::max(1, int(cat.scalar_num("CEffect", eff, "Count").value_or(1)));
    n.beh_control_transfer = bb->control_transfer;
    n.beh_dmg_per_tick = sim::Fixed::from_double(bb->dmg_per_tick);
    n.beh_rate_mult = sim::Fixed::from_double(bb->rate_mult);
    n.beh_dmg_period = sim::Fixed::from_double(bb->dmg_period);
    n.behavior_tag = behavior_id_hash(*beh);
    n.gates = parse_effect_vital_gates(cat, eff, tb.outer_is_source);
    if (!bb->initial_effect.empty()) n.initial = build_effect_rec(cat, tb, bb->initial_effect, b, depth + 1);
    if (const std::string again = sim::buff_refresh_old() ? std::string() : cat.scalar("CBehavior", *beh, "RefreshEffect").value_or(""); !again.empty())
        n.refresh = build_effect_rec(cat, tb, again, b, depth + 1);
    if (!bb->periodic_effect.empty() && bb->dmg_period > 0.0) {
        n.periodic = build_effect_rec(cat, tb, bb->periodic_effect, b, depth + 1);
        n.period = sim::Fixed::from_double(bb->dmg_period);
    }
    if (!bb->final_effect.empty()) n.final_effect = build_effect_rec(cat, tb, bb->final_effect, b, depth + 1);
    if (!bb->expire_effect.empty()) n.expire = build_effect_rec(cat, tb, bb->expire_effect, b, depth + 1);
    if (const data::Catalog::DamageResponse dr = cat.behavior_damage_response(*beh); !dr.handled.empty())
        n.resp_handled = build_effect_rec(cat, tb, dr.handled, b, depth + 1);
    if (tb.ability_tree) read_death_response(cat, tb, *beh, n, b, depth);
    n.beh_resp_fatal = cat.behavior_damage_response(*beh).fatal;
    n.beh_resp_chance = response_chance(cat.behavior_damage_response(*beh));
    if (!OMC_ENV_ONCE("OMC_CLOAK_STATE_OLD")) n.beh_cloak = bb->cloak;
    if (!OMC_ENV_ONCE("OMC_RESP_FRACTION_OLD") && cat.behavior_damage_response(*beh).present)
        n.beh_resp_fraction = sim::Fixed::from_double(cat.behavior_damage_response(*beh).fraction);
    static const bool kRespMinOld = std::getenv("OMC_RESP_MINIMUM_OLD") != nullptr;
    if (!kRespMinOld) {
        const data::Catalog::DamageResponse dr = cat.behavior_damage_response(*beh);
        n.beh_resp_min = sim::Fixed::from_double(dr.minimum);
        n.beh_resp_clamp_min = sim::Fixed::from_double(dr.clamp_min);
        n.beh_resp_clamp_max = sim::Fixed::from_double(dr.clamp_max);
    }
    n.beh_permanent = !bb->duration_authored && !cat.effect_apply_duration(eff).has_value();
    if (b.full_tree) {
        bool own_duration = false;
        for (const core::XmlNode& f : cat.resolved("CEffect", eff))
            if (f.name == "Flags" && f.attr_or("index", "") == "UseDuration") own_duration = f.attr_or("value", "1") != "0";
        if (own_duration && !cat.scalar_num("CEffect", eff, "Duration")) own_duration = false;
        n.beh_permanent = !bb->duration_authored && !own_duration;
        n.beh_food = sim::Fixed::from_double(bb->food);
        n.beh_life_max = sim::Fixed::from_double(bb->life_max_bonus);
        std::vector<std::string> unread, soft;
        if (tb.ability_tree) read_campaign_fields(cat, *beh, n);
        unread_modification(cat, *beh, unread, soft, tb.ability_tree);
        if (tb.weapon_tree && !std::getenv("OMC_LOCUST_SWOOP_OLD"))
            for (std::size_t k = 0; k < unread.size();) {
                if (unread[k] == "Modification.SightMaximum" || unread[k] == "Modification.StateFlags[SuppressFoodUsed]") {
                    soft.push_back(unread[k]);
                    unread.erase(unread.begin() + long(k));
                } else {
                    ++k;
                }
            }
        for (const std::string& u : unread) b.unbuilt.push_back("Behavior " + *beh + " " + u);
        for (const std::string& u : soft) b.tolerated.push_back("Behavior " + *beh + " " + u);
        const data::Catalog::DamageResponse dr = cat.behavior_damage_response(*beh);
        if (dr.present) {
            n.beh_resp_amount = sim::Fixed::from_double(dr.modify_amount);
            n.beh_resp_kinds = dr.kinds;
            if ((OMC_ENV_ONCE("OMC_RESP_FRACTION_OLD") && dr.fraction != 1.0) || dr.modify_limit != 0.0 ||
                (kRespMinOld && (dr.clamp_max != 0.0 || dr.clamp_min != 0.0 || dr.minimum != 0.0)))
                b.unbuilt.push_back("Behavior " + *beh + " DamageResponse fraction / limit / clamp");
        }
        if (!bb->periodic_effect.empty() && bb->dmg_per_tick <= 0.0 && bb->dmg_period <= 0.0)
            b.unbuilt.push_back("Behavior " + *beh + " PeriodicEffect without Period");
    }
    for (const std::string& vid : cat.array_links("CBehavior", *beh, "RemoveValidatorArray")) {
        const int r = compile_validator(cat, tb, vid, n.beh_remove_ops, 0, false);
        if (r >= 0) n.beh_remove_roots.push_back(std::uint16_t(r));
    }
    for (const sim::ValidatorOp& rop : n.beh_remove_ops)
        if (rop.frame_tag != 0) b.frame_refs.push_back(rop.frame_tag);
    if (which_unit(cat, "CEffect", eff).on_caster()) n.beh_on_caster = true;
    b.tree.push_back(std::move(n));
    return int32_t(b.tree.size()) - 1;
}

}
