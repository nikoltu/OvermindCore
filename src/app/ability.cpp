#include "omc/core/env_once.hpp"
#include "omc/app/ability.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <unordered_map>
#include <map>
#include <utility>

#include "omc/app/spawn.hpp"
#include "omc/core/xml.hpp"
#include "omc/data/behavior_layers.hpp"
#include "omc/data/economy.hpp"
#include "omc/sim/fixed_math.hpp"
#include "omc/sim/weapon.hpp"

namespace omc::app {

using sim::Fixed;

static std::uint32_t filter_attr_bit(const std::string& tok) {
    if (tok == "Light") return sim::kAttrLight;
    if (tok == "Armored") return sim::kAttrArmored;
    if (tok == "Biological") return sim::kAttrBiological;
    if (tok == "Mechanical") return sim::kAttrMechanical;
    if (tok == "Massive") return sim::kAttrMassive;
    if (tok == "Psionic") return sim::kAttrPsionic;
    if (tok == "Structure") return sim::kAttrStructure;
    return 0;
}

static void buff_attr_bonus(const data::Catalog::BehaviorBuff& bb, std::uint32_t& attr, Fixed& amount) {
    static const bool off = std::getenv("OMC_NO_BUFF_ATTR_BONUS") != nullptr;
    if (off) return;
    for (const auto& [tok, v] : bb.damage_attr_bonus) {
        const std::uint32_t bit = filter_attr_bit(tok);
        if (bit == 0 || v == 0.0) continue;
        attr = bit;
        amount = Fixed::from_double(v);
        return;
    }
}

static void parse_ability_filters(const data::Catalog& cat, const std::string& abil_id,
                                  AbilityBuild& b) {
    std::string filters;
    for (const core::XmlNode& c : cat.resolved("CAbil", abil_id))
        if (c.name == "TargetFilters")
            if (const std::string* v = c.attr("value"); v && !v->empty()) filters = *v;
    if (filters.empty()) return;
    const std::size_t semi = filters.find(';');
    const std::string req = filters.substr(0, semi);
    const std::string exc = semi == std::string::npos ? "" : filters.substr(semi + 1);
    auto each = [](const std::string& list, const std::function<void(const std::string&)>& fn) {
        std::size_t s = 0;
        while (s <= list.size()) {
            std::size_t c = list.find(',', s);
            if (c == std::string::npos) c = list.size();
            if (c > s) fn(list.substr(s, c - s));
            s = c + 1;
        }
    };
    each(req, [&](const std::string& t) {
        if (t == "HasEnergy") b.require_energy = true;
        else if (t == "CanHaveEnergy") b.require_energy_pool = std::getenv("OMC_NO_CAN_HAVE_ENERGY") == nullptr;
        else if (t == "Ground") b.requires_ground = true;
        else if (t == "Air") b.requires_air = std::getenv("OMC_BLIND_EFFECTS_OLD") == nullptr;
        else b.req_attr_mask |= filter_attr_bit(t);
    });
    each(exc, [&](const std::string& t) { b.exc_attr_mask |= filter_attr_bit(t); });
}

static Fixed cabil_energy(const data::Catalog& cat, const std::string& id) {
    Fixed result;
    for (const core::XmlNode& c : cat.resolved("CAbil", id)) {
        if (c.name != "Cost") continue;
        std::string v = c.attr_or("Energy", "");
        if (v.empty())
            for (const core::XmlNode& g : c.children)
                if (g.name == "Vital" && g.attr_or("index", "") == "Energy")
                    v = g.attr_or("value", "");
        if (!v.empty()) result = Fixed::parse(v);
    }
    return result;
}

static Fixed cabil_life(const data::Catalog& cat, const std::string& id) {
    Fixed result;
    for (const core::XmlNode& c : cat.resolved("CAbil", id)) {
        if (c.name != "Cost") continue;
        for (const core::XmlNode& g : c.children)
            if (g.name == "Vital" && g.attr_or("index", "") == "Life") {
                const std::string v = g.attr_or("value", "");
                if (!v.empty()) result = Fixed::parse(v);
            }
    }
    return result;
}

static Fixed cabil_cooldown(const data::Catalog& cat, const std::string& id) {
    Fixed result;
    for (const core::XmlNode& c : cat.resolved("CAbil", id)) {
        if (c.name != "Cost") continue;
        for (const core::XmlNode& cd : c.children) {
            if (cd.name != "Cooldown") continue;
            std::string v = cd.attr_or("TimeUse", "");
            if (v.empty())
                for (const core::XmlNode& t : cd.children)
                    if (t.name == "TimeUse") v = t.attr_or("value", "");
            if (!v.empty()) result = Fixed::parse(v);
        }
    }
    return result;
}

Fixed ability_energy_cost(const data::Catalog& cat, const std::string& abil_id) {
    return cabil_energy(cat, abil_id);
}
Fixed ability_cooldown_sec(const data::Catalog& cat, const std::string& abil_id) {
    return cabil_cooldown(cat, abil_id);
}

namespace {
std::uint8_t target_filter_excluded_rel(const data::Catalog& cat, const std::string& abil_id, bool& authored);
}

std::uint8_t ability_target_excluded_rel(const data::Catalog& cat, const std::string& abil_id, bool& authored) {
    return target_filter_excluded_rel(cat, abil_id, authored);
}

AbilTargetMode ability_target_mode(const data::Catalog& cat, const std::string& abil_id) {
    if (const auto* e = cat.find("CAbil", abil_id); e && e->tag == "CAbilEffectInstant")
        return AbilTargetMode::Instant;
    static const bool kTargetModeOld = std::getenv("OMC_ABIL_TARGET_MODE_OLD") != nullptr;
    if (!kTargetModeOld) {
        const auto* tagged = cat.find("CAbil", abil_id);
        if (tagged && tagged->tag == "CAbilRedirectInstant") return AbilTargetMode::Instant;
        if (tagged && tagged->tag == "CAbilEffectTarget") {
            static const bool kBlindModeOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
            const std::string root = cat.cabil_effect_link(abil_id);
            if (!kBlindModeOld && cat.effect_subclass(root).empty()) return AbilTargetMode::Instant;
            std::string loc = cat.scalar("CEffect", root, "TargetLocationType").value_or("");
            if (!kBlindModeOld && loc.empty() && cat.effect_subclass(root) == "CreatePersistent")
                loc = cat.scalar("CEffect", cat.scalar("CEffect", root, "PeriodicEffectArray").value_or(""), "TargetLocationType").value_or("");
            if (!kBlindModeOld && loc.empty() && !cat.scalar("CAbil", abil_id, "CursorEffect").value_or("").empty())
                for (const core::XmlNode& f : cat.resolved("CEffect", root))
                    if (f.name == "ValidatorArray")
                        if (const auto* ve = cat.find("CValidator", f.attr_or("value", "")); ve && ve->tag == "CValidatorUnitType")
                            return AbilTargetMode::Unit;
            if (loc == "Point" || loc == "UnitOrPoint") return AbilTargetMode::Point;
            if (loc == "Unit") return AbilTargetMode::Unit;
            if (!cat.scalar("CAbil", abil_id, "CursorEffect").value_or("").empty()) return AbilTargetMode::Point;
        }
    }
    auto b = make_ability(cat, abil_id);
    if (!b) return AbilTargetMode::Unit;
    const bool has_tree =
        !b->tree.empty() && b->tree_root >= 0 && b->tree_root < std::int32_t(b->tree.size());
    const sim::EffectKind kind = has_tree ? b->tree[b->tree_root].kind : b->def.kind;
    if (has_tree && kind == sim::EffectKind::LaunchMissile) {
        const std::uint8_t loc = b->tree[b->tree_root].missile_impact_loc;
        return (loc == 1 || loc == 3) ? AbilTargetMode::Point : AbilTargetMode::Unit;
    }
    if (has_tree && b->from_effect_tree && kind == sim::EffectKind::CreatePersistent) {
        const sim::EffectNode& rn = b->tree[b->tree_root];
        return (rn.persist_follow_target || rn.persist_follow_source) ? AbilTargetMode::Unit : AbilTargetMode::Point;
    }
    switch (kind) {
        case sim::EffectKind::CreatePersistent:
        case sim::EffectKind::EnumArea:
        case sim::EffectKind::CreateUnit:
        case sim::EffectKind::Teleport:
        case sim::EffectKind::Reveal:
        case sim::EffectKind::PhaseShift:
            return AbilTargetMode::Point;
        default:
            return AbilTargetMode::Unit;
    }
}

static Fixed cabil_cast_phase(const data::Catalog& cat, const std::string& id, const char* field) {
    Fixed result;
    for (const core::XmlNode& c : cat.resolved("CAbil", id)) {
        if (c.name != field) continue;
        if (const std::string* ix = c.attr("index"); ix && *ix != "0") continue;
        if (const std::string* v = c.attr("value"); v && !v->empty()) result = Fixed::parse(*v);
    }
    return result;
}

namespace {
int32_t build_effect_rec(const data::Catalog& cat, const std::string& eff, AbilityBuild& b, int depth);

bool set_launches_missile(const data::Catalog& cat, const std::string& eff, int depth) {
    if (depth > 8 || eff.empty()) return false;
    const std::string sub = cat.effect_subclass(eff);
    if (sub == "LaunchMissile") return true;
    if (sub == "CreatePersistent") {
        for (const char* fld : {"InitialEffect", "ExpireEffect", "FinalEffect", "PeriodicEffect"})
            if (set_launches_missile(cat, cat.scalar("CEffect", eff, fld).value_or(""), depth + 1))
                return true;
        return false;
    }
    if (sub == "Set") {
        for (const std::string& c : cat.effect_set_children(eff))
            if (set_launches_missile(cat, c, depth + 1)) return true;
        return false;
    }
    if (sub == "Switch") {
        for (const core::XmlNode& node : cat.resolved("CEffect", eff))
            if (node.name == "CaseArray")
                if (const std::string* e = node.attr("Effect"); e && set_launches_missile(cat, *e, depth + 1)) return true;
        return set_launches_missile(cat, cat.scalar("CEffect", eff, "CaseDefault").value_or(""), depth + 1);
    }
    return false;
}

bool set_channels(const data::Catalog& cat, const std::string& eff, int depth) {
    if (depth > 8 || eff.empty()) return false;
    const std::string sub = cat.effect_subclass(eff);
    if (sub == "CreatePersistent")
        return cat.effect_flag_set(eff, "Channeled") && !cat.scalar("CEffect", eff, "ExpireEffect").value_or("").empty();
    if (sub == "Set") {
        for (const std::string& c : cat.effect_set_children(eff))
            if (set_channels(cat, c, depth + 1)) return true;
        return false;
    }
    if (sub == "Switch") {
        for (const core::XmlNode& node : cat.resolved("CEffect", eff))
            if (node.name == "CaseArray")
                if (const std::string* e = node.attr("Effect"); e && set_channels(cat, *e, depth + 1)) return true;
        return set_channels(cat, cat.scalar("CEffect", eff, "CaseDefault").value_or(""), depth + 1);
    }
    return false;
}
}

static bool cabil_flag(const data::Catalog& cat, const std::string& id, const std::string& flag) {
    int own = -1;
    auto scan = [&](const auto& nodes) {
        for (const core::XmlNode& n : nodes)
            if ((n.name == "Flags" || n.name == "FlagArray") && n.attr_or("index", "") == flag)
                own = n.attr_or("value", "") == "1";
    };
    scan(cat.resolved("CAbil", id));
    if (own < 0)
        if (const data::Catalog::Entry* e = cat.find("CAbil", id)) {
            if (const std::vector<core::XmlNode>* d = cat.tag_default_indexed_nodes(e->tag)) scan(*d);
            if (own < 0 && e->tag.rfind("CAbilEffect", 0) == 0)
                if (const std::vector<core::XmlNode>* d = cat.tag_default_indexed_nodes("CAbilEffect")) scan(*d);
        }
    return own == 1;
}

static void bind_cast_times(const data::Catalog& cat, const std::string& abil_id, AbilityBuild& b) {
    b.def.transient = cabil_flag(cat, abil_id, "Transient");
    static const bool kPreferredOld = std::getenv("OMC_TRANSIENT_PREFERRED_OLD") != nullptr;
    b.def.transient_preferred = !kPreferredOld && cabil_flag(cat, abil_id, "TransientPreferred");
    b.def.defer_cooldown = cabil_flag(cat, abil_id, "DeferCooldown");
    b.cast_intro_time = cabil_cast_phase(cat, abil_id, "CastIntroTime");
    b.cast_finish_time = cabil_cast_phase(cat, abil_id, "FinishTime");
    b.cast_outro_time = cabil_cast_phase(cat, abil_id, "CastOutroTime");
    b.def.prep_time = cabil_cast_phase(cat, abil_id, "PrepTime");
    b.def.cast_intro = b.cast_intro_time;
    b.def.cast_outro = b.cast_outro_time;
    b.def.cast_finish = b.cast_finish_time;
    b.def.cooldown = b.cooldown;
    b.def.abil_tag = behavior_id_hash(abil_id);
    if (auto rs = cat.scalar("CAbil", abil_id, "RangeSlop"); rs && !rs->empty()) b.def.range_slop = Fixed::parse(*rs);
    else b.def.range_slop = Fixed::from_int(1);
    static const bool kCastArcOld = std::getenv("OMC_CAST_ARC_OLD") != nullptr;
    if (const data::Catalog::Entry* e = cat.find("CAbil", abil_id);
        !kCastArcOld && e && e->tag.rfind("CAbilEffectTarget", 0) == 0) {
        Fixed arc, slop;
        if (auto a = cat.scalar("CAbil", abil_id, "Arc"); a && !a->empty()) arc = Fixed::parse(*a);
        if (auto s = cat.scalar("CAbil", abil_id, "ArcSlop"); s && !s->empty()) slop = Fixed::parse(*s);
        else if (auto d = cat.tag_default_scalar("CAbilEffect", "ArcSlop"); d && !d->empty()) slop = Fixed::parse(*d);
        if (arc < Fixed::from_int(360)) b.def.face_arc = arc + slop;
    }
    b.def.uninterruptible = 0;
    b.def.cancel_effect_prep = sim::kNoEffect;
    for (const core::XmlNode& c : cat.resolved("CAbil", abil_id)) {
        if (c.name == "UninterruptibleArray") {
            const std::string ix = c.attr_or("index", "");
            const std::uint8_t bit = ix == "Prep" ? 1 : ix == "Cast" ? 2 : ix == "Channel" ? 4 : ix == "Finish" ? 8 : 0;
            if (c.attr_or("value", "1") != "0") b.def.uninterruptible |= bit;
            else b.def.uninterruptible &= std::uint8_t(~bit);
        } else if (c.name == "CancelEffect" && c.attr_or("index", "") == "Prep") {
            const std::string id = c.attr_or("value", "");
            if (!id.empty() && b.tree_root >= 0) b.def.cancel_effect_prep = build_effect_rec(cat, id, b, 1);
        }
    }
}

double weapon_upgrade_bonus(const data::Catalog& cat, const data::UpgradeCatalog& up,
                            const std::string& weapon_id,
                            const std::vector<std::string>& researched) {
    const auto eff = cat.weapon_damage_effect_id(weapon_id);
    if (!eff) return 0.0;
    double bonus = 0.0;
    for (const std::string& upg : researched) {
        if (!up.contains(upg)) continue;
        for (const data::UpgradeEffect& e : up.resolve(upg))
            if (e.catalog == "Effect" && e.entry == *eff && e.field == "Amount")
                bonus += e.delta();
    }
    return bonus;
}

std::vector<std::string> army_weapon_upgrade_ids(const data::Catalog& cat, const data::UpgradeCatalog& up,
                                                 const std::string& army_unit) {
    std::vector<std::string> out;
    if (army_unit.empty()) return out;
    std::string eff;
    for (const std::string& w : cat.array_links("CUnit", army_unit, "WeaponArray"))
        if (!w.empty() && cat.weapon_damage(w))
            if (auto d = cat.weapon_damage_effect_id(w)) {
                eff = *d;
                break;
            }
    if (eff.empty()) return out;
    for (const std::string& id : up.ids()) {
        if (id.empty() || !std::isdigit(static_cast<unsigned char>(id.back())))
            continue;
        for (const data::UpgradeEffect& e : up.resolve(id))
            if (e.catalog == "Effect" && e.entry == eff && e.field == "Amount") {
                out.push_back(id);
                break;
            }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const std::string& a, const std::string& b) { return a.back() < b.back(); });
    return out;
}

std::vector<std::string> army_armor_upgrade_ids(const data::UpgradeCatalog& up,
                                                const std::string& army_unit) {
    std::vector<std::string> out;
    if (army_unit.empty()) return out;
    for (const std::string& id : up.ids()) {
        if (id.empty() || !std::isdigit(static_cast<unsigned char>(id.back())))
            continue;
        for (const data::UpgradeEffect& e : up.resolve(id))
            if (e.catalog == "Unit" && e.entry == army_unit && e.field == "LifeArmor") {
                out.push_back(id);
                break;
            }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const std::string& a, const std::string& b) { return a.back() < b.back(); });
    return out;
}

std::vector<std::string> army_shield_upgrade_ids(const data::UpgradeCatalog& up,
                                                 const std::string& army_unit) {
    std::vector<std::string> out;
    if (army_unit.empty()) return out;
    for (const std::string& id : up.ids()) {
        if (id.empty() || !std::isdigit(static_cast<unsigned char>(id.back())))
            continue;
        for (const data::UpgradeEffect& e : up.resolve(id))
            if (e.catalog == "Unit" && e.entry == army_unit && e.field == "ShieldArmor") {
                out.push_back(id);
                break;
            }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const std::string& a, const std::string& b) { return a.back() < b.back(); });
    return out;
}

double armor_upgrade_bonus(const data::UpgradeCatalog& up, const std::string& unit_name,
                           const std::vector<std::string>& researched) {
    double bonus = 0.0;
    for (const std::string& upg : researched) {
        if (!up.contains(upg)) continue;
        for (const data::UpgradeEffect& e : up.resolve(upg))
            if (e.catalog == "Unit" && e.entry == unit_name && e.field == "LifeArmor")
                bonus += e.delta();
    }
    return bonus;
}

static double fold_field(const data::UpgradeCatalog& up, const std::vector<std::string>& researched,
                         const char* catalog, const std::string& entry, const char* field, double base) {
    return data::fold_upgrade_field(up, researched, catalog, entry, field, base);
}

static void fold_unit_upgrades(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& unit_name,
                               const std::vector<std::string>& researched, sim::Unit& u);

void apply_unit_upgrades(const data::Catalog& cat, const data::UpgradeCatalog& up,
                         const std::string& unit_name, const std::vector<std::string>& researched,
                         sim::Unit& u) {
    if (researched.empty()) return;
    const bool swapped = u.burrowed_wpn_on && !OMC_ENV_ONCE("OMC_BURROW_UPGRADE_OLD");
    if (swapped) u.swap_burrow_weapon();
    fold_unit_upgrades(cat, up, unit_name, researched, u);
    if (swapped) u.swap_burrow_weapon();
    fold_burrowed_weapon(cat, up, researched, u);
    fold_toggled_weapon(cat, up, researched, u);
}

static void fold_unit_upgrades(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& unit_name,
                               const std::vector<std::string>& researched, sim::Unit& u) {
    std::vector<std::string> weapons;
    for (const std::string& w : cat.equipped_weapons(unit_name))
        if (cat.weapon_damage(w)) weapons.push_back(w);

    auto fold_weapon = [&](const std::string& w, Fixed& dst) {
        auto eff = cat.weapon_damage_effect_id(w);
        if (!eff) return;
        const int h = cat.weapon_hit_count(w).value_or(1);
        const double per_hit = dst.to_double() / (h > 0 ? h : 1);
        dst = Fixed::from_double(fold_field(up, researched, "Effect", *eff, "Amount", per_hit) *
                                 (h > 0 ? h : 1));
    };
    if (!weapons.empty()) fold_weapon(weapons[0], u.wpn_damage);
    if (weapons.size() >= 2) fold_weapon(weapons[1], u.wpn2_damage);

    if (!weapons.empty())
        fold_live_attribute_bonus(cat, up, weapons[0], researched, u.wpn_bonus_attr, u.wpn_bonus_amount);
    if (weapons.size() >= 2)
        fold_live_attribute_bonus(cat, up, weapons[1], researched, u.wpn2_bonus_attr, u.wpn2_bonus_amount);

    u.armor = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "LifeArmor",
                                            u.armor.to_double()));
    u.armor_level = Fixed::from_double(fold_field(up, researched, "Unit", unit_name,
                                                  "LifeArmorLevel", u.armor_level.to_double()));

    u.speed        = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "Speed",
                                                   u.speed.to_double()));
    if (!OMC_ENV_ONCE("OMC_UPGRADE_NO_ACCEL_FOLD"))
        u.accel = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "Acceleration",
                                                u.accel.to_double()));
    u.shield_armor = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "ShieldArmor",
                                                   u.shield_armor.to_double()));
    const double base_life_max = u.hp_max.to_double();
    const double new_life_max = fold_field(up, researched, "Unit", unit_name, "LifeMax", base_life_max);
    if (new_life_max != base_life_max) {
        u.hp_max = Fixed::from_double(new_life_max);
        u.hp = u.hp + Fixed::from_double(new_life_max - base_life_max);
    }
    u.energy_max = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "EnergyMax",
                                                 u.energy_max.to_double()));
    u.energy     = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "EnergyStart",
                                                 u.energy.to_double()));
    u.energy_regen = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "EnergyRegenRate",
                                                   u.energy_regen.to_double()));
    if (u.energy > u.energy_max) u.energy = u.energy_max;
    const double base_shields_max = u.shields_max.to_double();
    const double new_shields_max = fold_field(up, researched, "Unit", unit_name, "ShieldsMax", base_shields_max);
    if (new_shields_max != base_shields_max) {
        u.shields_max = Fixed::from_double(new_shields_max);
        u.shields = u.shields + Fixed::from_double(new_shields_max - base_shields_max);
    }
    u.speed_mult_creep = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "SpeedMultiplierCreep",
                                                       u.speed_mult_creep.to_double()));
    if (!weapons.empty())
        u.wpn_range = Fixed::from_double(fold_field(up, researched, "Weapon", weapons[0], "Range",
                                                    u.wpn_range.to_double()));
    if (weapons.size() >= 2)
        u.wpn2_range = Fixed::from_double(fold_field(up, researched, "Weapon", weapons[1], "Range",
                                                     u.wpn2_range.to_double()));
    if (const std::string bv = cat.burrowed_variant(unit_name); !bv.empty()) {
        u.burrow_speed = Fixed::from_double(fold_field(up, researched, "Unit", bv, "Speed", u.burrow_speed.to_double()));
        u.can_burrow_move = u.burrow_speed.raw() > 0;
    }
    if (!weapons.empty())
        u.acquire_range = Fixed::from_double(fold_field(up, researched, "Weapon", weapons[0], "MinScanRange",
                                                        u.acquire_range.to_double()));
    if (u.cargo_space > 0 && !std::getenv("OMC_ABIL_UPGRADE_FOLD_OLD"))
        for (const std::string& ab : cat.array_links("CUnit", unit_name, "AbilArray")) {
            const data::Catalog::Entry* ae = ab.empty() ? nullptr : cat.find("CAbil", ab);
            if (!ae || ae->tag != "CAbilTransport") continue;
            u.cargo_space = int(std::lround(fold_field(up, researched, "Abil", ab, "TotalCargoSpace", double(u.cargo_space))));
            break;
        }
    static const bool rate_last_wins = std::getenv("OMC_RATE_LAST_WINS") != nullptr;
    double rate[2] = {0.0, 0.0};
    if (rate_last_wins) {
        for (const std::string& upg : researched) {
            if (!up.contains(upg)) continue;
            for (const data::UpgradeEffect& e : up.resolve(upg)) {
                if (e.catalog != "Weapon" || e.field != "RateMultiplier") continue;
                int idx = -1;
                if (!weapons.empty() && weapons[0] == e.entry) idx = 0;
                else if (weapons.size() >= 2 && weapons[1] == e.entry) idx = 1;
                if (idx >= 0) rate[idx] = e.delta();
            }
        }
    } else {
        for (std::size_t i = 0; i < 2 && i < weapons.size(); ++i) {
            const double seed = cat.scalar_num("CWeapon", weapons[i], "RateMultiplier").value_or(1.0);
            if (seed <= 0.0) continue;
            double v = seed;
            for (const std::string& upg : researched) {
                if (!up.contains(upg)) continue;
                const data::UpgradeEffect* last = nullptr;
                for (const data::UpgradeEffect& e : up.resolve(upg))
                    if (e.catalog == "Weapon" && e.field == "RateMultiplier" && e.entry == weapons[i]) last = &e;
                if (last) v = last->apply(v);
            }
            rate[i] = v / seed;
        }
    }
    for (double& r : rate)
        if (rate_last_wins) r = r != 0.0 ? 1.0 + r : 1.0;
    if (rate[0] != 1.0 && rate[0] > 0.0 && u.wpn_period.raw() > 0)
        u.wpn_period = u.wpn_period / Fixed::from_double(rate[0]);
    if (rate[1] != 1.0 && rate[1] > 0.0 && u.wpn2_period.raw() > 0)
        u.wpn2_period = u.wpn2_period / Fixed::from_double(rate[1]);
}

static UpgradeRevert snapshot_revert(std::uint32_t id, const sim::Unit& u) {
    return UpgradeRevert{id, u.wpn_damage, u.wpn2_damage, u.armor, u.speed, u.shield_armor,
                         u.hp_max, u.hp, u.energy_max, u.energy, u.wpn_range, u.wpn2_range,
                         u.wpn_period, u.wpn2_period, u.wpn_bonus_amount, u.shields_max, u.shields,
                         u.acquire_range, u.speed_mult_creep, u.burrow_speed, u.wpn_bonus_attr, u.accel, u.burrowed_wpn, u.toggle_wpn};
}
static bool block_differs(const sim::Unit::BurrowWeapon& a, const sim::Unit::BurrowWeapon& b) {
    return a.damage != b.damage || a.period != b.period || a.range != b.range || a.acquire != b.acquire ||
           a.bonus_attr != b.bonus_attr || a.bonus_amount != b.bonus_amount;
}
static bool revert_differs(const UpgradeRevert& r, const sim::Unit& u) {
    return r.wpn_damage != u.wpn_damage || r.wpn2_damage != u.wpn2_damage || r.armor != u.armor ||
           r.speed != u.speed || r.shield_armor != u.shield_armor || r.hp_max != u.hp_max ||
           r.hp != u.hp || r.energy_max != u.energy_max || r.energy != u.energy ||
           r.wpn_range != u.wpn_range || r.wpn2_range != u.wpn2_range ||
           r.wpn_period != u.wpn_period || r.wpn2_period != u.wpn2_period ||
           r.wpn_bonus_amount != u.wpn_bonus_amount || r.wpn_bonus_attr != u.wpn_bonus_attr ||
           r.shields_max != u.shields_max || r.shields != u.shields || r.acquire_range != u.acquire_range ||
           r.speed_mult_creep != u.speed_mult_creep || r.burrow_speed != u.burrow_speed ||
           r.accel != u.accel || block_differs(r.burrowed_wpn, u.burrowed_wpn) ||
           block_differs(r.toggle_wpn, u.toggle_wpn);
}

std::size_t apply_upgrade_to_live(sim::World& w, const data::Catalog& cat,
                                  const data::UpgradeCatalog& up, const std::string& upgrade_id,
                                  int player, std::vector<UpgradeRevert>* revert, bool units) {
    if (!up.contains(upgrade_id)) return 0;
    const std::vector<std::string> just{upgrade_id};
    std::size_t pushed = 0;
    const std::vector<std::string>& list = w.researched(player);
    const auto at = std::find(list.begin(), list.end(), upgrade_id);
    const std::uint32_t idx = at == list.end() ? 0xFFFFFFFFu : std::uint32_t(at - list.begin());
    for (std::uint32_t id = 0; units && id < w.units().size(); ++id) {
        sim::Unit& u = w.unit(id);
        if (!u.alive || u.player != player || u.catalog_id.empty()) continue;
        const UpgradeRevert pre = snapshot_revert(id, u);
        apply_unit_upgrades(cat, up, u.catalog_id, just, u);
        if (u.upgrades_folded == idx) u.upgrades_folded = idx + 1;
        if (revert && revert_differs(pre, u)) {
            revert->push_back(pre);
            ++pushed;
        }
    }
    static const bool no_beh = std::getenv("OMC_UPGRADE_NO_BEHAVIOR_FOLD") != nullptr;
    if (!no_beh) {
        std::vector<std::pair<std::string, std::string>> done;
        for (const data::UpgradeEffect& e : up.resolve(upgrade_id)) {
            if (e.catalog != "Behavior" || e.entry.empty()) continue;
            const bool spd = e.field == "Modification.MoveSpeedMultiplier";
            const bool acc = e.field == "Modification.AccelerationMultiplier";
            if (!spd && !acc) continue;
            if (std::find(done.begin(), done.end(), std::make_pair(e.entry, e.field)) != done.end()) continue;
            done.emplace_back(e.entry, e.field);
            const auto bb = cat.behavior_buff(e.entry);
            if (!bb) continue;
            const std::uint32_t tag = behavior_id_hash(e.entry);
            sim::World::BehaviorUpgradeMod m;
            if (const sim::World::BehaviorUpgradeMod* cur = w.behavior_upgrade_mod(player, tag)) m = *cur;
            Fixed& slot = spd ? m.move_speed_mult : m.accel_mult;
            const double seed = slot.raw() >= 0 ? slot.to_double() : (spd ? bb->move_speed_mult : bb->accel_mult);
            slot = Fixed::from_double(fold_field(up, just, "Behavior", e.entry, e.field.c_str(), seed));
            w.put_behavior_upgrade_mod(player, tag, m);
        }
    }
    return pushed;
}

bool fold_unit_lagging(const sim::World& w, const data::Catalog& cat, const data::UpgradeCatalog& up, sim::Unit& u) {
    if (!u.alive || u.player < 0 || u.catalog_id.empty()) return false;
    const std::vector<std::string>& list = w.researched(u.player);
    if (u.upgrades_folded >= list.size()) return false;
    const std::vector<std::string> rest(list.begin() + std::ptrdiff_t(u.upgrades_folded), list.end());
    apply_unit_upgrades(cat, up, u.catalog_id, rest, u);
    u.upgrades_folded = std::uint32_t(list.size());
    return true;
}

std::size_t fold_lagging_upgrades(sim::World& w, const data::Catalog& cat, const data::UpgradeCatalog& up) {
    std::size_t folded = 0;
    for (std::uint32_t id = 0; id < w.units().size(); ++id)
        if (fold_unit_lagging(w, cat, up, w.unit(id))) ++folded;
    return folded;
}

void revert_live_upgrade(sim::World& w, std::vector<UpgradeRevert>& revert, std::size_t count) {
    for (std::size_t k = 0; k < count && !revert.empty(); ++k) {
        const UpgradeRevert r = revert.back();
        revert.pop_back();
        if (r.unit_id >= w.units().size()) continue;
        sim::Unit& u = w.unit(r.unit_id);
        u.wpn_damage = r.wpn_damage;
        u.wpn2_damage = r.wpn2_damage;
        u.armor = r.armor;
        u.speed = r.speed;
        u.shield_armor = r.shield_armor;
        u.hp_max = r.hp_max;
        u.hp = r.hp;
        u.energy_max = r.energy_max;
        u.energy = r.energy;
        u.wpn_range = r.wpn_range;
        u.wpn2_range = r.wpn2_range;
        u.wpn_period = r.wpn_period;
        u.wpn2_period = r.wpn2_period;
        u.wpn_bonus_amount = r.wpn_bonus_amount;
        u.wpn_bonus_attr = r.wpn_bonus_attr;
        u.shields_max = r.shields_max;
        u.shields = r.shields;
        u.acquire_range = r.acquire_range;
        u.speed_mult_creep = r.speed_mult_creep;
        u.burrow_speed = r.burrow_speed;
        u.can_burrow_move = r.burrow_speed.raw() > 0;
        u.accel = r.accel;
        u.burrowed_wpn = r.burrowed_wpn;
        u.toggle_wpn = r.toggle_wpn;
    }
}

namespace {
struct WhichUnitRef {
    std::string value, effect;
    bool on_caster() const { return value == "Caster" || value == "CasterUnit" || value == "Source"; }
};
}
static WhichUnitRef which_unit(const data::Catalog& cat, const char* family, const std::string& id) {
    WhichUnitRef w;
    const auto& kids = cat.resolved(family, id);
    for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
        if (it->name != "WhichUnit") continue;
        if (const std::string* v = it->attr("Value")) w.value = *v;
        else if (const std::string* v2 = it->attr("value")) w.value = *v2;
        if (const std::string* e = it->attr("Effect")) w.effect = *e;
        break;
    }
    return w;
}

static std::string validator_field(const data::Catalog& cat, const std::string& vid, const std::string& tag,
                                   const char* field, const char* fallback) {
    if (auto v = cat.scalar("CValidator", vid, field)) return *v;
    if (auto d = cat.tag_default_scalar(tag, field); d && !d->empty()) return *d;
    return fallback;
}

static std::optional<sim::VitalGate> parse_vital_validator(const data::Catalog& cat,
                                                           const std::string& vid) {
    if (vid.empty()) return std::nullopt;
    const data::Catalog::Entry* ve = cat.find("CValidator", vid);
    if (!ve || ve->tag != "CValidatorUnitCompareVital") return std::nullopt;
    sim::VitalGate g;
    const std::string vital = cat.scalar("CValidator", vid, "Vital").value_or("Life");
    g.vital = vital == "Energy" ? sim::VitalGate::Energy
              : vital == "Shields" ? sim::VitalGate::Shields
                                   : sim::VitalGate::Life;
    const std::string cmp = validator_field(cat, vid, ve->tag, "Compare", "LT");
    g.cmp = cmp == "LE"   ? sim::VitalGate::LE
            : cmp == "GT" ? sim::VitalGate::GT
            : cmp == "GE" ? sim::VitalGate::GE
            : cmp == "EQ" ? sim::VitalGate::EQ
            : cmp == "NE" ? sim::VitalGate::NE
                          : sim::VitalGate::LT;
    g.value = Fixed::parse(cat.scalar("CValidator", vid, "Value").value_or("0"));
    g.fraction = cat.scalar("CValidator", vid, "Type").value_or("") == "Fraction";
    return g;
}

static std::vector<sim::VitalGate> parse_effect_vital_gates(const data::Catalog& cat,
                                                            const std::string& eff) {
    std::vector<sim::VitalGate> gates;
    if (eff.empty()) return gates;
    for (const std::string& vid : cat.array_links("CEffect", eff, "ValidatorArray"))
        if (auto g = parse_vital_validator(cat, vid)) gates.push_back(*g);
    return gates;
}
static void parse_autocast_validators(const data::Catalog& cat, const std::string& vid, AbilityBuild& b,
                                      int depth = 0) {
    if (vid.empty() || depth > 4) return;
    const data::Catalog::Entry* ve = cat.find("CValidator", vid);
    if (!ve) return;
    if (ve->tag == "CValidatorCombine") {
        const bool all = validator_field(cat, vid, ve->tag, "Type", "Or") == "And";
        AbilityBuild one;
        int modelled = 0;
        for (const std::string& c : cat.array_links("CValidator", vid, "CombineArray")) {
            AbilityBuild& into = all ? b : one;
            const std::size_t g = into.autocast_caster_gates.size(), n = into.autocast_not_behaviors.size();
            parse_autocast_validators(cat, c, into, depth + 1);
            modelled += into.autocast_caster_gates.size() != g || into.autocast_not_behaviors.size() != n;
        }
        if (!all && modelled == 1) {
            b.autocast_caster_gates.insert(b.autocast_caster_gates.end(), one.autocast_caster_gates.begin(),
                                           one.autocast_caster_gates.end());
            b.autocast_not_behaviors.insert(b.autocast_not_behaviors.end(), one.autocast_not_behaviors.begin(),
                                            one.autocast_not_behaviors.end());
        }
        return;
    }
    const bool caster = which_unit(cat, "CValidator", vid).on_caster();
    if (ve->tag == "CValidatorUnitCompareVital" && caster) {
        if (auto g = parse_vital_validator(cat, vid)) b.autocast_caster_gates.push_back(*g);
        return;
    }
    if (ve->tag == "CValidatorUnitCompareBehaviorCount" && caster) {
        const std::string beh = cat.scalar("CValidator", vid, "Behavior").value_or("");
        const std::string cmp = validator_field(cat, vid, ve->tag, "Compare", "EQ");
        const std::string val = validator_field(cat, vid, ve->tag, "Value", "0");
        if (!beh.empty() && cmp == "EQ" && val == "0") b.autocast_not_behaviors.push_back(behavior_id_hash(beh));
    }
}

static void parse_ability_validators(const data::Catalog& cat, const std::string& eff,
                                     AbilityBuild& b) {
    auto gates = parse_effect_vital_gates(cat, eff);
    b.vital_gates.insert(b.vital_gates.end(), gates.begin(), gates.end());
}
void parse_ability_autocast_validators(const data::Catalog& cat, const std::string& abil_id, AbilityBuild& b) {
    for (const std::string& vid : cat.array_links("CAbil", abil_id, "AutoCastValidatorArray"))
        parse_autocast_validators(cat, vid, b);
}

namespace { struct cat_persist_tmp { double radius = 0, period = 0; int count = 0; }; }

bool g_full_validators = false;
std::vector<std::string>* g_full_tolerated = nullptr;

static std::optional<AbilityBuild> make_ability_cascade(const data::Catalog& cat, const std::string& abil_id,
                                                        bool& cascade) {
    cascade = false;
    if (const data::Catalog::Entry* re = cat.find("CAbil", abil_id);
        re && re->tag.rfind("CAbilRedirect", 0) == 0) {
        const std::string target = cat.scalar("CAbil", abil_id, "Abil").value_or("");
        if (target.empty()) return std::nullopt;
        AbilityBuild b;
        b.def.kind = sim::EffectKind::RedirectPassengers;
        std::string low = target;
        for (char& c : low)
            if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        if (low == "stop") b.def.redirect_order = 0xFE;
        else if (low == "attack") b.def.redirect_order = std::uint8_t(sim::OrderType::Attack);
        else b.def.redirect_tag = behavior_id_hash(target);
        b.def.abil_tag = behavior_id_hash(abil_id);
        return b;
    }
    if (auto m = cat.morph_spec(abil_id)) {
        AbilityBuild b;
        b.def.kind = sim::EffectKind::Morph;
        b.def.duration = Fixed::from_double(m->morph_time);
        b.spawn_unit = m->target;
        if (!m->finish_effect.empty()) {
            if (auto lf = cat.effect_vital_fraction(m->finish_effect, "Life"); lf && *lf > 0)
                b.def.morph_heal_life_frac = Fixed::from_double(*lf);
            if (auto sf = cat.effect_vital_fraction(m->finish_effect, "Shields"); sf && *sf > 0)
                b.def.morph_heal_shield_frac = Fixed::from_double(*sf);
        }
        b.energy_cost = cabil_energy(cat, abil_id);
    b.life_cost = cabil_life(cat, abil_id);
        b.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, b);
        return b;
    }

    static const bool kRevealSearchOld = std::getenv("OMC_SCAN_VISION_OLD") != nullptr;
    if (auto rv = cat.reveal_ability(abil_id); rv.found && (kRevealSearchOld || rv.search_radius <= 0)) {
        AbilityBuild b;
        b.def.kind = sim::EffectKind::Reveal;
        b.def.radius = Fixed::from_double(rv.search_radius > 0 ? rv.search_radius : rv.reveal_radius);
        b.def.duration = Fixed::from_double(rv.duration);
        if (std::getenv("OMC_REVEAL_EDGE_OLD") == nullptr) {
            const std::string root = cat.cabil_effect_link(abil_id);
            if (!root.empty() && (!cat.actors_on("Effect", root, "Start").empty() || !cat.actors_on("Effect", root, "Stop").empty()))
                b.def.fx_tag = behavior_id_hash(root);
        }
        b.def.reveal_detect = rv.detect;
        if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
            b.def.range = Fixed::parse(*r);
        b.energy_cost = cabil_energy(cat, abil_id);
        b.life_cost = cabil_life(cat, abil_id);
        b.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, b);
        return b;
    }

    if (auto ob = cat.placed_obstacle_spec(abil_id)) {
        if (ob->ok()) {
            AbilityBuild b;
            b.def.kind = sim::EffectKind::CreateUnit;
            b.def.spawn_count = 1;
            b.spawn_unit = ob->unit;
            b.def.spawn_blocks_ground = true;
            b.def.spawn_unit_tag = sim::type_identity(ob->unit);
            b.def.radius = Fixed::from_double(ob->radius);
            b.def.duration = Fixed::from_double(ob->duration);
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty()) b.def.range = Fixed::parse(*r);
            b.energy_cost = Fixed::from_double(ob->energy);
            b.life_cost = cabil_life(cat, abil_id);
            parse_ability_filters(cat, abil_id, b);
            b.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, b);
            return b;
        }
    }

    if (auto bs = cat.build_spec(abil_id)) {
        AbilityBuild b;
        b.def.kind = sim::EffectKind::CreateUnit;
        b.def.spawn_count = 1;
        b.spawn_unit = bs->unit;
        b.spawn_requires_creep = cat.creep_source_radius(bs->unit) > 0;
        b.energy_cost = Fixed::from_double(bs->energy);
        b.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, b);
        return b;
    }

    if (auto ps = cat.phase_shift_spec(abil_id); ps.found) {
        AbilityBuild b;
        b.def.kind = sim::EffectKind::PhaseShift;
        b.def.duration = Fixed::from_double(ps.duration);
        b.def.spawn_count = 1;
        if (!ps.caster_behavior.empty()) {
            b.def.behavior_tag = behavior_id_hash(ps.caster_behavior);
            b.def.period = Fixed::from_double(ps.caster_duration);
        }
        if (!ps.cancel_behavior.empty()) b.def.phase_cancel_tag = behavior_id_hash(ps.cancel_behavior);
        b.spawn_unit = ps.shade;
        if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
            b.def.range = Fixed::parse(*r);
        b.energy_cost = cabil_energy(cat, abil_id);
        b.life_cost = cabil_life(cat, abil_id);
        b.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, b);
        return b;
    }

    if (auto iv = cat.inject_spec(abil_id); iv.found) {
        AbilityBuild b;
        b.def.kind = sim::EffectKind::Inject;
        b.def.duration = Fixed::from_double(iv.delay);
        b.def.spawn_count = iv.count;
        b.def.period = Fixed::from_double(iv.stun);
        b.def.inject_stack_max = iv.stack_max;
        b.def.inject_stack_delay = Fixed::from_double(iv.stack_delay);
        if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
            b.def.range = Fixed::parse(*r);
        b.energy_cost = cabil_energy(cat, abil_id);
        b.life_cost = cabil_life(cat, abil_id);
        b.cooldown = cabil_cooldown(cat, abil_id);
        b.requires_spawner_target = true;
        bind_cast_times(cat, abil_id, b);
        return b;
    }

    if (auto mc = cat.mule_calldown_spec(abil_id); mc.found) {
        AbilityBuild b;
        b.def.kind = sim::EffectKind::CreateUnit;
        b.def.spawn_count = 1;
        b.def.spawn_snap_resource = true;
        b.spawn_unit = mc.unit;
        b.spawn_life = Fixed::from_double(mc.life);
        {
            std::vector<std::pair<std::string, double>> q;
            for (const core::XmlNode& f : cat.resolved("CAbil", abil_id))
                if (f.name == "Effect")
                    if (const std::string* v = f.attr("value"); v && !v->empty()) q.emplace_back(*v, 0.0);
            auto seen = [&](const std::string& id) {
                for (const auto& e : q)
                    if (e.first == id) return true;
                return false;
            };
            for (std::size_t qi = 0; qi < q.size() && qi < 96; ++qi) {
                const std::string id = q[qi].first;
                const double at = q[qi].second;
                double later = at;
                if (cat.effect_subclass(id) == "CreatePersistent") {
                    const double per = cat.array_links("CEffect", id, "PeriodicPeriodArray").empty()
                                           ? 0.0
                                           : std::strtod(cat.array_links("CEffect", id, "PeriodicPeriodArray")[0].c_str(), nullptr);
                    later += cat.scalar_num("CEffect", id, "InitialDelay").value_or(0.0) +
                             cat.scalar_num("CEffect", id, "PeriodCount").value_or(0.0) * per +
                             cat.scalar_num("CEffect", id, "ExpireDelay").value_or(0.0);
                }
                for (const core::XmlNode& f : cat.resolved("CEffect", id)) {
                    const bool after = f.name == "FinalEffect" || f.name == "ExpireEffect";
                    for (const char* key : {"value", "Effect"})
                        if (const std::string* v = f.attr(key); v && !v->empty() && cat.find("CEffect", *v) && !seen(*v))
                            q.emplace_back(*v, after ? later : at);
                }
            }
            std::vector<std::string> listened;
            for (const auto& e : q)
                for (const data::Catalog::ActorSubscription& s : cat.actors_on("Effect", e.first, "Start"))
                    for (const data::Catalog::ActorRule& r : cat.actor_rules(s.actor, s.family))
                        if (r.head == "Effect" && r.sub == "Start") listened.push_back(r.subject);
            for (const auto& e : q)
                if (!cat.actors_on("Effect", e.first, "Start").empty() ||
                    std::find(listened.begin(), listened.end(), e.first) != listened.end())
                    b.def.fx_spawn_tags.emplace_back(behavior_id_hash(e.first), Fixed::from_double(e.second));
            if (!OMC_ENV_ONCE("OMC_MULE_DROP_OLD")) {
                double land = 0.0;
                for (const auto& e : q)
                    if (cat.effect_subclass(e.first) == "IssueOrder" && e.second > land) land = e.second;
                b.def.spawn_delay = Fixed::from_double(land);
                b.def.spawn_snap_unit_only = true;
            }
        }
        if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
            b.def.range = Fixed::parse(*r);
        b.energy_cost = cabil_energy(cat, abil_id);
        b.life_cost = cabil_life(cat, abil_id);
        b.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, b);
        return b;
    }

    static const bool kLocustOld = std::getenv("OMC_SPAWN_OFFSET_OLD") != nullptr;
    if (auto it = cat.infested_terran_spec(abil_id);
        it.found && !it.unit.empty() && (kLocustOld || cat.effect_subclass(cat.cabil_effect_link(abil_id)) == "CreateUnit")) {
        AbilityBuild b;
        b.def.kind = sim::EffectKind::CreateUnit;
        b.def.spawn_count = it.count < 1 ? 1 : it.count;
        b.spawn_unit = it.unit;
        b.spawn_life = Fixed::from_double(it.life);
        if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
            b.def.range = Fixed::parse(*r);
        b.energy_cost = cabil_energy(cat, abil_id);
        b.life_cost = cabil_life(cat, abil_id);
        b.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, b);
        return b;
    }

    const std::string eff = cat.cabil_effect_link(abil_id);

    if (auto rc = cat.recall_spec(abil_id)) {
        AbilityBuild b;
        sim::EffectNode tp;
        tp.kind = sim::EffectKind::Teleport;
        tp.teleport_to_source = true;
        sim::EffectNode ea;
        ea.kind = sim::EffectKind::EnumArea;
        ea.radius = Fixed::from_double(rc->radius);
        ea.search_affiliation = cat.effect_search_affiliation(rc->search_effect);
        ea.search_exclude_structure =
            cat.effect_search_excludes_structure(rc->search_effect);
        ea.children = {0};
        b.tree = {tp, ea};
        b.tree_root = 1;
        if (!OMC_ENV_ONCE("OMC_RECALL_DELAY_OLD") && rc->delay > 0) {
            sim::EffectNode wait;
            wait.kind = sim::EffectKind::Teleport;
            wait.teleport_to_source = true;
            wait.teleport_delay = Fixed::from_double(rc->delay);
            wait.children = {0};
            sim::EffectNode set;
            set.kind = sim::EffectKind::Set;
            b.tree = {tp, wait};
            if (auto hb = rc->hold_behavior.empty() ? std::nullopt : cat.behavior_buff(rc->hold_behavior)) {
                sim::EffectNode hold;
                hold.kind = sim::EffectKind::ApplyBehavior;
                hold.duration = Fixed::from_double(rc->delay);
                hold.behavior_tag = behavior_id_hash(rc->hold_behavior);
                hold.beh_root = hb->root;
                hold.beh_stun = hb->stun;
                hold.beh_suppress_attack = hb->suppress_attack;
                hold.beh_uncommandable = hb->uncommandable;
                hold.beh_disable_abils = hb->disable_abils;
                hold.beh_suppress_passenger = hb->suppress_passenger;
                b.tree.push_back(hold);
                set.children = {2, 1};
            } else {
                set.children = {1};
            }
            b.tree.push_back(set);
            ea.children = {sim::EffectRef(b.tree.size() - 1)};
            b.tree.push_back(ea);
            b.tree_root = int32_t(b.tree.size() - 1);
        }
        b.def.kind = sim::EffectKind::EnumArea;
        if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
            b.def.range = Fixed::parse(*r);
        b.energy_cost = cabil_energy(cat, abil_id);
        b.life_cost = cabil_life(cat, abil_id);
        b.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, b);
        return b;
    }

    if (auto ctb = cat.effect_control_transfer_behavior(eff)) {
        if (auto bb = cat.behavior_buff(*ctb)) {
            AbilityBuild b;
            b.def.kind = sim::EffectKind::ApplyBehavior;
            b.def.duration = Fixed::from_double(bb->duration);
            b.def.beh_control_transfer = true;
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
                b.def.range = Fixed::parse(*r);
            b.energy_cost = cabil_energy(cat, abil_id);
            b.life_cost = cabil_life(cat, abil_id);
            b.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, b);
            parse_ability_filters(cat, abil_id, b);
            parse_ability_validators(cat, eff, b);
            parse_ability_autocast_validators(cat, abil_id, b);
            return b;
        }
    }

    if (cat.effect_subclass(eff) == "Set" && (set_launches_missile(cat, eff, 0) || set_channels(cat, eff, 0))) {
        AbilityBuild mine;
        if (build_effect(cat, eff, mine) >= 0) {
            mine.def.kind = mine.tree[mine.tree_root].kind;
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
                mine.def.range = Fixed::parse(*r);
            mine.energy_cost = cabil_energy(cat, abil_id);
            mine.life_cost = cabil_life(cat, abil_id);
            mine.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, mine);
            parse_ability_filters(cat, abil_id, mine);
            parse_ability_validators(cat, eff, mine);
            parse_ability_autocast_validators(cat, abil_id, mine);
            return mine;
        }
    }
    if (cat.effect_subclass(eff) == "LaunchMissile") {
        AbilityBuild missile;
        static const bool kLaunchOld = std::getenv("OMC_LAUNCH_EFFECT_OLD") != nullptr;
        if (!kLaunchOld && !cat.scalar("CEffect", eff, "LaunchEffect").value_or("").empty()) {
            missile.full_tree = true;
            g_full_validators = true;
            g_full_tolerated = &missile.tolerated;
            const int32_t whole = build_effect(cat, eff, missile);
            g_full_validators = false;
            g_full_tolerated = nullptr;
            if (whole < 0 || !missile.unbuilt.empty()) missile = AbilityBuild();
            for (sim::EffectNode& fn : missile.tree)
                if (std::find(missile.frame_refs.begin(), missile.frame_refs.end(), fn.frame_tag) != missile.frame_refs.end())
                    fn.frame_saved = true;
        }
        if ((missile.tree.empty() ? build_effect(cat, eff, missile) : missile.tree_root) >= 0 &&
            (missile.tree[missile.tree_root].kind == sim::EffectKind::EnumArea ||
             missile.tree[missile.tree_root].kind == sim::EffectKind::LaunchMissile)) {
            missile.def.kind = missile.tree[missile.tree_root].kind;
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
                missile.def.range = Fixed::parse(*r);
            missile.energy_cost = cabil_energy(cat, abil_id);
            missile.life_cost = cabil_life(cat, abil_id);
            missile.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, missile);
            parse_ability_filters(cat, abil_id, missile);
            parse_ability_validators(cat, eff, missile);
            return missile;
        }
    }
    if (cat.effect_subclass(eff) == "EnumArea" && (kRevealSearchOld || !cat.reveal_ability(abil_id).found)) {
        AbilityBuild area;
        if (build_effect(cat, eff, area) >= 0) {
            area.def.kind = area.tree[area.tree_root].kind;
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
                area.def.range = Fixed::parse(*r);
            area.energy_cost = cabil_energy(cat, abil_id);
            area.life_cost = cabil_life(cat, abil_id);
            area.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, area);
            parse_ability_filters(cat, abil_id, area);
            parse_ability_validators(cat, eff, area);
            return area;
        }
    }
    if (cat.effect_subclass(eff) == "UseCalldown") {
        AbilityBuild cd;
        if (build_effect(cat, eff, cd) >= 0) {
            cd.def.kind = cd.tree[cd.tree_root].kind;
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
                cd.def.range = Fixed::parse(*r);
            cd.energy_cost = cabil_energy(cat, abil_id);
            cd.life_cost = cabil_life(cat, abil_id);
            cd.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, cd);
            parse_ability_filters(cat, abil_id, cd);
            parse_ability_validators(cat, eff, cd);
            return cd;
        }
    }
    if (cat.effect_subclass(eff) == "Teleport") {
        AbilityBuild tp;
        if (build_effect(cat, eff, tp) >= 0) {
            tp.def.kind = tp.tree[tp.tree_root].kind;
            if (auto r = cat.scalar_num("CEffect", eff, "Range"); r && *r > 0)
            {
                tp.def.range = Fixed::from_double(*r);
                static const bool kReachOld = std::getenv("OMC_BLINK_REACH_OLD") != nullptr;
                if (!kReachOld)
                    if (auto ar = cat.scalar("CAbil", abil_id, "Range"); ar && !ar->empty() && Fixed::parse(*ar) > tp.def.range)
                        tp.def.range = Fixed::parse(*ar);
            }
            else if (auto ar = cat.scalar("CAbil", abil_id, "Range"); ar && !ar->empty())
                tp.def.range = Fixed::parse(*ar);
            tp.energy_cost = cabil_energy(cat, abil_id);
            tp.life_cost = cabil_life(cat, abil_id);
            tp.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, tp);
            parse_ability_filters(cat, abil_id, tp);
            parse_ability_validators(cat, eff, tp);
            return tp;
        }
    }
    if (cat.effect_subclass(eff) == "CreateHealer") {
        AbilityBuild heal;
        if (build_effect(cat, eff, heal) >= 0) {
            heal.def.kind = heal.tree[heal.tree_root].kind;
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
                heal.def.range = Fixed::parse(*r);
            heal.energy_cost = cabil_energy(cat, abil_id);
            heal.life_cost = cabil_life(cat, abil_id);
            heal.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, heal);
            parse_ability_filters(cat, abil_id, heal);
            parse_ability_autocast_validators(cat, abil_id, heal);
            return heal;
        }
    }

    if (cat.effect_subclass(eff) == "CreatePersistent" && cat.effect_flag_set(eff, "Channeled") &&
        cat.persistent_applies_stun(eff)) {
        auto pc = cat.scalar_num("CEffect", eff, "PeriodCount");
        auto pp = cat.scalar_num("CEffect", eff, "PeriodicPeriodArray");
        if (pc && pp && *pc > 0 && *pp > 0) {
            AbilityBuild lift;
            lift.def.kind = sim::EffectKind::ApplyBehavior;
            lift.def.duration = Fixed::from_double((*pc) * (*pp));
            lift.def.beh_stun = true;
            lift.def.beh_lift = cat.persistent_applies_airlift(eff);
            static const bool kLiftHeightOld = std::getenv("OMC_LIFT_HEIGHT_OLD") != nullptr;
            if (!kLiftHeightOld && lift.def.beh_lift) {
                const data::Catalog::AirLift al = cat.persistent_airlift(eff);
                lift.def.lift_height = Fixed::from_double(al.height);
                lift.def.lift_up = Fixed::from_double(al.up);
                lift.def.lift_down = Fixed::from_double(al.down);
            }
            static const bool kLiftEdgeOld = std::getenv("OMC_CHANNEL_LIFT_EDGE_OLD") != nullptr;
            if (!kLiftEdgeOld && (!cat.actors_on("Effect", eff, "Start").empty() || !cat.actors_on("Effect", eff, "Stop").empty())) {
                lift.def.fx_tag = behavior_id_hash(eff);
                lift.def.fx_hold = true;
            }
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
                lift.def.range = Fixed::parse(*r);
            lift.energy_cost = cabil_energy(cat, abil_id);
            lift.life_cost = cabil_life(cat, abil_id);
            lift.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, lift);
            parse_ability_filters(cat, abil_id, lift);
            return lift;
        }
    }

    if (auto pull = cat.abduct_pull_time(abil_id)) {
        AbilityBuild yank;
        yank.def.kind = sim::EffectKind::Force;
        yank.def.duration = Fixed::from_double(*pull);
        if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
            yank.def.range = Fixed::parse(*r);
        yank.energy_cost = cabil_energy(cat, abil_id);
        yank.life_cost = cabil_life(cat, abil_id);
        yank.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, yank);
        parse_ability_filters(cat, abil_id, yank);
        return yank;
    }

    if (cat.effect_subclass(eff) == "CreatePersistent") {
        bool precursor_jump = false;
        for (const std::string& pe : cat.array_links("CEffect", eff, "PeriodicEffectArray"))
            if (cat.effect_subclass(pe) == "CreateUnit")
                for (const core::XmlNode& f : cat.resolved("CEffect", pe))
                    if (f.name == "CreateFlags" && f.attr_or("index", "") == "Precursor" && f.attr_or("value", "1") != "0")
                        precursor_jump = true;
        if (precursor_jump) {
            AbilityBuild jump;
            if (build_effect(cat, eff, jump) >= 0) {
                jump.def.kind = jump.tree[jump.tree_root].kind;
                if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty()) jump.def.range = Fixed::parse(*r);
                jump.energy_cost = cabil_energy(cat, abil_id);
                jump.life_cost = cabil_life(cat, abil_id);
                jump.cooldown = cabil_cooldown(cat, abil_id);
                bind_cast_times(cat, abil_id, jump);
                parse_ability_filters(cat, abil_id, jump);
                return jump;
            }
        }
    }
    if (cat.effect_subclass(eff) == "CreatePersistent" && !cat.effect_damage(eff)) {
        if (auto beh = cat.effect_apply_behavior(eff)) {
            const auto dr = cat.behavior_damage_response(*beh);
            const auto bb = cat.behavior_buff(*beh);
            cat_persist_tmp per_v;
            per_v.count = int(cat.scalar_num("CEffect", eff, "PeriodCount").value_or(0));
            if (auto pp = cat.array_links("CEffect", eff, "PeriodicPeriodArray"); !pp.empty() && !pp[0].empty())
                per_v.period = std::strtod(pp[0].c_str(), nullptr);
            for (const std::string& pe : cat.array_links("CEffect", eff, "PeriodicEffectArray")) {
                for (const core::XmlNode& n : cat.resolved("CEffect", pe))
                    if (n.name == "AreaArray")
                        if (const std::string* r = n.attr("Radius"); r && !r->empty()) per_v.radius = std::strtod(r->c_str(), nullptr);
                if (per_v.radius > 0) break;
            }
            const cat_persist_tmp* per = &per_v;
            if (dr.present && dr.modify_amount < 0 && bb && per->radius > 0 && per->period > 0 && per->count > 0) {
                AbilityBuild g;
                sim::EffectNode apply;
                apply.kind = sim::EffectKind::ApplyBehavior;
                apply.duration = Fixed::from_double(bb->duration);
                apply.beh_resp_amount = Fixed::from_double(dr.modify_amount);
                apply.beh_resp_kinds = dr.kinds;
                sim::EffectNode field;
                field.kind = sim::EffectKind::CreatePersistent;
                field.radius = Fixed::from_double(per->radius);
                field.period = Fixed::from_double(per->period);
                field.period_count = per->count;
                field.periodic = 0;
                field.persist_allies = true;
                field.persist_follow_source = true;
                field.fx_tag = behavior_id_hash(eff);
                apply.fx_beh_tag = behavior_id_hash(*beh);
                g.tree = {apply, field};
                g.tree_root = 1;
                g.def.kind = sim::EffectKind::CreatePersistent;
                g.def.radius = field.radius;
                g.def.period = field.period;
                g.def.period_count = field.period_count;
                g.energy_cost = cabil_energy(cat, abil_id);
                g.life_cost = cabil_life(cat, abil_id);
                g.cooldown = cabil_cooldown(cat, abil_id);
                bind_cast_times(cat, abil_id, g);
                return g;
            }
        }
    }

    cascade = true;
    AbilityBuild b;
    if (auto per = cat.effect_persistent(eff)) {
        b.def.kind = sim::EffectKind::CreatePersistent;
        b.def.amount = Fixed::from_double(per->amount);
        b.def.radius = Fixed::from_double(per->radius);
        b.def.period = Fixed::from_double(per->period);
        b.def.period_count = per->count;
        b.def.persist_affiliation = per->affiliation;
        b.def.persist_excludes_structure = per->excludes_structure;
        std::string field = eff;
        {
            std::vector<std::string> q{eff};
            for (std::size_t qi = 0; qi < q.size() && qi < 64; ++qi) {
                if (cat.effect_subclass(q[qi]) == "CreatePersistent") {
                    field = q[qi];
                    break;
                }
                for (const core::XmlNode& f : cat.resolved("CEffect", q[qi]))
                    for (const char* key : {"value", "Effect"})
                        if (const std::string* v = f.attr(key); v && !v->empty() && cat.find("CEffect", *v) &&
                                                                std::find(q.begin(), q.end(), *v) == q.end())
                            q.push_back(*v);
            }
        }
        if (!cat.actors_on("Effect", field, "Start").empty() || !cat.actors_on("Effect", field, "Stop").empty())
            b.def.fx_tag = behavior_id_hash(field);
        if (b.def.amount.raw() > 0) {
            sim::EffectNode dmg;
            dmg.kind = sim::EffectKind::Damage;
            dmg.amount = b.def.amount;
            sim::EffectNode pers;
            pers.kind = sim::EffectKind::CreatePersistent;
            pers.amount = b.def.amount;
            pers.radius = b.def.radius;
            pers.period = b.def.period;
            pers.period_count = b.def.period_count;
            pers.persist_affiliation = b.def.persist_affiliation;
            pers.persist_excludes_structure = b.def.persist_excludes_structure;
            pers.persist_src = behavior_id_hash(eff);
            pers.periodic = 0;
            b.tree = {dmg, pers};
            b.tree_root = 1;
            static const bool kVictimBuff = std::getenv("OMC_PERSIST_NO_VICTIM_BUFF") == nullptr;
            const std::optional<std::string> vb = kVictimBuff ? cat.effect_apply_behavior(eff) : std::nullopt;
            const auto vbb = vb ? cat.behavior_buff(*vb) : std::nullopt;
            if (vb && vbb && vbb->duration > 0.0) {
                sim::EffectNode buff;
                buff.kind = sim::EffectKind::ApplyBehavior;
                buff.duration = Fixed::from_double(vbb->duration);
                buff.behavior_tag = behavior_id_hash(*vb);
                sim::EffectNode both;
                both.kind = sim::EffectKind::Set;
                both.children = {0, 1};
                sim::EffectNode field_node = b.tree[1];
                field_node.periodic = 2;
                b.tree = {b.tree[0], buff, both, field_node};
                b.tree_root = 3;
            }
        }
    } else if (auto dmg = cat.effect_damage(eff)) {
        b.def.kind = sim::EffectKind::Damage;
        b.def.amount = cat.effect_subclass(eff) == "Damage"
                           ? Fixed::from_double(cat.effect_amount(eff).value_or(double(*dmg)))
                           : Fixed::from_int(*dmg);
    } else if (auto frac = cat.effect_energy_fraction(eff); frac && *frac > 0) {
        b.def.kind = sim::EffectKind::ModifyEnergy;
        b.def.energy_fraction = Fixed::from_double(*frac);
        if (const auto ec = cat.effect_energy_vital_change(eff)) {
            b.def.energy_change = Fixed::from_double(ec->energy);
            b.def.energy_change_frac = Fixed::from_double(ec->energy_frac);
        }
    } else if (auto heal = cat.effect_life_change(eff); heal && *heal > 0) {
        b.def.kind = sim::EffectKind::Heal;
        b.def.amount = Fixed::from_double(*heal);
    } else if (auto beh = cat.effect_apply_behavior(eff)) {
        auto bb = cat.behavior_buff(*beh);
        if (!bb) return std::nullopt;
        b.def.kind = sim::EffectKind::ApplyBehavior;
        b.def.behavior_tag = behavior_id_hash(*beh);
        b.def.duration = Fixed::from_double(cat.effect_apply_duration(eff).value_or(bb->duration));
        b.def.move_speed_mult = Fixed::from_double(bb->move_speed_mult);
        b.def.attack_speed_mult = Fixed::from_double(bb->attack_speed_mult);
        b.def.beh_root = bb->root;
        b.def.beh_stun = bb->stun;
        b.def.beh_suppress_attack = bb->suppress_attack;
        b.def.beh_invulnerable = bb->invulnerable;
        b.def.beh_uncommandable = bb->uncommandable;
        b.def.beh_untargetable = bb->untargetable;
        b.def.beh_suppress_cloak = bb->suppress_cloak;
        b.def.beh_disable_abils = bb->disable_abils;
        b.def.beh_disable_production = bb->disable_production;
        b.def.beh_disable_research = bb->disable_research;
        b.def.beh_disable_morph = bb->disable_morph;
        b.def.beh_disable_transport = bb->disable_transport;
        b.def.beh_weapon_range = sim::Fixed::from_double(bb->weapon_range_bonus);
        b.def.beh_decel_mult = sim::Fixed::from_double(bb->decel_mult);
        b.def.beh_accel_mult = sim::Fixed::from_double(bb->accel_mult);
        b.def.beh_speed_bonus = sim::Fixed::from_double(bb->move_speed_bonus);
        b.def.beh_accel_bonus = sim::Fixed::from_double(bb->accel_bonus);
        b.def.beh_decel_bonus = sim::Fixed::from_double(bb->decel_bonus);
        buff_attr_bonus(*bb, b.def.beh_wpn_bonus_attr, b.def.beh_wpn_bonus_amount);
        b.def.beh_suppress_collision = bb->suppress_collision;
        b.def.beh_suppress_passenger = bb->suppress_passenger;
        b.def.beh_no_life_regen = bb->no_life_regen;
        b.def.beh_no_shield_regen = bb->no_shield_regen;
        b.def.beh_no_energy_regen = bb->no_energy_regen;
        b.def.beh_speed_cap = bb->move_speed_max >= 0.0 ? sim::Fixed::from_double(bb->move_speed_max)
                                                        : sim::Fixed::from_int(-1);
        b.def.beh_disable_spawner = bb->disable_spawner;
        for (const std::string& a : bb->disabled_abils) b.def.beh_disabled_abils.push_back(behavior_id_hash(a));
        for (const std::string& a : bb->disabled_weapons) b.def.beh_disabled_weapons.push_back(behavior_id_hash(a));
        b.def.beh_benign = bb->benign;
        b.def.beh_summoned = bb->summoned;
        b.def.beh_passive = bb->passive;
        b.def.beh_life_armor = sim::Fixed::from_double(bb->life_armor_bonus);
        b.def.beh_shield_armor = sim::Fixed::from_double(bb->shield_armor_bonus);
        b.def.beh_dmg_per_tick = Fixed::from_double(bb->dmg_per_tick);
        b.def.beh_rate_mult = Fixed::from_double(bb->rate_mult);
        b.def.beh_dmg_period = Fixed::from_double(bb->dmg_period);
        if (bb->move_speed_mult == 1.0)
            if (auto slow = cat.effect_movement_slow_behavior(eff))
                if (auto sb = cat.behavior_buff(*slow); sb && sb->move_speed_mult < 1.0)
                    b.def.move_speed_mult = Fixed::from_double(sb->move_speed_mult);
    } else if (auto cu = cat.effect_create_unit(eff)) {
        b.def.kind = sim::EffectKind::CreateUnit;
        b.def.spawn_count = cu->count;
        b.def.spawn_range = sim::Fixed::from_double(cu->spawn_range);
        b.def.spawn_neutral = cu->spawn_owner == data::Catalog::SpawnOwner::Neutral;
        b.spawn_unit = cu->unit;
        for (const std::string& beh : cat.effect_apply_behaviors(cu->spawn_effect)) {
            if (auto bb = cat.behavior_buff(beh); bb && bb->duration > 0 && b.spawn_life.raw() == 0)
                b.spawn_life = Fixed::from_double(bb->duration);
            if (const double f = cat.behavior_damage_response(beh).fraction; f > 0 && f != 1.0)
                b.spawn_dmg_fraction = Fixed::from_double(f);
            if (cat.behavior_no_damage_dealt(beh)) b.spawn_no_damage = true;
            b.spawn_behaviors.push_back(beh);
        }
    } else {
        return std::nullopt;
    }
    if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
        b.def.range = Fixed::parse(*r);
    b.energy_cost = cabil_energy(cat, abil_id);
    b.life_cost = cabil_life(cat, abil_id);
    b.cooldown = cabil_cooldown(cat, abil_id);
    bind_cast_times(cat, abil_id, b);
    parse_ability_filters(cat, abil_id, b);
    parse_ability_validators(cat, eff, b);
    return b;
}

namespace {
bool local_is_point(const AbilityBuild& b, int32_t idx) {
    if (idx < 0 || idx >= int32_t(b.tree.size())) return false;
    const sim::EffectNode& n = b.tree[idx];
    if (n.kind == sim::EffectKind::EnumArea) return true;
    if (n.kind == sim::EffectKind::LaunchMissile)
        return n.missile_impact_loc == 1 || n.missile_impact_loc == 3;
    if (n.kind == sim::EffectKind::Set && !n.children.empty())
        return local_is_point(b, n.children[0]);
    return false;
}

std::string effect_cap_value(const data::Catalog& cat, const std::string& eff, const char* field);
bool persistent_steps_from_source(const data::Catalog& cat, const std::string& eff) {
    if (cat.effect_subclass(eff) != "CreatePersistent") return false;
    if (cat.array_links("CEffect", eff, "PeriodicOffsetArray").empty()) return false;
    if (effect_cap_value(cat, eff, "WhichLocation") != "SourcePoint") return false;
    for (const std::string& pp : cat.array_links("CEffect", eff, "PeriodicPeriodArray"))
        if (std::strtod(pp.c_str(), nullptr) > 0.0) return true;
    return false;
}
std::string effect_cap_value(const data::Catalog& cat, const std::string& eff, const char* field) {
    const auto& kids = cat.resolved("CEffect", eff);
    for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
        if (it->name != field) continue;
        if (const std::string* v = it->attr("Value")) return *v;
        if (const std::string* v = it->attr("value")) return *v;
        return {};
    }
    return {};
}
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
            if (t == "Visible" && !kVisOld) { n.search_visible = h == 0 ? 1 : 2; continue; }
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
                         std::vector<std::string>& tolerated) {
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
            else if (!in(a.first, kAttrs, n_attrs) &&
                (kBlindOld || !in(a.first, kAttrsNew, sizeof(kAttrsNew) / sizeof(kAttrsNew[0]) - (std::getenv("OMC_SPEED_BONUS_OLD") ? 3 : 0))))
                out.push_back("Modification." + a.first);
        for (const core::XmlNode& g : m.children) {
            const std::string idx = g.attr_or("index", ""), val = g.attr_or("value", "");
            if (in(g.name, kAttrs, n_attrs) || g.name == "RateMultiplierArray" ||
                g.name == "WeaponDisableArray" || g.name == "AbilLinkDisableArray")
                continue;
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
                if (val == "SpawnLarva") continue;
            }
            const std::string what = "Modification." + g.name + (idx.empty() ? std::string() : "[" + idx + "]");
            const bool soft = g.name == "AbilLinkEnableArray" || g.name == "AbilClassEnableArray" ||
                              g.name == "BehaviorLinkDisableArray" ||
                              (g.name == "StateFlags" && (idx == "SuppressDetection" || idx == "SuppressRadar"));
            (soft ? tolerated : out).push_back(what);
        }
    }
}

static int compare_code(const std::string& cmp) {
    if (cmp == "EQ") return 0;
    if (cmp == "NE") return 1;
    if (cmp == "LT") return 2;
    if (cmp == "LE") return 3;
    if (cmp == "GT") return 4;
    if (cmp == "GE") return 5;
    return -1;
}

static std::string validator_cap(const data::Catalog& cat, const std::string& vid, const std::string& tag,
                                 const char* field) {
    const auto& kids = cat.resolved("CValidator", vid);
    for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
        if (it->name != field) continue;
        if (const std::string* v = it->attr("Value")) return *v;
        if (const std::string* v = it->attr("value")) return *v;
        return {};
    }
    if (auto d = cat.tag_default_scalar(tag, field); d && !d->empty()) return *d;
    return {};
}

static std::uint8_t location_slot(const std::string& where) {
    if (where.rfind("Source", 0) == 0 || where.rfind("Caster", 0) == 0 || where.rfind("Origin", 0) == 0) return 1;
    return 0;
}

static bool unit_is_air_only(const data::Catalog& cat, const std::string& unit_id) {
    bool air = false, ground = false;
    for (const core::XmlNode& n : cat.resolved("CUnit", unit_id)) {
        if (n.name != "PlaneArray") continue;
        const std::string* idx = n.attr("index");
        if (!idx) continue;
        const std::string v = n.attr_or("value", "1");
        const bool on = !(v.empty() || v == "0");
        if (*idx == "Air") air = on;
        else if (*idx == "Ground") ground = on;
    }
    return air && !ground;
}

bool g_weapon_tree = false;
bool g_launch_effect = false;
std::string g_weapon_display;
bool g_autocast_validators = false;
int compile_validator(const data::Catalog& cat, const std::string& vid, std::vector<sim::ValidatorOp>& ops,
                      int depth, bool inverted, bool strict = false, bool skip_dash = false);

int compile_validator(const data::Catalog& cat, const std::string& vid, std::vector<sim::ValidatorOp>& ops,
                      int depth, bool inverted, bool strict, bool skip_dash) {
    if (vid.empty() || depth > 8) return -1;
    const data::Catalog::Entry* ve = cat.find("CValidator", vid);
    if (!ve) return -1;
    sim::ValidatorOp op;
    op.negate = cat.scalar("CValidator", vid, "Negate").value_or("0") == "1";
    op.on_caster = which_unit(cat, "CValidator", vid).on_caster();
    static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    static const bool kValidatorExtOld = std::getenv("OMC_VALIDATOR_EXT_OLD") != nullptr;
    if (!kBlindOld && which_unit(cat, "CValidator", vid).value == "Source") op.on_source = true;
    const std::string& tag = ve->tag;
    if (!kBlindOld && tag == "CValidatorUnitCompareOrderCount") {
        const std::string link = cat.scalar("CValidator", vid, "AbilLink").value_or("");
        const int code = compare_code(validator_field(cat, vid, tag, "Compare", "EQ"));
        if (link.empty() || code < 0) return -1;
        op.kind = sim::ValidatorOp::OrderCount;
        op.abil_tag = behavior_id_hash(link);
        op.cmp = std::uint8_t(code);
        op.count_value = std::atoi(validator_field(cat, vid, tag, "Value", "0").c_str());
        ops.push_back(std::move(op));
        return int(ops.size()) - 1;
    }
    if (!kBlindOld && tag == "CValidatorUnitOrderQueue") {
        const std::string link = cat.scalar("CValidator", vid, "AbilLink").value_or("");
        std::string low = link;
        for (char& c : low)
            if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        static const bool kLoadOrderOld = std::getenv("OMC_LOAD_ORDER_VALIDATOR_OLD") != nullptr;
        const data::Catalog::Entry* le = link.empty() ? nullptr : cat.find("CAbil", link);
        const bool load_link = !kLoadOrderOld && le && le->tag == "CAbilTransport";
        if (!link.empty() && !load_link && low != "attack" && low != "move" && low != "patrol" && low != "gather" && low != "harvest" && low != "stop") {
            const bool find = cat.scalar("CValidator", vid, "Find").value_or("1") != "0";
            op.kind = sim::ValidatorOp::OrderCount;
            op.abil_tag = behavior_id_hash(link);
            op.cmp = std::uint8_t(find ? 4 : 0);
            op.count_value = 0;
            ops.push_back(std::move(op));
            return int(ops.size()) - 1;
        }
    }
    if (tag == "CValidatorCombine") {
        op.kind = validator_field(cat, vid, tag, "Type", "Or") == "And" ? sim::ValidatorOp::And
                                                                         : sim::ValidatorOp::Or;
        const bool inv = inverted != op.negate;
        const bool may_drop = (op.kind == sim::ValidatorOp::And) != inv;
        for (const std::string& c : cat.array_links("CValidator", vid, "CombineArray")) {
            const int k = compile_validator(cat, c, ops, depth + 1, inv, strict, skip_dash);
            if (k < 0 && (strict || !may_drop)) return -1;
            if (k >= 0) op.kids.push_back(std::uint16_t(k));
        }
        if (op.kids.empty()) return -1;
    } else if (tag == "CValidatorUnitCompareVital") {
        auto g = parse_vital_validator(cat, vid);
        if (!g) return -1;
        op.kind = sim::ValidatorOp::Vital;
        op.vital = *g;
    } else if (tag == "CValidatorUnitType") {
        op.kind = sim::ValidatorOp::UnitType;
        op.unit_type = cat.scalar("CValidator", vid, "Value").value_or("");
        if (op.unit_type.empty()) return -1;
        if (cat.scalar("CValidator", vid, "Find").value_or("1") == "0") op.negate = !op.negate;
        static const bool kSelectAliasOld = std::getenv("OMC_VALIDATOR_SELECT_ALIAS_OLD") != nullptr;
        if (!kSelectAliasOld && cat.scalar("CValidator", vid, "Type").value_or("") == "SelectAlias") {
            std::vector<std::string> types{op.unit_type};
            for (const std::string& id : cat.ids("CUnit"))
                if (id != op.unit_type && cat.unit_select_alias(id) == op.unit_type) types.push_back(id);
            if (types.size() > 1) {
                sim::ValidatorOp any;
                any.kind = sim::ValidatorOp::Or;
                any.negate = op.negate;
                any.on_caster = op.on_caster;
                any.on_source = op.on_source;
                for (const std::string& t : types) {
                    sim::ValidatorOp k;
                    k.kind = sim::ValidatorOp::UnitType;
                    k.unit_type = t;
                    k.on_caster = op.on_caster;
                    k.on_source = op.on_source;
                    ops.push_back(std::move(k));
                    any.kids.push_back(std::uint16_t(ops.size() - 1));
                }
                op = std::move(any);
            }
        }
    } else if (tag == "CValidatorUnitCompareBehaviorCount") {
        const std::string beh = cat.scalar("CValidator", vid, "Behavior").value_or("");
        const std::string cmp = validator_field(cat, vid, tag, "Compare", "EQ");
        const std::string val = validator_field(cat, vid, tag, "Value", "0");
        const bool none = (cmp == "EQ" && val == "0") || (cmp == "LT" && val == "1") || (cmp == "LE" && val == "0");
        if (beh.empty()) return -1;
        if (g_autocast_validators && none && beh == "PowerUserWarpable") {
            op.kind = sim::ValidatorOp::Filters;
            op.exc_warping = true;
        } else if (none && !strict && inverted == op.negate) {
            op.kind = sim::ValidatorOp::NoBehavior;
            op.behavior = behavior_id_hash(beh);
        } else {
            const int code = compare_code(cmp);
            if (code < 0) return -1;
            op.kind = sim::ValidatorOp::BehaviorCount;
            op.behavior = behavior_id_hash(beh);
            op.cmp = std::uint8_t(code);
            op.count_value = std::atoi(val.c_str());
        }
    } else if (tag == "CValidatorPlayerRequirement") {
        const std::string req = cat.scalar("CValidator", vid, "Value").value_or("");
        if (req.empty()) return -1;
        static const bool kPlayerReqOld = std::getenv("OMC_PLAYER_REQ_OLD") != nullptr;
        op.kind = sim::ValidatorOp::PlayerRequirement;
        op.requirement = req;
        op.find = cat.scalar("CValidator", vid, "Find").value_or(kPlayerReqOld ? "1" : "0") != "0";
        op.on_caster = true;
        if (!kPlayerReqOld && validator_cap(cat, vid, tag, "WhichPlayer") == "Target") {
            op.on_caster = false;
            op.player_target = true;
        }
    } else if (tag == "CValidatorUnitOrderQueue") {
        const std::string link = cat.scalar("CValidator", vid, "AbilLink").value_or("");
        const std::string idx = cat.scalar("CValidator", vid, "AbilCmdIndex").value_or("");
        std::string low = link;
        for (char& c : low)
            if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        std::uint16_t mask = 0;
        auto bit = [](sim::OrderType t) { return std::uint16_t(1u << int(t)); };
        if (low == "attack") mask = std::uint16_t(bit(sim::OrderType::Attack) | bit(sim::OrderType::AttackMove));
        else if (low == "move") mask = idx == "2" ? bit(sim::OrderType::HoldPosition) : bit(sim::OrderType::Move);
        else if (low == "patrol") mask = bit(sim::OrderType::Patrol);
        else if (low == "gather" || low == "harvest") mask = bit(sim::OrderType::Gather);
        else if (low == "stop") mask = 0;
        else if (const data::Catalog::Entry* le = cat.find("CAbil", link);
                 le && le->tag == "CAbilTransport" && !std::getenv("OMC_LOAD_ORDER_VALIDATOR_OLD"))
            mask = bit(sim::OrderType::Load);
        else return -1;
        op.kind = sim::ValidatorOp::OrderQueue;
        op.order_mask = mask;
        op.find = cat.scalar("CValidator", vid, "Find").value_or("1") != "0";
        static const bool kOrderTargetOld = std::getenv("OMC_ORDER_TARGET_OLD") != nullptr;
        if (const std::string tw = validator_cap(cat, vid, tag, "Target");
            !kOrderTargetOld && !tw.empty() && tw != "Unknown") {
            if (mask == 0) return -1;
            if (tw == "CasterUnit" || tw == "Caster") op.order_target_which = 1;
            else if (tw == "SourceUnit" || tw == "Source") op.order_target_which = 2;
            else if (tw == "TargetUnit" || tw == "Target") op.order_target_which = 3;
            else return -1;
        }
        if (cat.scalar("CValidator", vid, "WhichUnit").value_or("").empty() && which_unit(cat, "CValidator", vid).value.empty())
            op.on_caster = true;
    } else if (tag == "CValidatorLocationCompareRange") {
        auto cap = [&](const char* field) -> std::string {
            const auto& kids = cat.resolved("CValidator", vid);
            for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
                if (it->name != field) continue;
                if (const std::string* v = it->attr("Value")) return *v;
                if (const std::string* v = it->attr("value")) return *v;
                return {};
            }
            return {};
        };
        const int code = compare_code(validator_field(cat, vid, tag, "Compare", "LT"));
        const std::string rs = cat.scalar("CValidator", vid, "Range").value_or("");
        if (code < 0 || rs.empty()) return -1;
        op.kind = sim::ValidatorOp::CompareRange;
        op.cmp = std::uint8_t(code);
        op.range = sim::Fixed::from_double(std::strtod(rs.c_str(), nullptr));
        op.loc_a_target = cap("WhichLocation").rfind("Target", 0) == 0;
        op.loc_b_target = cap("Value").rfind("Target", 0) == 0;
        op.on_caster = true;
    } else if (tag == "CValidatorUnitCompareCargo" || tag == "CValidatorUnitCompareResourceContents" ||
               tag == "CValidatorUnitCompareField" || tag == "CValidatorUnitCompareCooldown") {
        const int code = compare_code(validator_field(cat, vid, tag, "Compare", "EQ"));
        if (code < 0) return -1;
        op.kind = sim::ValidatorOp::Compare;
        op.cmp = std::uint8_t(code);
        op.value = sim::Fixed::from_double(std::strtod(validator_field(cat, vid, tag, "Value", "0").c_str(), nullptr));
        if (tag == "CValidatorUnitCompareCargo") {
            op.field = 0;
        } else if (tag == "CValidatorUnitCompareResourceContents") {
            op.field = 1;
        } else if (tag == "CValidatorUnitCompareField") {
            const std::string fld = cat.scalar("CValidator", vid, "Field").value_or("");
            static const bool kRaceFieldOld = std::getenv("OMC_DISGUISE_OLD") != nullptr;
            if (fld == "Height" && !kBlindOld) {
                op.field = 4;
            } else if (fld == "Race" && !kRaceFieldOld) {
                const int rc = sim::race_code_of(validator_field(cat, vid, tag, "Value", ""));
                if (rc < 0 || (code != 0 && code != 1)) return -1;
                op.field = 6;
                op.value = sim::Fixed::from_int(rc);
            } else if (fld != "Radius") {
                return -1;
            } else {
                op.field = 2;
            }
        } else {
            const std::string abil = cat.scalar("CValidator", vid, "Ability").value_or("");
            if (abil.empty()) return -1;
            op.field = 3;
            op.abil_tag = behavior_id_hash(abil);
        }
    } else if (tag == "CValidatorUnitMover") {
        const std::string mv = cat.scalar("CValidator", vid, "Value").value_or("");
        if (mv != "Fly" && mv != "Ground") return -1;
        op.kind = sim::ValidatorOp::Mover;
        op.want_fly = mv == "Fly";
        op.find = cat.scalar("CValidator", vid, "Find").value_or("1") != "0";
    } else if (tag == "CValidatorFunction") {
        if (vid != "Failure") return -1;
        op.kind = sim::ValidatorOp::ConstFalse;
    } else if (g_weapon_tree && !std::getenv("OMC_LURKER_SPINE_OLD") && tag == "CValidatorUnitCompareMarkerCount" &&
               !cat.scalar("CValidator", vid, "Value") && !cat.scalar("CValidator", vid, "Compare")) {
        op.kind = sim::ValidatorOp::NoMarker;
    } else if (g_full_validators && tag == "CValidatorUnitCompareMarkerCount" && !cat.scalar("CValidator", vid, "Value")) {
        op.kind = sim::ValidatorOp::Filters;
        if (g_full_tolerated) g_full_tolerated->push_back("Validator " + vid + " (marker count, always passes)");
    } else if (tag == "CValidatorLocationEnumArea") {
        static const bool off = std::getenv("OMC_NO_ENUM_AREA_VALIDATOR") != nullptr;
        if (off) return -1;
        const core::XmlNode* area = nullptr;
        int areas = 0;
        for (const core::XmlNode& n : cat.resolved("CValidator", vid))
            if (n.name == "AreaArray") { area = &n; ++areas; }
        if (!area || areas != 1) return -1;
        std::string acmp = "GE", acount = "1", aradius, avalid;
        for (const core::XmlNode& c : area->children) {
            const std::string v = c.attr_or("value", "");
            if (c.name == "Compare") acmp = v;
            else if (c.name == "Count") acount = v;
            else if (c.name == "Radius") aradius = v;
            else if (c.name == "Validator") avalid = v;
        }
        if (const std::string* r = area->attr("Radius")) aradius = *r;
        if (const std::string* r = area->attr("Validator")) avalid = *r;
        const int acode = compare_code(acmp), ocode = compare_code(validator_field(cat, vid, tag, "Compare", "GE"));
        if (aradius.empty() || acode < 0 || ocode < 0) return -1;
        op.kind = sim::ValidatorOp::EnumArea;
        op.area_radius = sim::Fixed::from_double(std::strtod(aradius.c_str(), nullptr));
        op.area_cmp = std::uint8_t(acode);
        op.area_count = std::atoi(acount.c_str());
        op.cmp = std::uint8_t(ocode);
        op.count_value = std::atoi(validator_field(cat, vid, tag, "Count", "1").c_str());
        op.on_caster = false;
        std::string where;
        for (const core::XmlNode& n : cat.resolved("CValidator", vid))
            if (n.name == "WhichLocation") {
                if (const std::string* v = n.attr("Value")) where = *v;
                else if (const std::string* v2 = n.attr("value")) where = *v2;
            }
        op.loc_source = where == "SourceUnit" || where == "CasterUnit" || where == "SourcePoint" || where == "CasterPoint";
        for (const core::XmlNode& n : cat.resolved("CValidator", vid))
            if (n.name == "SearchFlags" && n.attr_or("index", "") == "ExtendByUnitRadius")
                op.area_extend = n.attr_or("value", "1") != "0";
        const std::string f = cat.scalar("CValidator", vid, "SearchFilters").value_or("");
        const std::size_t semi = f.find(';');
        const std::string req = f.substr(0, semi), exc = semi == std::string::npos ? "" : f.substr(semi + 1);
        bool ok = true;
        auto each = [](const std::string& list, auto&& fn) {
            std::size_t s = 0;
            while (s < list.size()) {
                std::size_t c = list.find(',', s);
                if (c == std::string::npos) c = list.size();
                if (c > s) fn(list.substr(s, c - s));
                s = c + 1;
            }
        };
        each(req, [&](const std::string& t) {
            if (t == "-" || t == "Visible") return;
            if (t == "Ground") op.req_plane |= 1;
            else if (t == "Air") op.req_plane |= 2;
            else if (const std::uint32_t bit = filter_attr_bit(t)) op.req_attr |= bit;
            else ok = false;
        });
        each(exc, [&](const std::string& t) {
            if (t == "-" || t == "Missile" || t == "Dead" || t == "Hidden" || t == "Item" || t == "Stasis" ||
                t == "Destructible" || t == "RawResource" || t == "HarvestableResource" || t == "Visible")
                return;
            const std::uint8_t rel = t == "Self" ? 1 : t == "Player" ? 2 : t == "Ally" ? 4 : t == "Enemy" ? 8
                                   : t == "Neutral" ? 16 : 0;
            if (rel) op.exc_rel |= rel;
            else if (t == "Ground") op.exc_plane |= 1;
            else if (t == "Air") op.exc_plane |= 2;
            else if (t == "Worker") op.exc_worker = true;
            else if (t == "UnderConstruction") op.exc_constructing = true;
            else if (const std::uint32_t bit = filter_attr_bit(t)) op.exc_attr |= bit;
            else ok = false;
        });
        if (!ok) return -1;
        if (!avalid.empty()) {
            const int k = compile_validator(cat, avalid, ops, depth + 1, false, strict, skip_dash);
            if (k < 0) return -1;
            op.kids.push_back(std::uint16_t(k));
        }
    } else if (tag == "CValidatorCondition" && g_full_validators) {
        static const bool kLockOnOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
        if (kLockOnOld) return -1;
        std::vector<std::uint16_t> rows;
        for (const core::XmlNode& n : cat.resolved("CValidator", vid)) {
            if (n.name != "IfArray") continue;
            const int t = compile_validator(cat, n.attr_or("Test", ""), ops, depth + 1, false, strict, skip_dash);
            const int ret = compile_validator(cat, n.attr_or("Return", ""), ops, depth + 1, false, strict, skip_dash);
            if (t < 0 || ret < 0) return -1;
            if (ops[std::size_t(ret)].kind == sim::ValidatorOp::Filters &&
                cat.scalar("CValidator", n.attr_or("Return", ""), "Filters").value_or("").rfind("Visible", 0) == 0)
                ops[std::size_t(ret)].req_visible = true;
            sim::ValidatorOp no;
            no.kind = sim::ValidatorOp::Or;
            no.negate = true;
            no.kids.push_back(std::uint16_t(t));
            ops.push_back(no);
            const int nt = int(ops.size()) - 1;
            sim::ValidatorOp either;
            either.kind = sim::ValidatorOp::Or;
            either.kids.push_back(std::uint16_t(nt));
            either.kids.push_back(std::uint16_t(ret));
            ops.push_back(either);
            rows.push_back(std::uint16_t(ops.size() - 1));
        }
        if (rows.empty()) return -1;
        op.kind = sim::ValidatorOp::And;
        op.kids = rows;
    } else if (!g_autocast_validators && tag == "CValidatorUnitAbil" && !OMC_ENV_ONCE("OMC_UNIT_ABIL_CLASS_OLD") &&
               !cat.scalar("CValidator", vid, "AbilClass").value_or("").empty()) {
        const std::string klass = cat.scalar("CValidator", vid, "AbilClass").value_or("");
        sim::ValidatorOp any;
        any.kind = sim::ValidatorOp::Or;
        any.negate = op.negate;
        if (cat.scalar("CValidator", vid, "Find").value_or("1") == "0") any.negate = !any.negate;
        any.on_caster = op.on_caster;
        any.on_source = op.on_source;
        for (const std::string& id : cat.ids("CUnit")) {
            bool has = false;
            for (const std::string& ab : cat.array_links("CUnit", id, "AbilArray")) {
                const data::Catalog::Entry* ae = cat.find("CAbil", ab);
                if (ae && ae->tag == klass) { has = true; break; }
            }
            if (!has) continue;
            sim::ValidatorOp k;
            k.kind = sim::ValidatorOp::UnitType;
            k.unit_type = id;
            k.on_caster = op.on_caster;
            k.on_source = op.on_source;
            ops.push_back(std::move(k));
            any.kids.push_back(std::uint16_t(ops.size() - 1));
        }
        if (any.kids.empty()) return -1;
        op = std::move(any);
    } else if (g_autocast_validators && tag == "CValidatorUnitAbil") {
        op.kind = sim::ValidatorOp::Compare;
        op.field = 5;
        op.cmp = std::uint8_t(compare_code("GE"));
        op.value = sim::Fixed::from_int(1);
        if (cat.scalar("CValidator", vid, "Find").value_or("1") == "0") op.negate = !op.negate;
    } else if (tag == "CValidatorIsUnitTracked" && !OMC_ENV_ONCE("OMC_MAGAZINE_OLD")) {
        const std::string trk = cat.scalar("CValidator", vid, "BehaviorLink").value_or("");
        const std::string tu = validator_cap(cat, vid, tag, "TrackedUnit");
        if (trk.empty() || (!tu.empty() && tu != "Target" && tu != "TargetUnit")) return -1;
        op.kind = sim::ValidatorOp::UnitTracked;
        op.behavior = behavior_id_hash(trk);
        op.on_caster = true;
        op.on_source = false;
        op.find = cat.scalar("CValidator", vid, "Find").value_or("0") != "0";
    } else if (tag == "CValidatorLocationPathable") {
        op.kind = sim::ValidatorOp::Pathable;
    } else if (tag == "CValidatorLocationCompareCliffLevel" && !OMC_ENV_ONCE("OMC_DAMAGE_AREA_FILTERS_OLD") &&
               (kValidatorExtOld || OMC_ENV_ONCE("OMC_CLIFF_COMPARE_OLD"))) {
        const std::string c = cat.scalar("CValidator", vid, "Compare").value_or("EQ");
        if (c == "NE" || c == "LT" || c == "GT") op.kind = sim::ValidatorOp::ConstFalse;
        else op.kind = sim::ValidatorOp::And;
    } else if (tag == "CValidatorUnitFilters") {
        op.kind = sim::ValidatorOp::Filters;
        static const bool kLockOnOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
        if (!kLockOnOld)
            for (const core::XmlNode& wu : cat.resolved("CValidator", vid))
                if (wu.name == "WhichUnit")
                    if (const std::string* fx = wu.attr("Effect"); fx && !fx->empty()) op.frame_tag = behavior_id_hash(*fx);
        const std::string f = cat.scalar("CValidator", vid, "Filters").value_or("");
        const std::size_t semi = f.find(';');
        const std::string req = f.substr(0, semi), exc = semi == std::string::npos ? "" : f.substr(semi + 1);
        bool modelled = false, whole = true;
        auto each = [](const std::string& list, auto&& fn) {
            std::size_t s = 0;
            while (s < list.size()) {
                std::size_t c = list.find(',', s);
                if (c == std::string::npos) c = list.size();
                if (c > s) fn(list.substr(s, c - s));
                s = c + 1;
            }
        };
        bool never = false;
        auto inert = [](const std::string& t) {
            return t == "Missile" || t == "Dead" || t == "Hidden" || t == "Item" || t == "Stasis" || t == "Destructible" ||
                   t == "RawResource" || t == "HarvestableResource" || t == "Visible";
        };
        each(req, [&](const std::string& t) {
            if ((g_full_validators || skip_dash) && t == "-") return;
            if (g_full_validators && t == "Visible") return;
            if (g_full_validators && !kLockOnOld && t == "Cloaked") { op.req_cloaked = true; modelled = true; return; }
            if (g_full_validators && !kLockOnOld && t == "Buried") { op.req_buried = true; modelled = true; return; }
            if (g_full_validators && t == "UnderConstruction" && !OMC_ENV_ONCE("OMC_INNATE_MODS_OLD")) {
                op.req_constructing = true;
                modelled = true;
                return;
            }
            if (g_full_validators && (t == "Missile" || t == "Dead" || t == "Hidden" || t == "Item")) { never = true; return; }
            if (t == "Ground") { op.req_plane |= 1; modelled = true; }
            else if (t == "Air") { op.req_plane |= 2; modelled = true; }
            else if (const std::uint32_t bit = filter_attr_bit(t)) { op.req_attr |= bit; modelled = true; }
            else whole = false;
        });
        each(exc, [&](const std::string& t) {
            if (op.frame_tag != 0 && t == "Dead") { op.exc_dead = true; modelled = true; return; }
            if (!kLockOnOld && t == "Stunned") { op.exc_stunned = true; modelled = true; return; }
            if (g_full_validators && t == "Hallucination" && !std::getenv("OMC_BROOD_ESCORT_OLD")) {
                if (g_full_tolerated) g_full_tolerated->push_back("Validator " + vid + " excludes Hallucination (no hallucinated units)");
                modelled = true;
                return;
            }
            if (g_autocast_validators && t == "Hidden") { op.exc_hidden = true; modelled = true; return; }
            if (t == "UnderConstruction") {
                op.exc_constructing = true;
                modelled = true;
                return;
            }
            if (g_full_validators && (t == "-" || inert(t))) return;
            const std::uint8_t rel = t == "Self" ? 1 : t == "Player" ? 2 : t == "Ally" ? 4 : t == "Enemy" ? 8
                                   : t == "Neutral" ? 16 : 0;
            if (rel) { op.exc_rel |= rel; modelled = true; }
            else if (t == "Ground") { op.exc_plane |= 1; modelled = true; }
            else if (t == "Air") { op.exc_plane |= 2; modelled = true; }
            else if (t == "Invulnerable") { op.exc_invulnerable = true; modelled = true; }
            else if (const std::uint32_t bit = filter_attr_bit(t)) { op.exc_attr |= bit; modelled = true; }
            else whole = false;
        });
        if (g_full_validators && whole && never) {
            op.kind = sim::ValidatorOp::ConstFalse;
        } else if (g_full_validators && whole && !modelled) {
        } else if (!modelled || (!whole && (strict || inverted != op.negate))) return -1;
    } else if (!kValidatorExtOld && tag.rfind("CValidatorLocation", 0) == 0 &&
               (tag == "CValidatorLocationCompareCliffLevel" || tag == "CValidatorLocationVision" ||
                tag == "CValidatorLocationPlacement" || tag == "CValidatorLocationType" ||
                tag == "CValidatorLocationComparePower")) {
        const std::string wl = validator_cap(cat, vid, tag, "WhichLocation");
        op.loc_which = location_slot(wl);
        op.on_caster = false;
        if (tag == "CValidatorLocationCompareCliffLevel") {
            const int code = compare_code(validator_field(cat, vid, tag, "Compare", "EQ"));
            if (code < 0) return -1;
            op.kind = sim::ValidatorOp::CliffLevel;
            op.cmp = std::uint8_t(code);
            op.value = sim::Fixed::from_double(std::strtod(validator_field(cat, vid, tag, "Value", "0").c_str(), nullptr));
            const std::string other = validator_cap(cat, vid, tag, "OtherLocation");
            if (!other.empty() && other != "Unknown") op.other_which = location_slot(other);
        } else if (tag == "CValidatorLocationVision") {
            op.kind = sim::ValidatorOp::LocVision;
            op.find = validator_field(cat, vid, tag, "Find", "1") != "0";
            op.player_target = validator_cap(cat, vid, tag, "WhichPlayer") == "Target";
        } else if (tag == "CValidatorLocationPlacement") {
            const std::string unit = validator_field(cat, vid, tag, "Unit", "");
            if (unit.empty() || !cat.find("CUnit", unit)) return -1;
            op.kind = sim::ValidatorOp::LocPlacement;
            op.unit_type = unit;
            op.want_fly = unit_is_air_only(cat, unit);
            op.range = sim::Fixed::from_double(std::strtod(validator_field(cat, vid, tag, "Range", "0").c_str(), nullptr));
        } else if (tag == "CValidatorLocationType") {
            op.kind = sim::ValidatorOp::LocType;
            const std::string pv = validator_field(cat, vid, tag, "Point", "");
            const std::string uv = validator_field(cat, vid, tag, "Unit", "");
            if (!pv.empty()) {
                const int k = compile_validator(cat, pv, ops, depth + 1, false, strict, skip_dash);
                if (k < 0) return -1;
                op.point_kid = std::uint16_t(k);
            }
            if (!uv.empty()) {
                const int k = compile_validator(cat, uv, ops, depth + 1, false, strict, skip_dash);
                if (k < 0) return -1;
                op.unit_kid = std::uint16_t(k);
            }
        } else {
            const std::string link = validator_field(cat, vid, tag, "PowerLink", "");
            if (link.empty() || !cat.power_field_link(link) || !validator_field(cat, vid, tag, "PowerSource", "").empty())
                return -1;
            const int code = compare_code(validator_field(cat, vid, tag, "Compare", "EQ"));
            if (code < 0) return -1;
            op.kind = sim::ValidatorOp::LocPower;
            op.cmp = std::uint8_t(code);
            op.value = sim::Fixed::from_double(std::strtod(validator_field(cat, vid, tag, "Value", "0").c_str(), nullptr));
        }
    } else if (!kValidatorExtOld && tag == "CValidatorUnitBehaviorState") {
        const std::string st = validator_field(cat, vid, tag, "BehaviorState", "");
        op.kind = sim::ValidatorOp::BehaviorState;
        if (st == "SuppressEnergy") op.field = 0;
        else if (st == "Untargetable") op.field = 1;
        else return -1;
        op.find = validator_field(cat, vid, tag, "Find", "0") == "1";
    } else if (!kValidatorExtOld && tag == "CValidatorUnitCompareSpeed") {
        const int code = compare_code(validator_field(cat, vid, tag, "Compare", "EQ"));
        if (code < 0) return -1;
        op.kind = sim::ValidatorOp::Speed;
        op.cmp = std::uint8_t(code);
        op.value = sim::Fixed::from_double(std::strtod(validator_field(cat, vid, tag, "Value", "0").c_str(), nullptr));
    } else if (!kValidatorExtOld && tag == "CValidatorUnitCompareOrderTargetRange") {
        const std::string link = validator_field(cat, vid, tag, "AbilLink", "");
        const int code = compare_code(validator_field(cat, vid, tag, "Compare", "EQ"));
        if (link.empty() || code < 0) return -1;
        std::string low = link;
        for (char& c : low)
            if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        auto bit = [](sim::OrderType t) { return std::uint16_t(1u << int(t)); };
        op.kind = sim::ValidatorOp::OrderTargetRange;
        if (low == "attack") op.order_mask = std::uint16_t(bit(sim::OrderType::Attack) | bit(sim::OrderType::AttackMove));
        else if (low == "move") op.order_mask = bit(sim::OrderType::Move);
        else if (const data::Catalog::Entry* le = cat.find("CAbil", link);
                 le && le->tag == "CAbilTransport" && !std::getenv("OMC_LOAD_ORDER_VALIDATOR_OLD"))
            op.order_mask = bit(sim::OrderType::Load);
        else op.abil_tag = behavior_id_hash(link);
        op.cmp = std::uint8_t(code);
        op.value = sim::Fixed::from_double(std::strtod(validator_field(cat, vid, tag, "Value", "0").c_str(), nullptr));
    } else if (!kValidatorExtOld && tag == "CValidatorUnitWeaponFiring") {
        op.kind = sim::ValidatorOp::WeaponFiring;
        op.find = validator_field(cat, vid, tag, "Find", "1") != "0";
    } else if (!kValidatorExtOld && tag == "CValidatorUnitInWeaponRange") {
        op.kind = sim::ValidatorOp::InWeaponRange;
        const std::string wu = which_unit(cat, "CValidator", vid).value;
        op.on_caster = wu.empty() || which_unit(cat, "CValidator", vid).on_caster();
    } else {
        return -1;
    }
    ops.push_back(std::move(op));
    return int(ops.size()) - 1;
}

std::vector<std::string> effect_validator_ids(const data::Catalog& cat, const std::string& eff) {
    std::vector<std::string> slots;
    for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
        if (f.name != "ValidatorArray") continue;
        const std::string v = f.attr_or("value", "");
        if (const std::string* ix = f.attr("index"); ix && !ix->empty()) {
            const std::size_t k = std::size_t(std::strtoul(ix->c_str(), nullptr, 10));
            if (k >= 256) continue;
            if (slots.size() <= k) slots.resize(k + 1);
            slots[k] = v;
        } else {
            slots.push_back(v);
        }
    }
    return slots;
}

void attach_validators(const data::Catalog& cat, const std::string& eff, sim::EffectNode& n,
                       std::vector<std::string>* unbuilt = nullptr) {
    const std::vector<std::string> ids =
        unbuilt ? effect_validator_ids(cat, eff) : cat.array_links("CEffect", eff, "ValidatorArray");
    for (const std::string& vid : ids) {
        const data::Catalog::Entry* ve = cat.find("CValidator", vid);
        if (ve && ve->tag == "CValidatorUnitCompareVital" && !n.gates.empty()) continue;
        const int r = compile_validator(cat, vid, n.validators, 0, false, unbuilt != nullptr);
        if (r >= 0) n.validator_roots.push_back(std::uint16_t(r));
        else if (unbuilt && ve) unbuilt->push_back("Validator " + vid + " (" + ve->tag + ") on " + eff);
    }
}

static void fill_buff_fields(const data::Catalog::BehaviorBuff& bbv, sim::EffectNode& n) {
    const data::Catalog::BehaviorBuff* bb = &bbv;
    n.move_speed_mult = sim::Fixed::from_double(bb->move_speed_mult);
    n.attack_speed_mult = sim::Fixed::from_double(bb->attack_speed_mult);
    n.beh_root = bb->root;
    n.beh_stun = bb->stun;
    n.beh_suppress_attack = bb->suppress_attack;
    n.beh_invulnerable = bb->invulnerable;
    n.beh_uncommandable = bb->uncommandable;
    n.beh_untargetable = bb->untargetable;
    n.beh_reveal = bb->reveal;
    n.beh_no_draw = bb->no_draw;
    n.beh_suppress_cloak = bb->suppress_cloak;
    n.beh_disable_abils = bb->disable_abils;
    n.beh_disable_production = bb->disable_production;
    n.beh_disable_research = bb->disable_research;
    n.beh_disable_morph = bb->disable_morph;
    n.beh_disable_transport = bb->disable_transport;
    n.beh_weapon_range = sim::Fixed::from_double(bb->weapon_range_bonus);
    n.beh_decel_mult = sim::Fixed::from_double(bb->decel_mult);
    n.beh_accel_mult = sim::Fixed::from_double(bb->accel_mult);
    n.beh_speed_bonus = sim::Fixed::from_double(bb->move_speed_bonus);
    n.beh_accel_bonus = sim::Fixed::from_double(bb->accel_bonus);
    n.beh_decel_bonus = sim::Fixed::from_double(bb->decel_bonus);
    buff_attr_bonus(*bb, n.beh_wpn_bonus_attr, n.beh_wpn_bonus_amount);
    n.beh_suppress_collision = bb->suppress_collision;
    n.beh_suppress_passenger = bb->suppress_passenger;
    n.beh_no_life_regen = bb->no_life_regen;
    n.beh_no_shield_regen = bb->no_shield_regen;
    n.beh_no_energy_regen = bb->no_energy_regen;
    n.beh_scan_bonus = sim::Fixed::from_double(bb->weapon_scan_bonus);
    n.beh_speed_cap = bb->move_speed_max >= 0.0 ? sim::Fixed::from_double(bb->move_speed_max)
                                                : sim::Fixed::from_int(-1);
    n.beh_disable_spawner = bb->disable_spawner;
    for (const std::string& a : bb->disabled_abils) n.beh_disabled_abils.push_back(behavior_id_hash(a));
    for (const std::string& a : bb->disabled_weapons) n.beh_disabled_weapons.push_back(behavior_id_hash(a));
    n.beh_benign = bb->benign;
    n.beh_summoned = bb->summoned;
    n.beh_passive = bb->passive;
    n.beh_life_armor = sim::Fixed::from_double(bb->life_armor_bonus);
    n.beh_shield_armor = sim::Fixed::from_double(bb->shield_armor_bonus);
    n.beh_ranged_range = sim::Fixed::from_double(bb->ranged_weapon_range_bonus);
    n.beh_no_detect = bb->no_detect;
}

int32_t build_effect_node(const data::Catalog& cat, const std::string& eff, AbilityBuild& b, int depth);

int32_t build_effect_rec(const data::Catalog& cat, const std::string& eff, AbilityBuild& b, int depth) {
    const int32_t idx = build_effect_node(cat, eff, b, depth);
    if (idx >= 0) attach_validators(cat, eff, b.tree[std::size_t(idx)], b.full_tree ? &b.unbuilt : nullptr);
    if (idx >= 0 && !eff.empty()) {
        sim::EffectNode& tn = b.tree[std::size_t(idx)];
        if (tn.frame_tag == 0) tn.frame_tag = behavior_id_hash(eff);
        if (tn.fx_tag == 0 &&
            (!cat.actors_on("Effect", eff, "Start").empty() || !cat.actors_on("Effect", eff, "Stop").empty()))
            tn.fx_tag = behavior_id_hash(eff);
        static const bool kMissileOld = std::getenv("OMC_EFFECT_MISSILE_OLD") != nullptr;
        if (!kMissileOld && tn.kind == sim::EffectKind::LaunchMissile && tn.missile_tag == 0 && cat.weapon_missile_model_id(eff))
            tn.missile_tag = behavior_id_hash(eff);
    }
    else if (b.full_tree && !eff.empty()) b.unbuilt.push_back("Effect " + eff + " (" + cat.effect_subclass(eff) + ")");
    if (idx >= 0 && b.full_tree && cat.effect_subclass(eff) != "Teleport")
        for (const core::XmlNode& f : cat.resolved("CEffect", eff))
            if (f.name == "WhichUnit" || f.name == "ImpactUnit" || f.name == "LaunchUnit" || f.name == "WhichLocation" ||
                f.name == "ImpactLocation" || f.name == "LaunchLocation" || f.name == "TargetLocation")
                if (const std::string* fx = f.attr("Effect"); fx && !fx->empty()) {
                    static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
                    if (!kBlindOld && f.name == "LaunchUnit" && cat.effect_subclass(eff) == "TransferBehavior") continue;
                    if (f.name == "LaunchUnit" && b.tree[std::size_t(idx)].kind == sim::EffectKind::ModifyUnitFlags) continue;
                    const std::string fv = f.attr_or("Value", "");
                    const std::string fsub = cat.effect_subclass(eff);
                    if (!kBlindOld && (f.name == "WhichUnit" || f.name == "ImpactUnit" || f.name == "ImpactLocation") &&
                        (fsub == "ApplyBehavior" || fsub == "Damage" || fsub == "ModifyUnit") &&
                        (fv.empty() || fv == "TargetUnit" || fv == "Caster")) {
                        sim::EffectNode& fn = b.tree[std::size_t(idx)];
                        fn.ctx_frame = behavior_id_hash(*fx);
                        fn.ctx_frame_caster = fv == "Caster";
                        fn.beh_on_caster = false;
                        b.frame_refs.push_back(fn.ctx_frame);
                        continue;
                    }
                    b.unbuilt.push_back("Frame " + f.name + " Effect=" + *fx + " on " + eff);
                }
    if (const char* t = std::getenv("OMC_ABIL_TRACE"); t && *t && *t != '0')
        std::fprintf(stderr, "[abil] %*s%s (%s) -> %s\n", depth * 2, "", eff.c_str(),
                     cat.effect_subclass(eff).c_str(), idx >= 0 ? "built" : "REFUSED");
    return idx;
}

int32_t build_effect_node(const data::Catalog& cat, const std::string& eff, AbilityBuild& b,
                          int depth) {
    if (depth > 32 || eff.empty()) return -1;
    const std::string sub = cat.effect_subclass(eff);

    if (sub == "CreateUnit") {
        bool precursor = false;
        for (const core::XmlNode& f : cat.resolved("CEffect", eff))
            if (f.name == "CreateFlags" && f.attr_or("index", "") == "Precursor") precursor = f.attr_or("value", "1") != "0";
        static const bool kKnockOld = std::getenv("OMC_KD8_OLD") != nullptr;
        if (precursor && !kKnockOld && b.full_tree && effect_cap_value(cat, eff, "TypeFallbackUnit") == "Target") {
            const std::size_t gaps_before = b.unbuilt.size();
            const int32_t r = build_effect_rec(cat, cat.scalar("CEffect", eff, "SpawnEffect").value_or(""), b, depth + 1);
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
        if (precursor) return build_effect_rec(cat, cat.scalar("CEffect", eff, "SpawnEffect").value_or(""), b, depth + 1);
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
        if (g_weapon_tree && !std::getenv("OMC_LURKER_SPINE_OLD") && effect_cap_value(cat, eff, "WhichLocation") == "TargetPoint") {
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
            n.initial = build_effect_rec(cat, se, b, depth + 1);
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
                k.final_effect = build_effect_rec(cat, ubb->final_effect, b, depth + 1);
                if (k.final_effect < 0) return -1;
                for (const std::string& vid : cat.array_links("CBehavior", ub, "DisableValidatorArray")) {
                    const int r = compile_validator(cat, vid, k.beh_disable_ops, 0, false);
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
                if (ix == "SetFacing" && g_weapon_tree && !std::getenv("OMC_BROOD_ESCORT_OLD")) {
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
    if (sub == "LaunchMissile") {
        const std::string impact = cat.scalar("CEffect", eff, "ImpactEffect").value_or("");
        int32_t child = -1;
        sim::EffectRef missile_interrupt = sim::kNoEffect;
        sim::EffectRef missile_launch = sim::kNoEffect;
        sim::EffectRef missile_launch_fx = sim::kNoEffect;
        static const bool kSwoopOld = std::getenv("OMC_LOCUST_SWOOP_OLD") != nullptr;
        const bool swoop = g_weapon_tree && !kSwoopOld && b.full_tree;
        if (!impact.empty()) {
            child = build_effect_rec(cat, impact, b, depth + 1);
            if (child < 0) return -1;
        }
        if (b.full_tree) {
            if (const std::string fin = cat.scalar("CEffect", eff, "FinishEffect").value_or(""); !fin.empty()) {
                const int32_t fk = build_effect_rec(cat, fin, b, depth + 1);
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
                        missile_interrupt = build_effect_rec(cat, v, b, depth + 1);
                        if (missile_interrupt < 0) return -1;
                        continue;
                    }
                    if (swoop && std::string(fld) == "LaunchEffect") {
                        missile_launch_fx = build_effect_rec(cat, v, b, depth + 1);
                        if (missile_launch_fx < 0) return -1;
                        continue;
                    }
                    static const bool kLaunchOld = std::getenv("OMC_LAUNCH_EFFECT_OLD") != nullptr;
                    if (!kLaunchOld && !kBlindOld && std::string(fld) == "LaunchEffect") {
                        const bool was = g_launch_effect;
                        g_launch_effect = true;
                        missile_launch = build_effect_rec(cat, v, b, depth + 1);
                        g_launch_effect = was;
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
    if (sub == "EnumArea") {
        auto ea = cat.effect_enum_area(eff);
        if (!ea) return -1;
        const int32_t child = build_effect_rec(cat, ea->child, b, depth + 1);
        if (child < 0) return -1;
        sim::EffectNode n;
        n.kind = sim::EffectKind::EnumArea;
        n.radius = sim::Fixed::from_double(ea->radius);
        n.search_max_count = ea->max_count;
        n.search_exclude_target = ea->exclude_target;
        n.search_affiliation = cat.effect_search_affiliation(eff);
        n.search_exclude_structure = cat.effect_search_excludes_structure(eff);
        if (b.full_tree) {
            std::vector<std::string> unknown;
            parse_search_tokens(cat, eff, n, unknown);
            for (const std::string& t : unknown) b.unbuilt.push_back("SearchFilters " + t + " on " + eff);
            n.area_at_source = names_caster_location(effect_cap_value(cat, eff, "ImpactLocation"));
            static const bool kIncludeOld = std::getenv("OMC_LURKER_SPINE_OLD") != nullptr;
            for (const core::XmlNode& a : cat.resolved("CEffect", eff)) {
                if (a.name != "IncludeArray" || kIncludeOld) continue;
                const std::string* fx = a.attr("Effect");
                if (g_weapon_tree && fx && !fx->empty() && a.attr_or("Value", "") == "Target") {
                    n.search_include_frames.push_back(behavior_id_hash(*fx));
                    b.frame_refs.push_back(n.search_include_frames.back());
                } else {
                    b.unbuilt.push_back("IncludeArray on " + eff);
                }
            }
            int rows = 0;
            for (const core::XmlNode& a : cat.resolved("CEffect", eff)) {
                if (a.name != "AreaArray") continue;
                if (!a.attr("index")) ++rows;
                for (const char* fld : {"RadiusBonus", "Arc", "Validator"})
                    if (const std::string* v = a.attr(fld); v && !v->empty() && *v != "0" && *v != "360")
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
                        const int r = compile_validator(cat, cat.scalar("CTargetSort", sid, "Validator").value_or(""), n.sort_ops, 0, false);
                        if (r < 0) known = false;
                        else key.root = std::uint16_t(r);
                    } else {
                        known = false;
                    }
                    if (known) n.search_sorts.push_back(key);
                    else b.tolerated.push_back("TargetSort " + sid + " on " + eff);
                }
            }
            if (rows > 1 && !kRowsOld && (!sorted || !kSortsOld)) {
                struct Row { std::string effect; double radius = 0; int max_count = 0; bool removed = false; };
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
                }
                std::vector<int32_t> kids;
                for (const auto& [idx, r] : slots) {
                    if (r.removed || r.effect.empty()) continue;
                    if (idx == 0) {
                        kids.push_back(-1);
                        continue;
                    }
                    const int32_t rc = build_effect_rec(cat, r.effect, b, depth + 1);
                    if (rc < 0) return -1;
                    sim::EffectNode rn = n;
                    rn.radius = sim::Fixed::from_double(r.radius);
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
    if (sub == "CreatePersistent") {
        static const bool kSpineOld = std::getenv("OMC_LURKER_SPINE_OLD") != nullptr;
        const bool spine = g_weapon_tree && !kSpineOld && b.full_tree && persistent_steps_from_source(cat, eff);
        decltype(cat.effect_persistent(eff)) per;
        if (!spine) per = cat.effect_persistent(eff);
        sim::EffectNode n;
        n.kind = sim::EffectKind::CreatePersistent;
        if (per) {
            n.radius = sim::Fixed::from_double(per->radius);
            n.period = sim::Fixed::from_double(per->period);
            n.period_count = per->count;
            n.amount = sim::Fixed::from_double(per->amount);
            n.persist_affiliation = per->affiliation;
            n.persist_excludes_structure = per->excludes_structure;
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
            const int r = compile_validator(cat, pv, n.validators, 0, false);
            if (r >= 0) n.periodic_validator_roots.push_back(std::uint16_t(r));
        }
        static const bool countless_old = std::getenv("OMC_PERSIST_COUNTLESS_PERIODIC") != nullptr;
        const bool countless_timer = b.full_tree && !countless_old && !per && n.period_count <= 0 &&
                                     n.persist_expire_delay.raw() > 0 &&
                                     !cat.scalar("CEffect", eff, "ExpireEffect").value_or("").empty();
        for (const std::string& pe : cat.array_links("CEffect", eff, "PeriodicEffectArray")) {
            if (pe.empty() || countless_timer) continue;
            std::string leaf = pe;
            if (auto ea = cat.effect_enum_area(pe); ea && !(b.full_tree && !per)) leaf = ea->child;
            const int32_t k = build_effect_rec(cat, leaf, b, depth + 1);
            if (k < 0) return -1;
            n.periodic = k;
            break;
        }
        auto edge = [&](const char* field, sim::EffectRef& slot) -> bool {
            const std::string id = cat.scalar("CEffect", eff, field).value_or("");
            if (id.empty()) return true;
            const int32_t k = build_effect_rec(cat, id, b, depth + 1);
            if (k < 0) return false;
            slot = k;
            return true;
        };
        if (!edge("InitialEffect", n.initial) || !edge("ExpireEffect", n.expire) || !edge("FinalEffect", n.final_effect))
            return -1;
        if (!per && n.initial < 0 && n.expire < 0 && n.final_effect < 0 && !(b.full_tree && n.periodic >= 0)) {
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
                    const int32_t k = build_effect_rec(cat, pe, b, depth + 1);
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
            if (n.periodic >= 0 && n.period_count <= 0) b.unbuilt.push_back("PeriodCount absent on " + eff);
            if (spine) {
                for (const std::string& off : cat.array_links("CEffect", eff, "PeriodicOffsetArray")) {
                    const std::size_t c = off.find(',');
                    const double ox = std::strtod(off.c_str(), nullptr);
                    const double oy = c == std::string::npos ? 0.0 : std::strtod(off.c_str() + c + 1, nullptr);
                    n.persist_offsets.emplace_back(sim::Fixed::from_double(-oy), sim::Fixed::from_double(-ox));
                }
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
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "Set") {
        std::vector<int32_t> kids;
        for (const std::string& c : cat.effect_set_children(eff)) {
            const int32_t k = build_effect_rec(cat, c, b, depth + 1);
            if (k < 0) return -1;
            kids.push_back(k);
        }
        if (kids.empty() && !b.full_tree) return -1;
        auto neutral = [&](int32_t k) { return b.tree[std::size_t(k)].kind == sim::EffectKind::CreatePersistent; };
        int32_t first = -1;
        for (int32_t k : kids)
            if (!neutral(k)) { first = k; break; }
        const bool first_point = first >= 0 ? local_is_point(b, first) : true;
        sim::EffectNode n;
        n.kind = sim::EffectKind::Set;
        n.children = kids;
        if (!first_point) n.gates = parse_effect_vital_gates(cat, eff);
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "Switch") {
        std::vector<int32_t> case_kids;
        std::vector<sim::ValidatorOp> case_ops;
        std::vector<std::uint16_t> case_roots;
        int32_t uncond = -1;
        struct CaseRow { std::string effect, validator; bool through = false; };
        std::vector<CaseRow> case_rows;
        static const bool kCaseOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
        static const bool kThroughOld = std::getenv("OMC_BROOD_ESCORT_OLD") != nullptr;
        for (const core::XmlNode& node : cat.resolved("CEffect", eff)) {
            if (node.name != "CaseArray") continue;
            const std::string ix = node.attr_or("index", "");
            const bool through = !kThroughOld && b.full_tree && node.attr_or("FallThrough", "0") != "0";
            if (!kCaseOld && !ix.empty()) {
                const std::size_t at = std::size_t(std::strtoul(ix.c_str(), nullptr, 10));
                if (case_rows.size() <= at) case_rows.resize(at + 1);
                if (const std::string* v = node.attr("Effect")) case_rows[at].effect = *v;
                if (const std::string* v = node.attr("Validator")) case_rows[at].validator = *v;
                if (node.attr("FallThrough")) case_rows[at].through = through;
            } else {
                case_rows.push_back({node.attr_or("Effect", ""), node.attr_or("Validator", ""), through});
            }
        }
        std::vector<int32_t> through_kids;
        for (const CaseRow& row : case_rows) {
            if (row.effect.empty()) continue;
            const std::string* cef = &row.effect;
            const std::string* vid = &row.validator;
            if (row.through) {
                if (!vid->empty()) {
                    b.unbuilt.push_back("Switch FallThrough case with validator " + *vid + " on " + eff);
                    continue;
                }
                const int32_t k = build_effect_rec(cat, *cef, b, depth + 1);
                if (k < 0) return -1;
                through_kids.push_back(k);
                continue;
            }
            if (vid->empty()) {
                uncond = build_effect_rec(cat, *cef, b, depth + 1);
                if (uncond < 0) return -1;
                break;
            }
            const int r = compile_validator(cat, *vid, case_ops, 0, false, true);
            if (r < 0 && b.full_tree) b.unbuilt.push_back("Switch case validator " + *vid + " on " + eff);
            if (r < 0) continue;
            const int32_t k = build_effect_rec(cat, *cef, b, depth + 1);
            if (k < 0) continue;
            case_kids.push_back(k);
            case_roots.push_back(std::uint16_t(r));
        }
        int32_t dk = uncond;
        if (dk < 0) {
            const std::string def = cat.scalar("CEffect", eff, "CaseDefault").value_or("");
            static const bool kNoDefaultOld = std::getenv("OMC_SWITCH_NODEFAULT_OLD") != nullptr;
            if (def.empty() && !kNoDefaultOld && b.full_tree && !case_kids.empty()) {
                sim::EffectNode none;
                none.kind = sim::EffectKind::Set;
                b.tree.push_back(std::move(none));
                dk = int32_t(b.tree.size()) - 1;
            } else {
                if (def.empty()) return -1;
                dk = build_effect_rec(cat, def, b, depth + 1);
                if (dk < 0) return -1;
            }
        }
        sim::EffectNode n;
        n.kind = sim::EffectKind::Switch;
        n.children = case_kids;
        n.children.push_back(dk);
        n.switch_ops = std::move(case_ops);
        n.switch_case_roots = std::move(case_roots);
        b.tree.push_back(std::move(n));
        if (through_kids.empty()) return int32_t(b.tree.size()) - 1;
        sim::EffectNode both;
        both.kind = sim::EffectKind::Set;
        both.children = through_kids;
        both.children.push_back(int32_t(b.tree.size()) - 1);
        b.tree.push_back(std::move(both));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "Teleport") {
        auto cap_value = [&](const char* field) -> std::string {
            const auto& kids = cat.resolved("CEffect", eff);
            for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
                if (it->name != field) continue;
                if (const std::string* v = it->attr("Value")) return *v;
                if (const std::string* v = it->attr("value")) return *v;
                return {};
            }
            return {};
        };
        const WhichUnitRef which = which_unit(cat, "CEffect", eff);
        if (!which.value.empty() && !which.on_caster()) return -1;
        sim::EffectNode n;
        n.kind = sim::EffectKind::Teleport;
        n.teleport_to_source = (cap_value("TargetLocation") == "SourcePoint");
        for (const core::XmlNode& tl : cat.resolved("CEffect", eff))
            if (tl.name == "TargetLocation" && tl.attr("Effect") && !tl.attr("Effect")->empty() &&
                cap_value("TargetLocation") == "TargetPoint")
                n.teleport_to_cast_point = true;
        if (!std::getenv("OMC_TELEPORT_CLAMP_OLD"))
            if (auto r = cat.scalar_num("CEffect", eff, "Range"); r && *r > 0) n.teleport_range = sim::Fixed::from_double(*r);
        if (!std::getenv("OMC_TELEPORT_PLACEMENT_OLD")) {
            if (auto r = cat.scalar_num("CEffect", eff, "PlacementRange"); r && *r > 0 && *r < 500)
                n.teleport_place_range = sim::Fixed::from_double(*r);
            n.teleport_clear_orders = cat.scalar_num("CEffect", eff, "ClearQueuedOrders").value_or(1) != 0;
        }
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "ModifyPlayer") {
        static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
        if (kBlindOld || !b.full_tree) return -1;
        sim::EffectNode n;
        n.kind = sim::EffectKind::ModifyPlayer;
        for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
            if (f.name == "Resources") {
                const std::string ix = f.attr_or("index", "");
                const int v = std::atoi(f.attr_or("value", "0").c_str());
                if (ix == "Minerals") n.res_minerals = v;
                else if (ix == "Vespene") n.res_gas = v;
                else if (v != 0) b.unbuilt.push_back("Resources " + ix + " on " + eff);
            } else if (f.name == "Upgrades") {
                b.unbuilt.push_back("Upgrades on " + eff);
            }
        }
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "RandomPointInCircle") {
        static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
        if (kBlindOld || !b.full_tree) return -1;
        const int32_t child = build_effect_rec(cat, cat.scalar("CEffect", eff, "Effect").value_or(""), b, depth + 1);
        if (child < 0) return -1;
        sim::EffectNode n;
        n.kind = sim::EffectKind::RandomPointInCircle;
        n.children = {child};
        n.circle_radius = sim::Fixed::from_double(cat.scalar_num("CEffect", eff, "Radius").value_or(0));
        n.circle_edge = cat.scalar_num("CEffect", eff, "RestrictToCircumference").value_or(0) != 0;
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "EnumTransport") {
        static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
        if (kBlindOld) return -1;
        const std::string each = cat.scalar("CEffect", eff, "Effect").value_or("");
        const int32_t child = build_effect_rec(cat, each, b, depth + 1);
        if (child < 0) return -1;
        sim::EffectNode n;
        n.kind = sim::EffectKind::EnumTransport;
        n.children = {child};
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "IssueOrder") {
        static const bool kSourceHolderOld = std::getenv("OMC_SPAWN_OFFSET_OLD") != nullptr;
        const std::string abil = cat.scalar("CEffect", eff, "Abil").value_or("");
        static const bool kAutocastOld = std::getenv("OMC_ORDER_AUTOCAST_OLD") != nullptr;
        if (!kAutocastOld && b.full_tree && !abil.empty()) {
            bool set = false, on = false;
            for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
                if (f.name != "CmdFlags") continue;
                if (f.attr_or("index", "") == "SetAutoCast") set = f.attr_or("value", "1") != "0";
                if (f.attr_or("index", "") == "SetAutoCastOn") on = f.attr_or("value", "1") != "0";
            }
            if (set) {
                sim::EffectNode n;
                n.kind = sim::EffectKind::IssueOrder;
                n.issue_autocast = abil;
                n.issue_autocast_on = on;
                n.beh_on_caster = which_unit(cat, "CEffect", eff).on_caster();
                n.issue_on_source = !kSourceHolderOld && which_unit(cat, "CEffect", eff).value == "Source";
                b.tree.push_back(std::move(n));
                return int32_t(b.tree.size()) - 1;
            }
        }
        static const bool kBlindOrderOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
        if (const data::Catalog::Entry* ae = abil.empty() ? nullptr : cat.find("CAbil", abil);
            !kBlindOrderOld && b.full_tree && ae && ae->tag.rfind("CAbilEffect", 0) == 0) {
            const std::string ordered = cat.cabil_effect_link(abil);
            const int32_t body = build_effect_rec(cat, ordered, b, depth + 1);
            if (body < 0) return -1;
            sim::EffectNode n;
            n.kind = sim::EffectKind::IssueOrder;
            n.issue_effect = body;
            n.issue_keep_target = g_weapon_tree && !std::getenv("OMC_LOCUST_SWOOP_OLD");
            n.beh_on_caster = which_unit(cat, "CEffect", eff).on_caster();
            n.issue_on_source = !kSourceHolderOld && which_unit(cat, "CEffect", eff).value == "Source";
            n.issue_range = sim::Fixed::from_double(cat.scalar_num("CAbil", abil, "Range").value_or(0));
            for (const core::XmlNode& f : cat.resolved("CEffect", eff))
                if (f.name == "Target")
                    if (const std::string* fx = f.attr("Effect"); fx && !fx->empty()) {
                        n.issue_frame = behavior_id_hash(*fx);
                        b.frame_refs.push_back(n.issue_frame);
                        n.issue_frame_point = f.attr_or("Value", "") == "TargetPoint" && !OMC_ENV_ONCE("OMC_ISSUE_POINT_OLD");
                    }
            b.tree.push_back(std::move(n));
            return int32_t(b.tree.size()) - 1;
        }
        if (const data::Catalog::Entry* ae = abil.empty() ? nullptr : cat.find("CAbil", abil);
            !kBlindOrderOld && b.full_tree && ae && ae->tag == "CAbilMorph") {
            sim::EffectNode n;
            n.kind = sim::EffectKind::IssueOrder;
            n.issue_morph = abil;
            for (const core::XmlNode& f : cat.resolved("CEffect", eff))
                if (f.name == "CmdFlags" && f.attr_or("index", "") == "Preempt") n.issue_preempt = f.attr_or("value", "1") != "0";
            n.beh_on_caster = which_unit(cat, "CEffect", eff).on_caster();
            n.issue_on_source = !kSourceHolderOld && which_unit(cat, "CEffect", eff).value == "Source";
            b.tree.push_back(std::move(n));
            return int32_t(b.tree.size()) - 1;
        }
        static const bool kHaltOld = std::getenv("OMC_REGEN_SUPPRESS_OLD") != nullptr;
        if (const data::Catalog::Entry* ae = abil.empty() ? nullptr : cat.find("CAbil", abil);
            !kHaltOld && b.full_tree && ae && ae->tag == "CAbilBuild") {
            b.tolerated.push_back("IssueOrder " + abil + " on " + eff);
            sim::EffectNode n;
            n.kind = sim::EffectKind::Set;
            b.tree.push_back(std::move(n));
            return int32_t(b.tree.size()) - 1;
        }
        std::string low = abil;
        for (char& c : low)
            if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        auto has = [&](const char* s) { return abil.find(s) != std::string::npos; };
        std::int16_t ord = -1;
        if (low == "move")
            ord = std::int16_t(sim::OrderType::Move);
        else if (low == "attack")
            ord = std::int16_t(sim::OrderType::Attack);
        else if (low == "patrol")
            ord = std::int16_t(sim::OrderType::Patrol);
        else if (low == "hold" || low == "holdposition")
            ord = std::int16_t(sim::OrderType::HoldPosition);
        else if (low == "stop")
            ord = sim::kIssueOrderStop;
        else if (low == "gather")
            ord = std::int16_t(sim::OrderType::Gather);
        else if (has("Stop"))
            ord = sim::kIssueOrderStop;
        else if (has("Gather"))
            ord = std::int16_t(sim::OrderType::Gather);
        else if (has("Hold"))
            ord = std::int16_t(sim::OrderType::HoldPosition);
        if (ord < 0) return -1;
        sim::EffectNode n;
        n.kind = sim::EffectKind::IssueOrder;
        n.issue_order = ord;
        n.beh_on_caster = which_unit(cat, "CEffect", eff).on_caster();
            n.issue_on_source = !kSourceHolderOld && which_unit(cat, "CEffect", eff).value == "Source";
        static const bool kOrderFrameOld = std::getenv("OMC_ORDER_FRAME_OLD") != nullptr;
        for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
            if (!kOrderFrameOld && f.name == "Target")
                if (const std::string* fx = f.attr("Effect"); fx && !fx->empty()) {
                    n.issue_frame = behavior_id_hash(*fx);
                    b.frame_refs.push_back(n.issue_frame);
                    n.issue_frame_point = f.attr_or("Value", "") == "TargetPoint" && !OMC_ENV_ONCE("OMC_ISSUE_POINT_OLD");
                }
            if (f.name != "CmdFlags") continue;
            if (f.attr_or("index", "") == "Queued") n.issue_queued = f.attr_or("value", "1") != "0";
        }
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "CreateHealer") {
        const auto rate = cat.scalar_num("CEffect", eff, "RechargeVitalRate");
        if (!rate || *rate <= 0) return -1;
        sim::EffectNode n;
        n.kind = sim::EffectKind::CreateHealer;
        n.amount = sim::Fixed::from_double(*rate);
        n.heal_drain_factor =
            sim::Fixed::from_double(cat.scalar_num("CEffect", eff, "DrainVitalCostFactor").value_or(0.0));
        if (cat.scalar("CEffect", eff, "RechargeVital").value_or("") == "Shields")
            n.heal_vital = sim::HealVital::Shields;
        if (const auto ie = cat.scalar("CEffect", eff, "InitialEffect"); ie && !ie->empty()) {
            const int32_t child = build_effect_rec(cat, *ie, b, depth + 1);
            if (child >= 0) n.children = {child};
        }
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "Damage") {
        auto d = cat.effect_damage(eff);
        const double sb = cat.scalar_num("CEffect", eff, "ShieldBonus").value_or(0.0);
        bool kill = false;
        for (const core::XmlNode& f : cat.resolved("CEffect", eff))
            if (f.name == "Flags" && f.attr_or("index", "") == "Kill" && f.attr_or("value", "1") != "0") kill = true;
        double frac_cur[3] = {0, 0, 0};
        bool unread_payload = false;
        if (b.full_tree)
            for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
                const double v = std::strtod(f.attr_or("value", "0").c_str(), nullptr);
                if (f.name == "VitalFractionCurrent") {
                    const std::string ix = f.attr_or("index", "");
                    const int k = ix == "Life" ? 0 : ix == "Shields" ? 1 : ix == "Energy" ? 2 : -1;
                    if (k >= 0) frac_cur[k] = v;
                } else if ((f.name == "VitalFractionMax" || f.name == "VitalBonus" || f.name == "LeechFraction") && v != 0) {
                    unread_payload = true;
                    b.unbuilt.push_back(f.name + " on " + eff);
                }
            }
        const bool has_frac = frac_cur[0] != 0 || frac_cur[1] != 0 || frac_cur[2] != 0;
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
        sim::EffectNode n;
        n.kind = sim::EffectKind::Damage;
        n.damage_kill = kill;
        if (kill && (g_weapon_tree || g_launch_effect))
            n.kill_source = names_caster_location(effect_cap_value(cat, eff, "ImpactLocation"));
        static const bool kKillAtOld = std::getenv("OMC_DISGUISE_OLD") != nullptr;
        if (kill && !g_weapon_tree && !kKillAtOld && b.full_tree) {
            const std::string at = effect_cap_value(cat, eff, "ImpactLocation");
            if (at == "CasterUnit" || at == "Caster") n.kill_source = true;
            else if (at == "SourceUnit" || at == "Source") n.kill_holder = true;
        }
        n.death_code = sim::death_code_of(cat.scalar("CEffect", eff, "Death").value_or(""));
        if (g_weapon_tree && !std::getenv("OMC_LURKER_SPINE_OLD") && !g_weapon_display.empty() && eff == g_weapon_display)
            n.dmg_weapon_amount = true;
        {
            const std::string ks = cat.scalar("CEffect", eff, "Kind").value_or("");
            n.damage_kind = ks == "Melee"    ? sim::kDamageKindMelee
                            : ks == "Ranged" ? sim::kDamageKindRanged
                            : ks == "Splash" ? sim::kDamageKindSplash
                                             : sim::kDamageKindSpell;
        }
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
            } else if (r.name == "AttributeBonus") {
                const std::uint32_t bit = filter_attr_bit(r.attr_or("index", ""));
                const std::string v = r.attr_or("value", "");
                if (bit && !v.empty()) {
                    n.wpn_bonus_attr = bit;
                    n.wpn_bonus_amount = sim::Fixed::from_double(std::strtod(v.c_str(), nullptr));
                }
            }
        }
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
                for (const core::XmlNode& f : cat.resolved("CEffect", eff))
                    if (f.name == "ExcludeArray" && f.attr_or("Value", "") != "Outer" &&
                        (OMC_ENV_ONCE("OMC_DAMAGE_AREA_FILTERS_OLD") || f.attr_or("removed", "") != "1"))
                        b.unbuilt.push_back("Damage area ExcludeArray on " + eff);
            }
        }
        n.armor_reduction = sim::Fixed::from_double(cat.effect_armor_reduction(eff));
        n.damage_hidden = cat.effect_damage_hidden(eff);
        n.gates = parse_effect_vital_gates(cat, eff);
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "ApplyBehavior") {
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
            const int r = compile_validator(cat, vid, n.beh_disable_ops, 0, false);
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
        n.gates = parse_effect_vital_gates(cat, eff);
        if (!bb->initial_effect.empty()) n.initial = build_effect_rec(cat, bb->initial_effect, b, depth + 1);
        if (!bb->periodic_effect.empty() && bb->dmg_period > 0.0) {
            n.periodic = build_effect_rec(cat, bb->periodic_effect, b, depth + 1);
            n.period = sim::Fixed::from_double(bb->dmg_period);
        }
        if (!bb->final_effect.empty()) n.final_effect = build_effect_rec(cat, bb->final_effect, b, depth + 1);
        if (!bb->expire_effect.empty()) n.expire = build_effect_rec(cat, bb->expire_effect, b, depth + 1);
        if (const data::Catalog::DamageResponse dr = cat.behavior_damage_response(*beh); !dr.handled.empty())
            n.resp_handled = build_effect_rec(cat, dr.handled, b, depth + 1);
        n.beh_resp_fatal = cat.behavior_damage_response(*beh).fatal;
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
            unread_modification(cat, *beh, unread, soft);
            if (g_weapon_tree && !std::getenv("OMC_LOCUST_SWOOP_OLD"))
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
            const int r = compile_validator(cat, vid, n.beh_remove_ops, 0, false);
            if (r >= 0) n.beh_remove_roots.push_back(std::uint16_t(r));
        }
        for (const sim::ValidatorOp& rop : n.beh_remove_ops)
            if (rop.frame_tag != 0) b.frame_refs.push_back(rop.frame_tag);
        if (which_unit(cat, "CEffect", eff).on_caster()) n.beh_on_caster = true;
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "UseCalldown") {
        const std::string ce = cat.scalar("CEffect", eff, "CalldownEffect").value_or("");
        if (ce.empty()) return -1;
        std::string ammo;
        for (const std::string& ab : cat.ids("CAbil")) {
            const data::Catalog::Entry* ae = cat.find("CAbil", ab);
            if (!ae || ae->tag != "CAbilArmMagazine") continue;
            if (cat.scalar("CAbil", ab, "CalldownEffect").value_or("") != eff) continue;
            for (const core::XmlNode& info : cat.resolved("CAbil", ab))
                if (info.name == "InfoArray" && !info.attr_or("Unit", "").empty()) { ammo = info.attr_or("Unit", ""); break; }
            if (!ammo.empty()) break;
        }
        if (ammo.empty()) return -1;
        const int32_t child = build_effect_rec(cat, ce, b, depth + 1);
        if (child < 0) return -1;
        sim::EffectNode n;
        n.kind = sim::EffectKind::UseCalldown;
        n.children = {child};
        n.calldown_unit = ammo;
        n.calldown_count = std::max(1, int(cat.scalar_num("CEffect", eff, "CalldownCount").value_or(1)));
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "DestroyPersistent") {
        auto cap = [&](const char* field) -> std::string {
            const auto& kids = cat.resolved("CEffect", eff);
            for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
                if (it->name != field) continue;
                if (const std::string* v = it->attr("Value")) return *v;
                if (const std::string* v = it->attr("value")) return *v;
                return {};
            }
            return {};
        };
        sim::EffectNode n;
        n.kind = sim::EffectKind::DestroyPersistent;
        const std::string which = cat.scalar("CEffect", eff, "Effect").value_or("");
        n.destroy_src = which.empty() ? 0u : behavior_id_hash(which);
        n.destroy_count = int32_t(cat.scalar_num("CEffect", eff, "Count").value_or(0));
        n.radius = sim::Fixed::from_double(cat.scalar_num("CEffect", eff, "Radius").value_or(0));
        const std::string loc = cap("WhichLocation");
        n.destroy_at_source = loc == "SourcePoint" || loc == "CasterPoint" || loc == "SourceUnit" || loc == "CasterUnit";
        n.destroy_own_only = cap("OwningPlayer") == "Source";
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "CancelOrder") {
        sim::EffectNode n;
        n.kind = sim::EffectKind::CancelOrder;
        const std::string cmd = cat.scalar("CEffect", eff, "AbilCmd").value_or("");
        n.cancel_kind = cmd.rfind("attack", 0) == 0 ? 1 : 0;
        n.cancel_active = true;
        for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
            if (f.name != "Flags") continue;
            const std::string idx = f.attr_or("index", "");
            const bool on = f.attr_or("value", "1") != "0";
            if (idx == "Active") n.cancel_active = on;
            else if (idx == "Queued") n.cancel_queued = on;
        }
        n.remove_count = int32_t(cat.scalar_num("CEffect", eff, "Count").value_or(0));
        n.beh_on_caster = which_unit(cat, "CEffect", eff).on_caster();
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "TransferBehavior") {
        auto bl = cat.scalar("CEffect", eff, "Behavior");
        if (!bl || bl->empty()) return -1;
        auto ref = [&](const char* field) -> std::string {
            const auto& kids = cat.resolved("CEffect", eff);
            for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
                if (it->name != field) continue;
                if (const std::string* v = it->attr("Value")) return *v;
                if (const std::string* v = it->attr("value")) return *v;
                return {};
            }
            return {};
        };
        auto is_caster = [](const std::string& v) { return v == "Caster" || v == "CasterUnit" || v == "Source" || v == "SourceUnit"; };
        sim::EffectNode n;
        n.kind = sim::EffectKind::TransferBehavior;
        n.behavior_tag = behavior_id_hash(*bl);
        n.transfer_from_caster = is_caster(ref("LaunchUnit"));
        n.transfer_to_caster = is_caster(ref("ImpactUnit"));
        n.transfer_copy = cat.scalar("CEffect", eff, "Copy").value_or("0") == "1";
        for (const core::XmlNode& f : cat.resolved("CEffect", eff))
            if (f.name == "LaunchUnit")
                if (const std::string* fx = f.attr("Effect"); fx && !fx->empty()) {
                    n.transfer_from_frame = behavior_id_hash(*fx);
                    b.frame_refs.push_back(n.transfer_from_frame);
                }
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    static const bool kMagazineOld = std::getenv("OMC_MAGAZINE_OLD") != nullptr;
    if (!kMagazineOld && sub == "UserData") {
        b.tolerated.push_back("UserData " + eff + " (no reader of the value in the data)");
        sim::EffectNode nn;
        nn.kind = sim::EffectKind::Set;
        b.tree.push_back(std::move(nn));
        return int32_t(b.tree.size()) - 1;
    }
    if (!kMagazineOld && sub == "AddTrackedUnit") {
        const std::string trk = cat.scalar("CEffect", eff, "BehaviorLink").value_or("");
        const data::Catalog::Entry* te = trk.empty() ? nullptr : cat.find("CBehavior", trk);
        if (!te || te->tag != "CBehaviorUnitTracker") return -1;
        const std::string which = effect_cap_value(cat, eff, "TrackedUnit");
        if (!which.empty() && which != "Target" && which != "TargetUnit") return -1;
        sim::EffectNode nn;
        nn.kind = sim::EffectKind::AddTrackedUnit;
        nn.behavior_tag = behavior_id_hash(trk);
        nn.track_max = int(cat.scalar_num("CBehavior", trk, "MaxTrackedUnits").value_or(0));
        nn.track_replace_oldest = cat.scalar("CBehavior", trk, "UnitAddedAtMaxRule").value_or("") == "ReplaceOldest";
        b.tree.push_back(std::move(nn));
        return int32_t(b.tree.size()) - 1;
    }
    if (!kMagazineOld && (sub == "EnumMagazine" || sub == "ReleaseMagazine")) {
        std::string which = "Target";
        for (const core::XmlNode& f : cat.resolved("CEffect", eff))
            if (f.name == "WhichUnit") {
                if (f.attr("Effect")) return -1;
                which = f.attr_or("Value", which);
            }
        if (which != "Target" && which != "Caster") return -1;
        sim::EffectNode nn;
        nn.mag_on_caster = which == "Caster";
        if (sub == "ReleaseMagazine") {
            nn.kind = sim::EffectKind::ReleaseMagazine;
        } else {
            nn.kind = sim::EffectKind::EnumMagazine;
            const std::string in = cat.scalar("CEffect", eff, "EffectInternal").value_or("");
            const std::string ex = cat.scalar("CEffect", eff, "EffectExternal").value_or("");
            if (in.empty() && ex.empty()) return -1;
            const int32_t ri = in.empty() ? -1 : build_effect_rec(cat, in, b, depth + 1);
            const int32_t re = ex.empty() ? -1 : build_effect_rec(cat, ex, b, depth + 1);
            if ((!in.empty() && ri < 0) || (!ex.empty() && re < 0)) return -1;
            nn.initial = ri;
            nn.impact = re;
            nn.search_max_count = int32_t(cat.scalar_num("CEffect", eff, "MaxCount").value_or(0));
        }
        b.tree.push_back(std::move(nn));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "RemoveBehavior") {
        auto bl = cat.scalar("CEffect", eff, "BehaviorLink");
        if (!bl || bl->empty()) return -1;
        sim::EffectNode n;
        n.kind = sim::EffectKind::RemoveBehavior;
        n.behavior_tag = behavior_id_hash(*bl);
        n.beh_on_caster = which_unit(cat, "CEffect", eff).on_caster();
        n.remove_count = int32_t(cat.scalar_num("CEffect", eff, "Count").value_or(0));
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (sub == "ModifyUnit") {
        static const bool kModFlagsOld = std::getenv("OMC_MODIFY_FLAGS_OLD") != nullptr;
        if (!kModFlagsOld && b.full_tree) {
            bool owner = false, mimic = false, other = false;
            for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
                if (f.name == "VitalArray" || f.name == "Cost" || f.name == "Weapon" || f.name == "SalvageFactor" ||
                    f.name == "Charge" || f.name == "Cooldown" || f.name == "XPGain" || f.name == "ModifyTurret")
                    other = true;
                if (f.name != "ModifyFlags" || f.attr_or("value", "1") == "0") continue;
                const std::string ix = f.attr_or("index", "");
                if (ix == "Owner") owner = true;
                else if (ix == "Mimic") mimic = true;
                else if (ix != "CopyAutoCast") other = true;
            }
            const int32_t copy = int32_t(cat.scalar_num("CEffect", eff, "CopyOrderCount").value_or(0));
            if ((owner || mimic || copy > 0) && !other) {
                sim::EffectNode n;
                n.kind = sim::EffectKind::ModifyUnitFlags;
                if (owner) {
                    const std::string who = effect_cap_value(cat, eff, "ModifyOwnerPlayer");
                    if (who != "Caster" && who != "CasterUnit" && who != "Source" && who != "SourceUnit") return -1;
                    n.mod_owner = 1;
                }
                n.mod_mimic = mimic;
                n.copy_orders = copy;
                for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
                    if (f.name != "LaunchUnit") continue;
                    const std::string* fx = f.attr("Effect");
                    if (!fx || fx->empty()) {
                        const std::string v = f.attr_or("Value", "");
                        if (!v.empty() && v != "Caster" && v != "CasterUnit" && v != "Source" && v != "SourceUnit")
                            return -1;
                        continue;
                    }
                    const std::string v = f.attr_or("Value", "");
                    if (!v.empty() && v != "Target" && v != "TargetUnit") return -1;
                    n.transfer_from_frame = behavior_id_hash(*fx);
                    b.frame_refs.push_back(n.transfer_from_frame);
                }
                b.tree.push_back(std::move(n));
                return int32_t(b.tree.size()) - 1;
            }
        }
        if (auto f = cat.effect_energy_fraction(eff); f && *f > 0) {
            sim::EffectNode n;
            n.kind = sim::EffectKind::ModifyEnergy;
            n.energy_fraction = sim::Fixed::from_double(*f);
            const auto own = cat.effect_vital_change(eff);
            n.vit_energy = sim::Fixed::from_double(own.energy);
            n.vit_energy_frac = sim::Fixed::from_double(own.energy_frac);
            n.gates = parse_effect_vital_gates(cat, eff);
            b.tree.push_back(std::move(n));
            return int32_t(b.tree.size()) - 1;
        }
        if (auto h = cat.effect_life_change(eff); h && *h > 0) {
            sim::EffectNode n;
            n.kind = sim::EffectKind::Heal;
            n.amount = sim::Fixed::from_double(*h);
            n.gates = parse_effect_vital_gates(cat, eff);
            b.tree.push_back(std::move(n));
            return int32_t(b.tree.size()) - 1;
        }
        if (auto ec = cat.effect_flat_energy_change(eff); ec && *ec < 0.0) {
            sim::EffectNode n;
            n.kind = sim::EffectKind::DrainEnergy;
            n.amount = sim::Fixed::from_double(-*ec);
            n.gates = parse_effect_vital_gates(cat, eff);
            b.tree.push_back(std::move(n));
            return int32_t(b.tree.size()) - 1;
        }
        if (b.full_tree) {
            bool salvage = false;
            double mf = 0, gf = 0;
            for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
                if (f.name == "ModifyFlags" && f.attr_or("index", "") == "Salvage") salvage = f.attr_or("value", "1") != "0";
                if (f.name != "SalvageFactor") continue;
                for (const core::XmlNode& r : f.children) {
                    if (r.name != "Resource") continue;
                    const double v = std::strtod(r.attr_or("value", "0").c_str(), nullptr);
                    if (r.attr_or("index", "") == "Minerals") mf = v < 0 ? -v : v;
                    else if (r.attr_or("index", "") == "Vespene") gf = v < 0 ? -v : v;
                }
            }
            if (salvage && (mf > 0 || gf > 0)) {
                sim::EffectNode n;
                n.kind = sim::EffectKind::ModifyVitals;
                n.salvage_mineral_frac = sim::Fixed::from_double(mf);
                n.salvage_gas_frac = sim::Fixed::from_double(gf);
                n.beh_on_caster = which_unit(cat, "CEffect", eff).on_caster();
                b.tree.push_back(std::move(n));
                b.tree_salvage.push_back(int32_t(b.tree.size()) - 1);
                return int32_t(b.tree.size()) - 1;
            }
        }
        if (const auto vc = cat.effect_vital_change(eff); vc.any) {
            sim::EffectNode n;
            n.kind = sim::EffectKind::ModifyVitals;
            n.vit_life = sim::Fixed::from_double(vc.life);
            n.vit_life_frac = sim::Fixed::from_double(vc.life_frac);
            n.vit_shields = sim::Fixed::from_double(vc.shields);
            n.vit_shields_frac = sim::Fixed::from_double(vc.shields_frac);
            n.vit_energy = sim::Fixed::from_double(vc.energy);
            n.vit_energy_frac = sim::Fixed::from_double(vc.energy_frac);
            n.beh_on_caster = which_unit(cat, "CEffect", eff).on_caster();
            n.gates = parse_effect_vital_gates(cat, eff);
            b.tree.push_back(std::move(n));
            return int32_t(b.tree.size()) - 1;
        }
        {
            static const bool kLockOnOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
            for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
                if (kLockOnOld || !b.full_tree || f.name != "ModifyTurret") continue;
                sim::EffectNode n;
                n.kind = sim::EffectKind::ModifyTurret;
                n.beh_on_caster = true;
                n.turret_clear = f.attr_or("Action", "") == "ClearTarget";
                if (const std::string aim = f.attr_or("AimCompleteEffect", ""); !aim.empty()) {
                    const int32_t k = build_effect_rec(cat, aim, b, depth + 1);
                    if (k < 0) return -1;
                    n.impact = k;
                }
                b.tree.push_back(std::move(n));
                return int32_t(b.tree.size()) - 1;
            }
        }
        for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
            if (f.name != "Weapon" || f.attr_or("CooldownOperation", "") != "Set") continue;
            sim::EffectNode n;
            n.kind = sim::EffectKind::WeaponCooldown;
            n.wpn_cd_weapon = f.attr_or("Weapon", "");
            n.wpn_cd_fraction = sim::Fixed::from_double(std::strtod(f.attr_or("CooldownFraction", "1").c_str(), nullptr));
            std::string impact;
            for (const core::XmlNode& iu : cat.resolved("CEffect", eff))
                if (iu.name == "ImpactUnit")
                    if (const std::string* v = iu.attr("Value")) impact = *v;
            n.beh_on_caster = impact == "Source" || impact == "Caster";
            n.gates = parse_effect_vital_gates(cat, eff);
            b.tree.push_back(std::move(n));
            return int32_t(b.tree.size()) - 1;
        }
        {
            std::vector<int32_t> ops;
            std::string impact;
            for (const core::XmlNode& iu : cat.resolved("CEffect", eff))
                if (iu.name == "ImpactUnit")
                    if (const std::string* v = iu.attr("Value")) impact = *v;
            for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
                if (f.name != "Cost") continue;
                const std::string* abil = f.attr("Abil");
                if (!abil || abil->empty()) continue;
                sim::EffectNode n;
                n.kind = sim::EffectKind::ModifyVitals;
                n.cd_abil_tag = behavior_id_hash(abil->substr(0, abil->find(',')));
                n.cd_op = f.attr_or("CooldownOperation", "Add") == "Set" ? 1 : 0;
                n.cd_time = sim::Fixed::from_double(std::strtod(f.attr_or("CooldownTimeUse", "0").c_str(), nullptr));
                n.beh_on_caster = impact == "Source" || impact == "Caster";
                b.tree.push_back(std::move(n));
                ops.push_back(int32_t(b.tree.size()) - 1);
            }
            if (ops.size() == 1) return ops[0];
            if (ops.size() > 1) {
                sim::EffectNode set;
                set.kind = sim::EffectKind::Set;
                set.children = ops;
                b.tree.push_back(std::move(set));
                return int32_t(b.tree.size()) - 1;
            }
        }
        {
            bool has_vital_row = false, names_change = false;
            for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
                if (f.name != "VitalArray") continue;
                has_vital_row = true;
                if (f.attr("Change") || f.attr("ChangeFraction") || !f.children.empty())
                    names_change = true;
            }
            if (has_vital_row && !names_change) {
                sim::EffectNode nn;
                nn.kind = sim::EffectKind::Set;
                b.tree.push_back(std::move(nn));
                return int32_t(b.tree.size()) - 1;
            }
        }
        {
            static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
            bool payload = false;
            for (const core::XmlNode& f : cat.resolved("CEffect", eff))
                if (f.name == "VitalArray" || f.name == "Cost" || f.name == "Weapon" || f.name == "ModifyFlags" ||
                    f.name == "SalvageFactor" || f.name == "Charge" || f.name == "Cooldown" || f.name == "XPGain")
                    payload = true;
            if (!kBlindOld && b.full_tree && !payload) {
                sim::EffectNode nn;
                nn.kind = sim::EffectKind::Set;
                b.tree.push_back(std::move(nn));
                return int32_t(b.tree.size()) - 1;
            }
        }
        return -1;
    }
    return -1;
}
}

int compile_unit_validator(const data::Catalog& cat, const std::string& vid, std::vector<sim::ValidatorOp>& ops) {
    return compile_validator(cat, vid, ops, 0, false, false);
}

int compile_unit_validator_strict(const data::Catalog& cat, const std::string& vid, std::vector<sim::ValidatorOp>& ops) {
    return compile_validator(cat, vid, ops, 0, false, true);
}

int32_t build_effect(const data::Catalog& cat, const std::string& effect_id, AbilityBuild& b) {
    const int32_t root = build_effect_rec(cat, effect_id, b, 0);
    b.tree_root = root;
    return root;
}

int32_t register_ability(sim::World& world, const AbilityBuild& b) {
    const int32_t n = int32_t(b.tree.size());
    static const bool kPassengerCostOld = std::getenv("OMC_ABIL_TARGET_MODE_OLD") != nullptr;
    if (b.tree.empty() || b.tree_root < 0 || b.tree_root >= n) {
        sim::AbilityDef flat = b.def;
        if (!kPassengerCostOld) flat.passenger_life_cost = b.life_cost;
        return world.add_ability(flat);
    }

    std::vector<int32_t> remap(b.tree.size(), -1);
    auto to_global = [&](sim::EffectRef& e) {
        if (e >= 0 && e < n) e = remap[e];
    };
    for (int32_t i = 0; i < n; ++i) {
        sim::EffectNode node = b.tree[i];
        for (sim::EffectRef& c : node.children) to_global(c);
        to_global(node.initial);
        to_global(node.periodic);
        to_global(node.expire);
        to_global(node.impact);
        to_global(node.final_effect);
        to_global(node.resp_handled);
        to_global(node.issue_effect);
        to_global(node.missile_interrupt);
        to_global(node.missile_launch);
        to_global(node.missile_launch_fx);
        for (sim::EffectRef& c : node.periodic_seq) to_global(c);
        remap[i] = world.add_effect(std::move(node));
    }
    sim::AbilityDef def = b.def;
    if (!kPassengerCostOld) def.passenger_life_cost = b.life_cost;
    to_global(def.cancel_effect_prep);
    return world.add_ability_with_root(def, remap[b.tree_root]);
}

namespace {
bool innate_hand_path(const data::Catalog& cat, const std::string& beh) {
    if (beh == "TerranBuildingBurnDown" || beh.rfind("Collapsible", 0) == 0) return true;
    const std::string req = cat.scalar("CBehavior", beh, "Requirements").value_or("");
    if (!req.empty() && cat.requires_off_creep(req)) return true;
    const std::string pe = cat.scalar("CBehavior", beh, "PeriodicEffect").value_or("");
    if (pe.empty()) return false;
    for (const core::XmlNode& f : cat.resolved("CEffect", pe))
        if (f.name == "Flags" && f.attr_or("index", "") == "Kill" && f.attr_or("value", "") == "1")
            for (const std::string& v : cat.array_links("CBehavior", beh, "DisableValidatorArray"))
                if (const auto* ve = cat.find("CValidator", v); ve && ve->tag == "CValidatorLocationCreep") return true;
    if (const auto area = cat.effect_enum_area(pe); area && !area->child.empty()) {
        const std::string applied = cat.scalar("CEffect", area->child, "Behavior").value_or("");
        const auto bb = applied.empty() ? std::nullopt : cat.behavior_buff(applied);
        if (bb && bb->cloak) return true;
    }
    return false;
}

struct InnateTimedStandIn {
    const char* behavior;
    const char* engine_system;
};
constexpr InnateTimedStandIn kInnateTimedStandIns[] = {
    {"CommandCenterKnockbackBehavior", "landing placement push"},
    {"TerranStructuresKnockbackBehavior", "landing placement push"},
    {"WorkerPeriodicRefineryCheck", "gather queue"},
    {"SCVMoveToGatherSeek", "gather queue"},
};

const char* innate_timed_stand_in(const std::string& beh) {
    for (const InnateTimedStandIn& s : kInnateTimedStandIns)
        if (beh == s.behavior) return s.engine_system;
    return nullptr;
}

bool plain_damage_response(const data::Catalog& cat, const std::string& beh, const data::Catalog::DamageResponse& dmg) {
    if (dmg.modify_limit != 0.0 || dmg.cooldown > 0.0) return false;
    auto read = [](const core::XmlNode& dr, const char* name) {
        if (const std::string* v = dr.attr(name)) return *v;
        for (const core::XmlNode& c : dr.children)
            if (c.name == name) return c.attr_or("value", "");
        return std::string();
    };
    for (const core::XmlNode& dr : cat.resolved("CBehavior", beh)) {
        if (dr.name != "DamageResponse") continue;
        if (const std::string c = read(dr, "Chance"); !c.empty() && std::strtod(c.c_str(), nullptr) != 1.0) return false;
        if (read(dr, "Location") == "Attacker" || !read(dr, "ValidatorArray").empty()) return false;
        if (const std::string f = read(dr, "TargetFilters"); f.find_first_not_of("-;,") != std::string::npos) return false;
    }
    return true;
}

sim::EffectRef innate_behavior_node(const data::Catalog& cat, sim::World& world, const std::string& beh,
                                    std::vector<std::string>* gaps_out = nullptr) {
    AbilityBuild t;
    t.full_tree = true;
    g_full_validators = true;
    g_full_tolerated = &t.tolerated;
    sim::EffectNode n;
    n.kind = sim::EffectKind::ApplyBehavior;
    n.behavior_tag = behavior_id_hash(beh);
    n.beh_permanent = true;
    auto sub = [&](const std::string& eff) -> int32_t {
        if (eff.empty()) return -1;
        const std::size_t gaps = t.unbuilt.size();
        const int32_t k = build_effect_rec(cat, eff, t, 1);
        if (k < 0 || t.unbuilt.size() != gaps) {
            if (gaps_out) {
                if (k < 0) gaps_out->push_back("effect " + eff + " not built");
                gaps_out->insert(gaps_out->end(), t.unbuilt.begin() + long(gaps), t.unbuilt.end());
            }
            t.unbuilt.resize(gaps);
            return -1;
        }
        return k;
    };
    bool disable_built = true;
    for (const std::string& vid : cat.array_links("CBehavior", beh, "DisableValidatorArray")) {
        const int r = compile_validator(cat, vid, n.beh_disable_ops, 0, false);
        if (r >= 0) n.beh_disable_roots.push_back(std::uint16_t(r));
        else disable_built = false;
    }
    n.beh_off_constructing = cat.behavior_buff_flag(beh, "DisableWhileUnderConstruction");
    if (!disable_built) {
        n.beh_disable_ops.clear();
        n.beh_disable_roots.clear();
        if (gaps_out) gaps_out->push_back("a DisableValidator of " + beh + " not built");
    }
    if (disable_built) {
        n.final_effect = sub(cat.scalar("CBehavior", beh, "FinalEffect").value_or(""));
        const data::Catalog::DeathResponse dr = cat.behavior_death_response(beh);
        if (dr.present && dr.chance >= 1.0) {
            n.death_resp = sub(dr.effect);
            for (const std::string& ty : dr.off_types)
                for (std::uint8_t c = 0; c < sizeof(sim::kDeathKindNames) / sizeof(sim::kDeathKindNames[0]); ++c)
                    if (ty == sim::kDeathKindNames[c]) n.death_resp_off |= std::uint16_t(1u << c);
        }
        const data::Catalog::DamageResponse dmg = cat.behavior_damage_response(beh);
        if (dmg.present && !dmg.handled.empty()) n.resp_handled = sub(dmg.handled);
        n.beh_resp_fatal = dmg.fatal;
        static const bool kRespMinOld = std::getenv("OMC_RESP_MINIMUM_OLD") != nullptr;
        if (!kRespMinOld && dmg.present) {
            n.beh_resp_kinds = dmg.kinds;
            n.beh_resp_min = sim::Fixed::from_double(dmg.minimum);
            n.beh_resp_clamp_min = sim::Fixed::from_double(dmg.clamp_min);
            n.beh_resp_clamp_max = sim::Fixed::from_double(dmg.clamp_max);
        }
    }
    bool gated = !cat.scalar("CBehavior", beh, "Requirements").value_or("").empty() || innate_hand_path(cat, beh);
    for (const std::string& vid : cat.array_links("CBehavior", beh, "DisableValidatorArray")) {
        const auto* ve = cat.find("CValidator", vid);
        if (!ve || ve->tag != "CValidatorUnitCompareBehaviorCount") continue;
        const auto* ce = cat.find("CBehavior", cat.scalar("CValidator", vid, "Behavior").value_or(""));
        if (ce && ce->tag == "CBehaviorConjoined") {
            gated = true;
            if (gaps_out) gaps_out->push_back("a DisableValidator of " + beh + " counts a conjoined behaviour");
        }
    }
    static const bool kModsOld = std::getenv("OMC_INNATE_MODS_OLD") != nullptr;
    if (disable_built && !gated && !kModsOld) {
        std::vector<sim::ValidatorOp> rv_ops;
        std::vector<std::uint16_t> rv_roots;
        bool rv_built = true;
        for (const std::string& vid : cat.array_links("CBehavior", beh, "RemoveValidatorArray")) {
            const int r = compile_validator(cat, vid, rv_ops, 0, false);
            if (r >= 0) rv_roots.push_back(std::uint16_t(r));
            else rv_built = false;
        }
        if (rv_built) {
            if (auto bb = cat.behavior_buff(beh)) {
                data::fold_modification_layers(cat, beh, *bb);
                fill_buff_fields(*bb, n);
                n.beh_cloak = bb->cloak;
                if (!sim::innate_stats_old()) {
                    n.beh_food = sim::Fixed::from_double(bb->food);
                    n.beh_life_max = sim::Fixed::from_double(bb->life_max_bonus);
                }
            }
            if (const data::Catalog::DamageResponse dmg = cat.behavior_damage_response(beh);
                dmg.fraction != 1.0 && !sim::innate_stats_old()) {
                if (plain_damage_response(cat, beh, dmg)) n.beh_resp_fraction = sim::Fixed::from_double(dmg.fraction);
                else if (gaps_out) gaps_out->push_back("the damage fraction of " + beh + " depends on a condition");
            }
            if (const data::Catalog::DamageResponse dmg = cat.behavior_damage_response(beh);
                dmg.modify_amount < 0.0 && !OMC_ENV_ONCE("OMC_INNATE_RESPONSE_AMOUNT_OLD")) {
                if (plain_damage_response(cat, beh, dmg)) {
                    n.beh_resp_amount = sim::Fixed::from_double(dmg.modify_amount);
                    n.beh_resp_kinds = dmg.kinds;
                } else if (gaps_out) {
                    gaps_out->push_back("the damage reduction of " + beh + " depends on a condition");
                }
            }
            if (!OMC_ENV_ONCE("OMC_INNATE_DURATION_OLD"))
                n.beh_update_disabled = cat.behavior_buff_flag(beh, "UpdateDurationWhileDisabled");
            n.beh_remove_ops = std::move(rv_ops);
            n.beh_remove_roots = std::move(rv_roots);
            n.beh_innate_full = true;
            const auto bd = cat.scalar_num("CBehavior", beh, "Duration");
            bool permanent_flag = false;
            for (const core::XmlNode& f : cat.resolved("CBehavior", beh))
                if (f.name == "BehaviorFlags" && f.attr_or("index", "") == "Permanent")
                    permanent_flag = f.attr_or("value", "1") != "0";
            if (bd && *bd > 0.0 && !permanent_flag) {
                n.duration = sim::Fixed::from_double(*bd);
                n.beh_permanent = false;
            }
        } else if (gaps_out) {
            gaps_out->push_back("a RemoveValidator of " + beh + " not built");
        }
    }
    static const bool kZonesOld = std::getenv("OMC_ZONES_OLD") != nullptr;
    static const bool kTimedOld = std::getenv("OMC_INNATE_TIMED_OLD") != nullptr;
    auto zone_periodic = [&](const std::string& per) {
        const auto area = per.empty() ? std::nullopt : cat.effect_enum_area(per);
        return area && !area->child.empty() && cat.effect_subclass(area->child) == "ApplyBehavior";
    };
    if (const char* sys = n.beh_innate_full && !kTimedOld ? innate_timed_stand_in(beh) : nullptr) {
        if (gaps_out) gaps_out->push_back("the timed effects of " + beh + " are left to the engine's " + sys);
    } else if (n.beh_innate_full && !kTimedOld) {
        n.initial = sub(cat.scalar("CBehavior", beh, "InitialEffect").value_or(""));
        const std::string per = cat.scalar("CBehavior", beh, "PeriodicEffect").value_or("");
        const double period = cat.scalar_num("CBehavior", beh, "Period").value_or(0.0);
        if (!per.empty() && period > 0.0 && (!kZonesOld || !zone_periodic(per))) {
            n.periodic = sub(per);
            if (n.periodic >= 0) n.period = sim::Fixed::from_double(period);
        }
        n.expire = sub(cat.scalar("CBehavior", beh, "ExpireEffect").value_or(""));
    } else if (n.beh_innate_full && !kZonesOld) {
        const std::string per = cat.scalar("CBehavior", beh, "PeriodicEffect").value_or("");
        const double period = cat.scalar_num("CBehavior", beh, "Period").value_or(0.0);
        if (period > 0.0 && zone_periodic(per)) {
            n.periodic = sub(per);
            if (n.periodic >= 0) n.period = sim::Fixed::from_double(period);
        }
    }
    g_full_validators = false;
    g_full_tolerated = nullptr;
    static const bool kInnateFramesOld = std::getenv("OMC_INNATE_FRAMES_OLD") != nullptr;
    if (!kInnateFramesOld)
        for (sim::EffectNode& fn : t.tree)
            if (fn.frame_tag != 0 && std::find(t.frame_refs.begin(), t.frame_refs.end(), fn.frame_tag) != t.frame_refs.end())
                fn.frame_saved = true;
    for (const auto& sp : t.tree_spawns)
        if (sp.first >= 0 && sp.first < int32_t(t.tree.size()) && t.tree[std::size_t(sp.first)].spawn_proto < 0)
            t.tree[std::size_t(sp.first)].spawn_proto = world.add_spawn_proto(make_unit(cat, sp.second, 0));
    t.tree.push_back(std::move(n));
    const int32_t count = int32_t(t.tree.size());
    std::vector<int32_t> remap(t.tree.size(), -1);
    auto to_global = [&](sim::EffectRef& e) {
        if (e >= 0 && e < count) e = remap[std::size_t(e)];
    };
    for (int32_t i = 0; i < count; ++i) {
        sim::EffectNode node = t.tree[std::size_t(i)];
        for (sim::EffectRef& c : node.children) to_global(c);
        to_global(node.initial);
        to_global(node.periodic);
        to_global(node.expire);
        to_global(node.impact);
        to_global(node.final_effect);
        to_global(node.resp_handled);
        to_global(node.death_resp);
        to_global(node.issue_effect);
        to_global(node.missile_interrupt);
        to_global(node.missile_launch);
        to_global(node.missile_launch_fx);
        for (sim::EffectRef& c : node.periodic_seq) to_global(c);
        remap[std::size_t(i)] = world.add_effect(std::move(node));
    }
    return remap.back();
}
}

std::vector<std::string> innate_behavior_gaps(const data::Catalog& cat, const std::string& beh) {
    sim::World scratch;
    std::vector<std::string> gaps;
    innate_behavior_node(cat, scratch, beh, &gaps);
    return gaps;
}

sim::EffectRef behavior_effect(const data::Catalog& cat, sim::World& world, const std::string& beh) {
    if (beh.empty() || !cat.find("CBehavior", beh)) return sim::kNoEffect;
    return innate_behavior_node(cat, world, beh);
}

std::unordered_map<std::string, std::vector<sim::EffectRef>> build_innate_behaviors(const data::Catalog& cat,
                                                                                   sim::World& world) {
    std::unordered_map<std::string, std::vector<sim::EffectRef>> out;
    std::unordered_map<std::string, sim::EffectRef> by_behavior;
    for (const std::string& unit : cat.ids("CUnit")) {
        const data::Catalog::Entry* ue = cat.find("CUnit", unit);
        if (!ue || ue->is_default) continue;
        std::vector<sim::EffectRef> refs;
        for (const std::string& beh : cat.array_links("CUnit", unit, "BehaviorArray")) {
            if (beh.empty() || !cat.find("CBehavior", beh)) continue;
            auto it = by_behavior.find(beh);
            if (it == by_behavior.end()) it = by_behavior.emplace(beh, innate_behavior_node(cat, world, beh)).first;
            if (it->second >= 0 && std::find(refs.begin(), refs.end(), it->second) == refs.end())
                refs.push_back(it->second);
        }
        if (!refs.empty()) out.emplace(unit, std::move(refs));
    }
    return out;
}

namespace {
void weapon_side_behaviors(const data::Catalog& cat, const std::string& eff, int depth, std::vector<std::string>& out) {
    if (depth > 12 || eff.empty() || !cat.find("CEffect", eff)) return;
    const std::string sub = cat.effect_subclass(eff);
    if (sub == "ApplyBehavior") {
        if (std::find(out.begin(), out.end(), eff) == out.end()) out.push_back(eff);
        return;
    }
    if (sub == "Set")
        for (const std::string& c : cat.effect_set_children(eff)) weapon_side_behaviors(cat, c, depth + 1, out);
    if (sub == "LaunchMissile")
        weapon_side_behaviors(cat, cat.scalar("CEffect", eff, "ImpactEffect").value_or(""), depth + 1, out);
}

bool weapon_kills_source(const data::Catalog& cat, const std::string& eff, int depth) {
    if (depth > 12 || eff.empty() || !cat.find("CEffect", eff)) return false;
    const std::string sub = cat.effect_subclass(eff);
    if (sub == "Set") {
        for (const std::string& c : cat.effect_set_children(eff))
            if (weapon_kills_source(cat, c, depth + 1)) return true;
        return false;
    }
    if (sub != "Damage") return false;
    bool kill = false;
    std::string where;
    for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
        if (f.name == "Flags" && f.attr_or("index", "") == "Kill" && f.attr_or("value", "1") != "0") kill = true;
        if (f.name == "ImpactLocation") where = f.attr_or("Value", "");
    }
    return kill && (where == "SourceUnit" || where == "CasterUnit");
}

bool tree_releases_magazine(const data::Catalog& cat, const std::string& eff, int depth) {
    if (depth > 12 || eff.empty() || !cat.find("CEffect", eff)) return false;
    const std::string sub = cat.effect_subclass(eff);
    if (sub == "ReleaseMagazine") return true;
    if (sub == "Set") {
        for (const std::string& c : cat.effect_set_children(eff))
            if (tree_releases_magazine(cat, c, depth + 1)) return true;
        return false;
    }
    if (sub == "Switch") {
        for (const core::XmlNode& node : cat.resolved("CEffect", eff))
            if (node.name == "CaseArray")
                if (const std::string* e = node.attr("Effect"); e && tree_releases_magazine(cat, *e, depth + 1)) return true;
        return tree_releases_magazine(cat, cat.scalar("CEffect", eff, "CaseDefault").value_or(""), depth + 1);
    }
    return false;
}

sim::EffectRef weapon_side_node(const data::Catalog& cat, sim::World& world, const std::string& weapon,
                                std::vector<std::string>* gaps_out, bool* whole = nullptr) {
    std::vector<std::string> effs;
    const std::string top = cat.weapon_effect_id(weapon);
    static const bool kSpineOld = std::getenv("OMC_LURKER_SPINE_OLD") != nullptr;
    const bool spine = !kSpineOld && persistent_steps_from_source(cat, top);
    static const bool kSwoopOld = std::getenv("OMC_LOCUST_SWOOP_OLD") != nullptr;
    bool swoop = false;
    if (!kSwoopOld && cat.effect_subclass(top) == "IssueOrder" && effect_cap_value(cat, top, "WhichUnit") == "Source") {
        const std::string abil = cat.scalar("CEffect", top, "Abil").value_or("");
        const data::Catalog::Entry* ae = abil.empty() ? nullptr : cat.find("CAbil", abil);
        swoop = ae && ae->tag.rfind("CAbilEffect", 0) == 0;
    }
    static const bool kEscortOld = std::getenv("OMC_BROOD_ESCORT_OLD") != nullptr;
    const bool escort = !kEscortOld && (cat.effect_subclass(top) == "EnumMagazine" || tree_releases_magazine(cat, top, 0));
    const bool tree = weapon_kills_source(cat, top, 0) || spine || swoop || escort;
    if (whole) *whole = tree;
    if (tree) effs.push_back(top);
    else weapon_side_behaviors(cat, top, 0, effs);
    g_weapon_tree = tree;
    if (effs.empty()) {
        g_weapon_tree = false;
        return -1;
    }
    g_weapon_display = spine ? cat.scalar("CWeapon", weapon, "DisplayEffect").value_or("") : std::string();
    AbilityBuild t;
    t.full_tree = true;
    g_full_validators = true;
    g_full_tolerated = &t.tolerated;
    sim::EffectNode root;
    root.kind = sim::EffectKind::Set;
    for (const std::string& eff : effs) {
        const std::size_t gaps = t.unbuilt.size();
        const int32_t k = build_effect_rec(cat, eff, t, 1);
        if (k < 0 || t.unbuilt.size() != gaps) {
            if (gaps_out) {
                if (k < 0) gaps_out->push_back("effect " + eff + " not built");
                gaps_out->insert(gaps_out->end(), t.unbuilt.begin() + long(gaps), t.unbuilt.end());
            }
            t.unbuilt.resize(gaps);
            continue;
        }
        root.children.push_back(k);
    }
    g_full_validators = false;
    g_full_tolerated = nullptr;
    g_weapon_tree = false;
    g_weapon_display.clear();
    if (root.children.empty()) return -1;
    if (spine || escort)
        for (sim::EffectNode& fn : t.tree) {
            if (fn.frame_tag != 0 && std::find(t.frame_refs.begin(), t.frame_refs.end(), fn.frame_tag) != t.frame_refs.end())
                fn.frame_saved = true;
            if (fn.kind == sim::EffectKind::Damage)
                for (const sim::ValidatorOp& op : fn.validators)
                    if (op.kind == sim::ValidatorOp::NoMarker) fn.adds_marker = true;
        }
    for (const auto& sp : t.tree_spawns)
        if (sp.first >= 0 && sp.first < int32_t(t.tree.size()) && t.tree[std::size_t(sp.first)].spawn_proto < 0)
            t.tree[std::size_t(sp.first)].spawn_proto = world.add_spawn_proto(make_unit(cat, sp.second, 0));
    t.tree.push_back(std::move(root));
    const int32_t count = int32_t(t.tree.size());
    std::vector<int32_t> remap(t.tree.size(), -1);
    auto to_global = [&](sim::EffectRef& e) {
        if (e >= 0 && e < count) e = remap[std::size_t(e)];
    };
    for (int32_t i = 0; i < count; ++i) {
        sim::EffectNode node = t.tree[std::size_t(i)];
        for (sim::EffectRef& c : node.children) to_global(c);
        to_global(node.initial);
        to_global(node.periodic);
        to_global(node.expire);
        to_global(node.impact);
        to_global(node.final_effect);
        to_global(node.resp_handled);
        to_global(node.death_resp);
        to_global(node.issue_effect);
        to_global(node.missile_interrupt);
        to_global(node.missile_launch);
        to_global(node.missile_launch_fx);
        for (sim::EffectRef& c : node.periodic_seq) to_global(c);
        remap[std::size_t(i)] = world.add_effect(std::move(node));
    }
    return remap.back();
}
}

std::vector<std::string> weapon_side_gaps(const data::Catalog& cat, const std::string& weapon) {
    if (cat.find("CWeapon", weapon) == nullptr) return {"no weapon " + weapon};
    sim::World scratch;
    std::vector<std::string> gaps;
    weapon_side_node(cat, scratch, weapon, &gaps);
    return gaps;
}

std::unordered_map<std::string, std::vector<sim::Fixed>> build_weapon_strikes(const data::Catalog& cat) {
    std::unordered_map<std::string, std::vector<sim::Fixed>> out;
    for (const std::string& unit : cat.ids("CUnit")) {
        const data::Catalog::Entry* ue = cat.find("CUnit", unit);
        if (!ue || ue->is_default) continue;
        for (const std::string& w : cat.array_links("CUnit", unit, "WeaponArray")) {
            if (w.empty() || out.count(w) || !cat.find("CWeapon", w)) continue;
            std::string eff = cat.weapon_effect_id(w);
            static const bool kSetOld = std::getenv("OMC_STRIKE_SET_OLD") != nullptr;
            if (!kSetOld && cat.effect_subclass(eff) == "Set") {
                std::vector<std::string> found;
                std::vector<std::string> seen;
                std::function<void(const std::string&, int)> walk = [&](const std::string& id, int depth) {
                    if (id.empty() || depth > 4 || std::find(seen.begin(), seen.end(), id) != seen.end()) return;
                    seen.push_back(id);
                    const std::string sub = cat.effect_subclass(id);
                    if (sub == "CreatePersistent") {
                        found.push_back(id);
                    } else if (sub == "Set") {
                        for (const std::string& c : cat.array_links("CEffect", id, "EffectArray")) walk(c, depth + 1);
                    } else if (sub == "EnumArea") {
                        if (auto a = cat.effect_enum_area(id)) walk(a->child, depth + 1);
                    }
                };
                for (const std::string& c : cat.array_links("CEffect", eff, "EffectArray")) walk(c, 1);
                if (found.size() == 1) {
                    eff = found.front();
                } else if (found.size() > 1) {
                    std::vector<double> times;
                    for (const std::string& p : found) {
                        const int n = int(cat.scalar_num("CEffect", p, "PeriodCount").value_or(1));
                        const std::vector<std::string> per = cat.array_links("CEffect", p, "PeriodicPeriodArray");
                        if (per.empty()) continue;
                        double t = cat.scalar_num("CEffect", p, "InitialDelay").value_or(0.0);
                        for (int k = 0; k < n; ++k) {
                            t += std::strtod(per[std::size_t(k) % per.size()].c_str(), nullptr);
                            times.push_back(t);
                        }
                    }
                    std::sort(times.begin(), times.end());
                    if (times.size() >= 2) {
                        std::vector<sim::Fixed> at;
                        for (double t : times)
                            at.push_back(sim::Fixed::from_ratio(int(std::lround((t - times.front()) * 4096.0)), 4096));
                        out.emplace(w, std::move(at));
                    }
                    continue;
                }
            }
            if (cat.effect_subclass(eff) != "CreatePersistent") continue;
            const int count = int(cat.scalar_num("CEffect", eff, "PeriodCount").value_or(1));
            const std::vector<std::string> periods = cat.array_links("CEffect", eff, "PeriodicPeriodArray");
            if (count < 2 || periods.empty()) continue;
            std::vector<sim::Fixed> at;
            double t = 0.0;
            for (int k = 0; k < count; ++k) {
                t += std::strtod(periods[std::size_t(k) % periods.size()].c_str(), nullptr);
                at.push_back(sim::Fixed::from_ratio(int(std::lround(t * 4096.0)), 4096));
            }
            out.emplace(w, std::move(at));
        }
    }
    return out;
}

std::unordered_map<std::string, sim::Fixed> build_weapon_delays(const data::Catalog& cat) {
    std::unordered_map<std::string, sim::Fixed> out;
    for (const std::string& unit : cat.ids("CUnit")) {
        const data::Catalog::Entry* ue = cat.find("CUnit", unit);
        if (!ue || ue->is_default) continue;
        for (const std::string& w : cat.array_links("CUnit", unit, "WeaponArray")) {
            if (w.empty() || out.count(w) || !cat.find("CWeapon", w)) continue;
            const std::optional<std::string> dmg = cat.weapon_damage_effect_id(w);
            if (!dmg || dmg->empty()) continue;
            double best = -1.0;
            std::vector<std::string> seen;
            std::function<void(const std::string&, int)> walk = [&](const std::string& id, int depth) {
                if (id.empty() || depth > 6 || std::find(seen.begin(), seen.end(), id) != seen.end()) return;
                seen.push_back(id);
                const std::string sub = cat.effect_subclass(id);
                if (sub == "Set") {
                    for (const std::string& c : cat.array_links("CEffect", id, "EffectArray")) walk(c, depth + 1);
                } else if (sub == "EnumArea") {
                    if (auto a = cat.effect_enum_area(id)) walk(a->child, depth + 1);
                } else if (sub == "CreatePersistent") {
                    const std::vector<std::string> per = cat.array_links("CEffect", id, "PeriodicEffectArray");
                    if (per.empty()) {
                        const double d = cat.scalar_num("CEffect", id, "ExpireDelay").value_or(0.0);
                        const std::string fin = cat.scalar("CEffect", id, "FinalEffect").value_or("");
                        const std::string exp = cat.scalar("CEffect", id, "ExpireEffect").value_or("");
                        if (d > 0.0 && (fin == *dmg || exp == *dmg) && (best < 0.0 || d < best)) best = d;
                        return;
                    }
                    for (const std::string& c : per) walk(c, depth + 1);
                }
            };
            walk(cat.weapon_effect_id(w), 0);
            if (best > 0.0) out.emplace(w, sim::Fixed::from_ratio(int(std::lround(best * 4096.0)), 4096));
        }
    }
    return out;
}

std::unordered_map<std::string, sim::EffectRef> build_weapon_side_effects(const data::Catalog& cat, sim::World& world) {
    std::unordered_map<std::string, sim::EffectRef> out;
    for (const std::string& unit : cat.ids("CUnit")) {
        const data::Catalog::Entry* ue = cat.find("CUnit", unit);
        if (!ue || ue->is_default) continue;
        for (const std::string& w : cat.array_links("CUnit", unit, "WeaponArray"))
            if (!w.empty() && !out.count(w) && cat.find("CWeapon", w)) {
                bool whole = false;
                const sim::EffectRef r = weapon_side_node(cat, world, w, nullptr, &whole);
                if (r >= 0 && whole) world.mark_whole_weapon_tree(r);
                out.emplace(w, r);
            }
    }
    for (auto it = out.begin(); it != out.end();)
        it = it->second < 0 ? out.erase(it) : std::next(it);
    return out;
}

namespace {
bool env_flag(const char* name) {
    const char* v = std::getenv(name);
    return v && *v && *v != '0';
}

struct TreeShape {
    int payload = 0;
    bool edges = false;
    int32_t single = -1;
};
void tree_shape(const AbilityBuild& b, int32_t idx, TreeShape& s, int depth) {
    if (depth > 32 || idx < 0 || idx >= int32_t(b.tree.size())) return;
    const sim::EffectNode& n = b.tree[std::size_t(idx)];
    if (n.kind == sim::EffectKind::Set) {
        for (int32_t c : n.children) tree_shape(b, c, s, depth + 1);
        return;
    }
    ++s.payload;
    s.single = idx;
    if (n.initial >= 0 || n.periodic >= 0 || n.expire >= 0 || n.final_effect >= 0 || n.impact >= 0 ||
        n.resp_handled >= 0 || !n.children.empty())
        s.edges = true;
}

bool tree_adds(const AbilityBuild& t, const AbilityBuild& flat, bool instant) {
    if (flat.def.kind == sim::EffectKind::CreatePersistent && !flat.tree.empty()) return false;
    TreeShape s;
    tree_shape(t, t.tree_root, s, 0);
    if (s.payload == 0) return false;
    if (s.payload > 1 || s.edges) return true;
    const sim::EffectNode& n = t.tree[std::size_t(s.single)];
    if (n.kind != flat.def.kind) return true;
    if (n.kind == sim::EffectKind::ApplyBehavior) {
        if (n.beh_permanent || n.beh_apply_count > 1) return true;
        if (n.beh_on_caster && !instant) return true;
    }
    return false;
}

std::uint8_t target_filter_excluded_rel(const data::Catalog& cat, const std::string& abil_id, bool& authored) {
    std::string filters;
    for (const core::XmlNode& c : cat.resolved("CAbil", abil_id))
        if (c.name == "TargetFilters")
            if (const std::string* v = c.attr("value"); v && !v->empty()) filters = *v;
    authored = !filters.empty();
    const std::size_t semi = filters.find(';');
    if (semi == std::string::npos) return 0;
    const std::string exc = "," + filters.substr(semi + 1) + ",";
    auto has = [&](const char* tok) { return exc.find(std::string(",") + tok + ",") != std::string::npos; };
    std::uint8_t m = 0;
    if (has("Self")) m |= sim::kAffilSelf;
    if (has("Player")) m |= sim::kAffilPlayer;
    if (has("Ally")) m |= sim::kAffilAlly;
    if (has("Enemy")) m |= sim::kAffilEnemy;
    if (has("Neutral")) m |= sim::kAffilNeutral;
    return m;
}
}

std::optional<AbilityBuild> make_ability_flat(const data::Catalog& cat, const std::string& abil_id) {
    bool cascade = false;
    return make_ability_cascade(cat, abil_id, cascade);
}

std::optional<AbilityBuild> make_ability_ai(const data::Catalog& cat, const std::string& abil_id) {
    return env_flag("OMC_AI_EFFECT_TREE") ? make_ability(cat, abil_id) : make_ability_flat(cat, abil_id);
}

static bool build_generic_tree(const data::Catalog& cat, const std::string& abil_id, const std::string& eff,
                               const std::optional<AbilityBuild>& flat, AbilityBuild& t) {
    t.full_tree = true;
    g_full_validators = true;
    g_full_tolerated = &t.tolerated;
    const int32_t built = build_effect(cat, eff, t);
    static const bool kPrepOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
    if (built >= 0 && !kPrepOld)
        if (const std::string prep = cat.scalar("CAbil", abil_id, "PrepEffect").value_or(""); !prep.empty()) {
            const std::size_t gaps = t.unbuilt.size();
            const int32_t pk = build_effect_rec(cat, prep, t, 0);
            if (pk >= 0 && t.unbuilt.size() == gaps) {
                sim::EffectNode both;
                both.kind = sim::EffectKind::Set;
                both.children = {pk, built};
                t.tree.push_back(std::move(both));
                t.tree_root = int32_t(t.tree.size()) - 1;
            } else {
                t.unbuilt.resize(gaps);
            }
        }
    g_full_validators = false;
    g_full_tolerated = nullptr;
    if (built < 0) return false;
    if (!t.unbuilt.empty()) return false;
    for (sim::EffectNode& fn : t.tree)
        if (std::find(t.frame_refs.begin(), t.frame_refs.end(), fn.frame_tag) != t.frame_refs.end()) fn.frame_saved = true;
    const data::Catalog::Entry* ae = cat.find("CAbil", abil_id);
    const bool instant = ae && ae->tag == "CAbilEffectInstant";
    if (flat && !tree_adds(t, *flat, instant)) return false;
    return true;
}

std::vector<std::string> effect_tree_gaps(const data::Catalog& cat, const std::string& abil_id) {
    bool cascade = false;
    const std::optional<AbilityBuild> flat = make_ability_cascade(cat, abil_id, cascade);
    const std::string eff = cat.cabil_effect_link(abil_id);
    if (!cascade || eff.empty()) return {};
    AbilityBuild t;
    build_generic_tree(cat, abil_id, eff, flat, t);
    return t.unbuilt;
}

void compile_autocast_validators(const data::Catalog& cat, const std::string& abil_id, std::vector<sim::ValidatorOp>& ops,
                                 std::vector<std::uint16_t>& roots) {
    const bool full = !OMC_ENV_ONCE("OMC_AUTOCAST_LOADED_OLD");
    g_full_validators = full;
    g_autocast_validators = full;
    for (const std::string& vid : cat.array_links("CAbil", abil_id, "AutoCastValidatorArray")) {
        const int r = compile_validator(cat, vid, ops, 0, false);
        if (r >= 0) roots.push_back(std::uint16_t(r));
    }
    g_full_validators = false;
    g_autocast_validators = false;
}

AutoCastFilter parse_autocast_filter(const data::Catalog& cat, const std::string& abil_id) {
    AutoCastFilter f;
    const std::string s = cat.scalar("CAbil", abil_id, "AutoCastFilters").value_or("");
    const std::size_t semi = s.find(';');
    const std::string req = s.substr(0, semi), exc = semi == std::string::npos ? "" : s.substr(semi + 1);
    auto each = [](const std::string& list, auto&& fn) {
        std::size_t b = 0;
        while (b < list.size()) {
            std::size_t c = list.find(',', b);
            if (c == std::string::npos) c = list.size();
            if (c > b) fn(list.substr(b, c - b));
            b = c + 1;
        }
    };
    each(req, [&](const std::string& t) {
        if (t == "Visible") f.visible = true;
        else if (t == "Ground") f.req_plane |= 1;
        else if (t == "Air") f.req_plane |= 2;
        else f.req_attr |= filter_attr_bit(t);
    });
    each(exc, [&](const std::string& t) {
        if (t == "UnderConstruction") f.exc_constructing = true;
        else if (t == "Invulnerable") f.exc_invulnerable = true;
        else if (t == "Ground") f.exc_plane |= 1;
        else if (t == "Air") f.exc_plane |= 2;
        else f.exc_attr |= filter_attr_bit(t);
    });
    return f;
}

static std::optional<AbilityBuild> make_ability_body(const data::Catalog& cat, const std::string& abil_id);

std::optional<AbilityBuild> make_ability(const data::Catalog& cat, const std::string& abil_id) {
    std::optional<AbilityBuild> b = make_ability_body(cat, abil_id);
    if (b && !std::getenv("OMC_PLACE_APPROACH_OLD"))
        if (auto pu = cat.scalar("CAbil", abil_id, "PlaceUnit"); pu && !pu->empty())
            if (auto r = cat.scalar_num("CUnit", *pu, "Radius"); r && *r > 0) b->def.place_radius = sim::Fixed::from_double(*r);
    return b;
}

static std::optional<AbilityBuild> make_ability_body(const data::Catalog& cat, const std::string& abil_id) {
    bool cascade = false;
    std::optional<AbilityBuild> flat = make_ability_cascade(cat, abil_id, cascade);
    if (!cascade || env_flag("OMC_EFFECT_TREE_OFF")) return flat;
    const std::string eff = cat.cabil_effect_link(abil_id);
    if (eff.empty()) return flat;
    AbilityBuild t;
    if (!build_generic_tree(cat, abil_id, eff, flat, t)) {
        if (flat) flat->unbuilt = std::move(t.unbuilt);
        return flat;
    }
    if (flat) {
        t.def = flat->def;
        t.spawn_unit = flat->spawn_unit;
        t.spawn_life = flat->spawn_life;
    }
    t.def.kind = t.tree[std::size_t(t.tree_root)].kind;
    if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty()) t.def.range = Fixed::parse(*r);
    t.energy_cost = cabil_energy(cat, abil_id);
    t.life_cost = cabil_life(cat, abil_id);
    t.cooldown = cabil_cooldown(cat, abil_id);
    bind_cast_times(cat, abil_id, t);
    parse_ability_filters(cat, abil_id, t);
    parse_ability_validators(cat, eff, t);
    parse_ability_autocast_validators(cat, abil_id, t);
    t.target_exc_rel = target_filter_excluded_rel(cat, abil_id, t.target_rel_authored);
    t.from_effect_tree = true;
    return t;
}

std::pair<int, int> morph_cost_delta(const data::Catalog& cat, const std::string& source_unit,
                                     const std::string& target_unit) {
    const data::UnitCost s = data::unit_cost(cat, source_unit);
    const data::UnitCost t = data::unit_cost(cat, target_unit);
    return {std::max(0, t.minerals - s.minerals), std::max(0, t.gas - s.gas)};
}

std::pair<int, int> morph_charge(const data::Catalog& cat, const std::string& source_unit, const std::string& morph_abil) {
    const auto ms = cat.morph_spec(morph_abil);
    if (!ms || ms->target.empty()) return {0, 0};
    if (const auto mc = cat.morph_ability_cost(morph_abil); mc.found) return {mc.minerals, mc.gas};
    return morph_cost_delta(cat, source_unit, ms->target);
}

static const std::string& burrowed_form_of(const data::Catalog& cat, const std::string& id) {
    static std::unordered_map<std::string, std::string> cache;
    auto it = cache.find(id);
    if (it == cache.end()) {
        std::string v = cat.burrowed_variant(id);
        if (!v.empty() && !cat.find("CUnit", v)) v.clear();
        it = cache.emplace(id, std::move(v)).first;
    }
    return it->second.empty() ? id : it->second;
}

const std::string& burrow_form_id(const data::Catalog& cat, const sim::Unit& u) {
    static const bool kOld = std::getenv("OMC_BURROW_FORM_OLD") != nullptr;
    if (kOld || !u.burrowed || u.catalog_id.empty()) return u.catalog_id;
    return burrowed_form_of(cat, u.catalog_id);
}

std::string form_unit_id(const data::Catalog& cat, const sim::Unit& u) {
    static const bool kOld = std::getenv("OMC_FORM_TYPE_OLD") != nullptr;
    if (kOld || u.catalog_id.empty()) return u.catalog_id;
    static const bool kBurrowFormOld = std::getenv("OMC_BURROW_FORM_OLD") != nullptr;
    const bool buried = u.burrow_timer.raw() > 0 ? u.burrow_to : u.burrowed;
    if (!kBurrowFormOld && buried) return burrowed_form_of(cat, u.catalog_id);
    if (kBurrowFormOld && u.burrowed) return u.catalog_id;
    if (u.flying) {
        const std::string air = cat.liftoff_target(u.catalog_id);
        if (!air.empty() && cat.find("CUnit", air)) return air;
    }
    if (u.lowered) {
        const std::string lower = cat.depot_lower_ability(u.catalog_id);
        if (!lower.empty())
            if (const auto ms = cat.morph_spec(lower); ms && !ms->target.empty() && cat.find("CUnit", ms->target))
                return ms->target;
    }
    return u.catalog_id;
}

static bool death_validator_unmodelled(const data::Catalog& cat, const std::string& vid, DeathValidatorCache& cache, int depth) {
    if (depth > 8) return true;
    if (!cache.addon_behaviors_resolved) {
        cache.addon_behaviors_resolved = true;
        for (const std::string& id : cat.ids("CUnit"))
            for (const core::XmlNode& n : cat.resolved("CUnit", id))
                if (n.name == "AddedOnArray") {
                    const std::string b = n.attr_or("BehaviorLink", "");
                    if (!b.empty()) cache.addon_behaviors.insert(b);
                }
    }
    const data::Catalog::Entry* ve = cat.find("CValidator", vid);
    if (!ve) return true;
    if (ve->tag == "CValidatorCombine") {
        for (const std::string& c : cat.array_links("CValidator", vid, "CombineArray"))
            if (death_validator_unmodelled(cat, c, cache, depth + 1)) return true;
        return false;
    }
    if (ve->tag == "CValidatorUnitCompareBehaviorCount")
        return cache.addon_behaviors.count(cat.scalar("CValidator", vid, "Behavior").value_or("")) != 0;
    return false;
}

int death_validator_passes(const data::Catalog& cat, const sim::World& w, std::uint32_t unit, const std::string& vid,
                           DeathValidatorCache& cache) {
    auto it = cache.compiled.find(vid);
    if (it == cache.compiled.end()) {
        DeathValidatorCache::Entry e;
        if (!death_validator_unmodelled(cat, vid, cache, 0)) e.root = compile_validator(cat, vid, e.ops, 0, false, true, true);
        it = cache.compiled.emplace(vid, std::move(e)).first;
    }
    if (it->second.root < 0 || unit >= w.units().size()) return -1;
    return w.validators_pass(it->second.ops, std::uint16_t(it->second.root), unit, unit) ? 1 : 0;
}

std::string death_customize(const data::Catalog& cat, const std::vector<data::ActorRule>& rules, const sim::World& w,
                            std::uint32_t unit, const std::map<std::string, int>* status,
                            const DeathCustomizeLook& look) {
    if (unit >= w.units().size()) return {};
    static const bool kFiltersOld = std::getenv("OMC_DEATH_FILTERS_OLD") != nullptr;
    static const bool kInAirOld = std::getenv("OMC_DEATH_INAIR_OLD") != nullptr;
    const sim::Unit& u = w.units()[unit];
    const std::string form = form_unit_id(cat, u);
    DeathValidatorCache local;
    DeathValidatorCache& cache = look.cache ? *look.cache : local;
    std::string custom;
    for (const data::ActorRule& r : rules) {
        if (r.event_head != "UnitDeathCustomize" || r.verb != "DeathCustomize" || r.args.empty()) continue;
        const std::size_t dot = r.event.find('.');
        if (dot != std::string::npos) {
            const std::string subject = r.event.substr(dot + 1);
            if (kFiltersOld || (subject != form && subject != u.catalog_id)) continue;
        }
        bool pass = true;
        for (std::string f : r.filters) {
            while (!f.empty() && f.front() == ' ') f.erase(f.begin());
            while (!f.empty() && f.back() == ' ') f.pop_back();
            if (f == "ValidateUnit IsHallucination") { pass = look.illusion; }
            else if (f == "ValidateUnit NoVespene") { pass = u.is_gas && u.resource_left <= 0; }
            else if (f.rfind("ModelVariation ", 0) == 0) { pass = look.variation >= 0 && std::atoi(f.c_str() + 15) == look.variation; }
            else if (f == "IsStatus InAir 1") { pass = kInAirOld ? u.flying : (status && status->count("InAir") && status->at("InAir") > 0); }
            else if (kFiltersOld) { pass = false; }
            else {
                const bool neg = !f.empty() && f[0] == '!';
                const std::string body = neg ? f.substr(1) : f;
                const std::size_t sp = body.find(' ');
                const std::string key = body.substr(0, sp);
                const std::string arg = sp == std::string::npos ? std::string() : body.substr(sp + 1);
                if (key == "ValidateUnit" && arg == "IsHallucination") {
                    pass = look.illusion != neg;
                } else if (key == "ValidateUnit") {
                    const int v = death_validator_passes(cat, w, unit, arg, cache);
                    pass = v >= 0 && (v == 1) != neg;
                } else if (key == "IsStatus" || key == "HasStatus") {
                    const std::size_t vs = arg.find(' ');
                    const std::string name = arg.substr(0, vs);
                    const int want = vs == std::string::npos ? 0 : std::atoi(arg.c_str() + vs + 1);
                    int have = 0;
                    bool known = false;
                    if (status)
                        if (const auto it = status->find(name); it != status->end()) { have = it->second; known = true; }
                    if (!known && name == "InAir" && kInAirOld) have = u.flying ? 1 : 0;
                    pass = (key == "HasStatus" ? have > 0 : have == want) != neg;
                } else if (key == "Death") {
                    pass = (arg == sim::death_name_of(u.death_code)) != neg;
                } else {
                    pass = false;
                }
            }
            if (!pass) break;
        }
        if (pass) custom = r.args.front();
    }
    return custom;
}

sim::Unit make_unit_upgraded(const data::Catalog& cat, const data::UpgradeCatalog& up,
                             const std::string& unit_id, int player,
                             const std::vector<std::string>& researched) {
    sim::Unit u = make_unit(cat, unit_id, player);
    apply_unit_upgrades(cat, up, unit_id, researched, u);
    return u;
}

int add_sensor_tower(const data::Catalog& cat, sim::SensorTowerSystem& towers, std::int32_t owner,
                     sim::Fixed x, sim::Fixed y, const std::string& unit_id) {
    const double r = cat.radar_range(unit_id);
    if (r <= 0.0) return -1;
    return towers.add(owner, x, y, sim::Fixed::from_double(r));
}

sim::EffectRef route_primary_weapon_through_executor(sim::World& world, std::uint32_t unit) {
    if (unit >= world.units().size()) return sim::kNoEffect;
    const sim::Unit& u = world.units()[unit];
    sim::EffectNode wn;
    wn.kind = sim::EffectKind::WeaponDamage;
    wn.amount = u.wpn_damage;
    wn.wpn_bonus_attr = u.wpn_bonus_attr;
    wn.wpn_bonus_amount = u.wpn_bonus_amount;
    const sim::EffectRef ref = world.add_effect(std::move(wn));
    world.unit(unit).wpn_effect = ref;
    return ref;
}

bool is_resource_drop_off(const data::Catalog& cat, const std::string& unit_id,
                          const std::string& resource) {
    if (unit_id.empty() || resource.empty()) return false;
    bool declared = false, set = false;
    for (const core::XmlNode& n : cat.resolved("CUnit", unit_id)) {
        if (n.name != "ResourceDropOff") continue;
        const std::string* idx = n.attr("index");
        if (!idx || *idx != resource) continue;
        declared = true;
        const std::string v = n.attr_or("value", "1");
        set = !(v.empty() || v == "0" || v == "false");
    }
    return declared && set;
}

std::uint32_t nearest_drop_off(const data::Catalog& cat, const sim::World& world,
                               std::uint32_t worker) {
    const std::vector<sim::Unit>& us = world.units();
    if (worker >= us.size() || !us[worker].alive) return sim::kNoTarget;
    const sim::Unit& u = us[worker];
    const std::string resource = u.gathers_gas ? "Vespene" : "Minerals";
    std::uint32_t best = sim::kNoTarget;
    Fixed bd;
    for (const sim::Unit& o : us) {
        if (!o.alive || o.id == worker) continue;
        if (o.player != u.player) continue;
        if (o.constructing) continue;
        if (o.catalog_id.empty()) continue;
        if (!is_resource_drop_off(cat, o.catalog_id, resource)) continue;
        const Fixed dx = o.x - u.x, dy = o.y - u.y;
        const Fixed d = dx * dx + dy * dy;
        if (best == sim::kNoTarget || d < bd) {
            best = o.id;
            bd = d;
        }
    }
    return best;
}

bool order_return_cargo(const data::Catalog& cat, sim::World& world, std::uint32_t worker) {
    const std::vector<sim::Unit>& us = world.units();
    if (worker >= us.size()) return false;
    const sim::Unit& u = us[worker];
    if (!u.alive || !u.is_worker) return false;
    if (u.carrying <= 0) return false;
    const std::uint32_t hall = nearest_drop_off(cat, world, worker);
    if (hall == sim::kNoTarget) return false;
    world.unit(worker).home_depot = hall;
    world.issue(worker, sim::Order{sim::OrderType::Gather, Fixed(), Fixed(), sim::kNoTarget});
    return true;
}

}
