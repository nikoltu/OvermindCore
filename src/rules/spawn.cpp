#include "omc/core/env_once.hpp"
#include <cmath>
#include "omc/rules/spawn.hpp"
#include "omc/rules/weapon_switch.hpp"

#include <cstdlib>

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <map>
#include <memory>
#include <vector>

#include "omc/rules/ability.hpp"
#include "omc/rules/custom_resource.hpp"
#include "omc/data/abil_charge.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/requirements.hpp"
#include "omc/data/economy.hpp"
#include "omc/sim/creep.hpp"
#include "omc/sim/fixed_math.hpp"
#include "omc/sim/weapon.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

static constexpr int kHallCreepCellInterval_x64 = 362;

int compile_unit_validator(const data::Catalog& cat, const std::string& vid, std::vector<sim::ValidatorOp>& ops);

using sim::Fixed;

static Fixed field(const data::Catalog& cat, const char* fam, const std::string& id,
                   const char* name, Fixed fallback = Fixed()) {
    auto s = cat.scalar(fam, id, name);
    return (s && !s->empty()) ? Fixed::parse(*s) : fallback;
}

static Fixed field_or_class_default(const data::Catalog& cat, const char* fam, const std::string& id, const char* name,
                                    Fixed fallback = Fixed()) {
    if (auto s = cat.scalar(fam, id, name); s && !s->empty()) return Fixed::parse(*s);
    if (const data::Catalog::Entry* e = cat.find(fam, id))
        if (auto d = cat.tag_default_scalar(e->tag, name); d && !d->empty()) return Fixed::parse(*d);
    return fallback;
}

static std::vector<data::Catalog::MissileMover> weapon_movers(const data::Catalog& cat, const std::string& w) {
    auto movers = cat.effect_missile_movers(cat.weapon_effect_id(w));
    static const bool kSwitchMoversOld = std::getenv("OMC_MISSILE_SWITCH_MOVERS_OLD") != nullptr;
    if (movers.empty() && !kSwitchMoversOld) {
        const std::string via = cat.weapon_missile_effect(w);
        if (!via.empty()) movers = cat.effect_missile_movers(via);
    }
    return movers;
}

static bool truthy(const std::string& v) {
    return !v.empty() && v != "0" && v != "false";
}

static uint32_t attribute_bit(const std::string& name) {
    using namespace sim;
    if (name == "Light") return kAttrLight;
    if (name == "Armored") return kAttrArmored;
    if (name == "Biological") return kAttrBiological;
    if (name == "Mechanical") return kAttrMechanical;
    if (name == "Massive") return kAttrMassive;
    if (name == "Psionic") return kAttrPsionic;
    if (name == "Structure") return kAttrStructure;
    return app::rare_attr_bit(name);
}

static double fold_attribute_bonus(const data::UpgradeCatalog& up,
                                   const std::vector<std::string>& researched,
                                   const std::string& effect, const std::string& attribute,
                                   double base) {
    double v = base;
    for (const std::string& upg : researched) {
        if (!up.contains(upg)) continue;
        for (const data::UpgradeEffect& e : up.resolve(upg))
            if (e.catalog == "Effect" && e.entry == effect && e.field == "AttributeBonus" &&
                e.field_index == attribute)
                v = e.apply(v);
    }
    return v;
}

void weapon_attribute_bonus(const data::Catalog& cat, const std::string& weapon_id, uint32_t& bits,
                            Fixed& amount, const data::UpgradeCatalog* up,
                            const std::vector<std::string>* researched) {
    bits = 0;
    amount = Fixed();
    const auto eff = cat.weapon_damage_effect_id(weapon_id);
    double best = 0.0;
    for (const auto& [name, val] : cat.weapon_attribute_bonus(weapon_id)) {
        const uint32_t b = attribute_bit(name);
        if (b == 0) continue;
        double v = double(val);
        if (up && researched && eff) v = fold_attribute_bonus(*up, *researched, *eff, name, v);
        if (v <= best) continue;
        best = v;
        bits = b;
        amount = Fixed::from_double(v);
    }
}

void fold_live_attribute_bonus(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& weapon_id,
                               const std::vector<std::string>& researched, uint32_t& bits, Fixed& amount) {
    static const bool kOld = std::getenv("OMC_LIVE_BONUS_UPGRADE_OLD") != nullptr;
    if (kOld) return weapon_attribute_bonus(cat, weapon_id, bits, amount, &up, &researched);
    const auto eff = cat.weapon_damage_effect_id(weapon_id);
    uint32_t best_bits = 0;
    double best = 0.0;
    for (const auto& [name, val] : cat.weapon_attribute_bonus(weapon_id)) {
        const uint32_t b = attribute_bit(name);
        if (b == 0) continue;
        double v = b == bits ? amount.to_double() : double(val);
        if (eff) v = fold_attribute_bonus(up, researched, *eff, name, v);
        if (v <= best) continue;
        best = v;
        best_bits = b;
    }
    bits = best_bits;
    amount = Fixed::from_double(best);
}

static bool has_token(const std::string& list, const char* tok) {
    size_t start = 0;
    while (start <= list.size()) {
        size_t comma = list.find(',', start);
        size_t end = comma == std::string::npos ? list.size() : comma;
        if (list.compare(start, end - start, tok) == 0) return true;
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return false;
}

static uint32_t parse_target_filter(const std::string& filters) {
    const size_t semi = filters.find(';');
    const std::string required = filters.substr(0, semi);
    const std::string excluded = semi == std::string::npos ? std::string() : filters.substr(semi + 1);

    uint32_t bits = 3;
    const bool req_ground = has_token(required, "Ground");
    const bool req_air = has_token(required, "Air");
    if (req_ground && !req_air) bits = 1;
    else if (req_air && !req_ground) bits = 2;
    if (has_token(excluded, "Ground")) bits &= ~1u;
    if (has_token(excluded, "Air")) bits &= ~2u;
    return bits == 0 ? 3u : bits;
}

static bool parse_acquire_no_structure(const std::string& filters) {
    const size_t semi = filters.find(';');
    if (semi == std::string::npos) return false;
    return has_token(filters.substr(semi + 1), "Structure");
}

static void read_attributes(const data::Catalog& cat, const std::string& unit_id,
                            sim::Unit& u) {
    for (const core::XmlNode& n : cat.resolved("CUnit", unit_id)) {
        if (n.name != "Attributes") continue;
        const std::string* idx = n.attr("index");
        if (!idx) continue;
        const std::string val = n.attr_or("value", "1");
        const bool set = truthy(val);
        if (*idx == "Heroic") u.heroic = set;
        if (set) u.attributes |= attribute_bit(*idx);
        else u.attributes &= ~attribute_bit(*idx);
    }
}

static bool read_flying(const data::Catalog& cat, const std::string& unit_id) {
    bool air = false, ground = false;
    for (const core::XmlNode& n : cat.resolved("CUnit", unit_id)) {
        if (n.name != "PlaneArray") continue;
        const std::string* idx = n.attr("index");
        if (!idx) continue;
        const bool on = truthy(n.attr_or("value", "1"));
        if (*idx == "Air") air = on;
        else if (*idx == "Ground") ground = on;
    }
    return air && !ground;
}

static uint32_t collide_bit(const std::string& name) {
    using namespace sim;
    if (name == "Ground") return kCollideGround;
    if (name == "Small") return kCollideSmall;
    if (name == "Flying") return kCollideFlying;
    if (name == "FlyingEscorts") return kCollideFlyingEscorts;
    if (name == "Structure") return kCollideStructure;
    if (name == "ForceField") return kCollideForceField;
    if (name == "Locust") return kCollideLocust;
    if (name == "Larva") return kCollideLarva;
    if (name == "Colossus") return kCollideColossus;
    if (name == "Burrow") return kCollideBurrow;
    if (name == "RoachBurrow") return kCollideRoachBurrow;
    if (name == "Phased") return kCollidePhased;
    if (name == "CreepTumor") return kCollideCreepTumor;
    if (name == "DisruptorPhased") return kCollideDisruptorPhased;
    if (name == "LocustForceField") return kCollideLocustForceField;
    return 0;
}

static uint32_t read_collide(const data::Catalog& cat, const std::string& unit_id) {
    std::map<std::string, bool> final_val;
    for (const core::XmlNode& n : cat.resolved("CUnit", unit_id)) {
        if (n.name != "Collide") continue;
        const std::string* idx = n.attr("index");
        if (!idx) continue;
        final_val[*idx] = truthy(n.attr_or("value", "1"));
    }
    uint32_t flags = 0;
    for (const auto& [name, set] : final_val)
        if (set) flags |= collide_bit(name);
    return flags;
}

void order_splash_rings(std::vector<std::pair<double, double>>& rings) {
    static const bool kOld = std::getenv("OMC_SORT_TIEBREAK_OLD") != nullptr;
    if (kOld) {
        std::sort(rings.begin(), rings.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        return;
    }
    std::sort(rings.begin(), rings.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first < b.first;
        return a.second < b.second;
    });
}

static sim::Unit::WeaponArea read_weapon_area(const data::Catalog& cat, const std::string& w) {
    sim::Unit::WeaponArea out;
    auto lsplash = cat.effect_persistent(cat.weapon_effect_id(w));
    auto arcs = cat.weapon_arc_splash(w);
    if (lsplash && lsplash->line_count >= 2 && lsplash->radius > 0) {
        out.splash_same_cliff = cat.weapon_splash_filters(w).same_cliff && !std::getenv("OMC_CLIFF_COMPARE_OLD");
        out.splash_line_count = lsplash->line_count;
        out.splash_line_radius = Fixed::from_double(lsplash->radius);
        out.splash_line_from_source = lsplash->line_from_source;
        if (lsplash->line_from_source) {
            const double a = std::fabs(lsplash->line_first), b = std::fabs(lsplash->line_last);
            out.splash_line_first = Fixed::from_double(std::min(a, b));
            out.splash_line_step = Fixed::from_double(std::fabs(lsplash->line_step));
        } else {
            out.splash_line_first = Fixed::from_double(lsplash->line_first);
            out.splash_line_step = Fixed::from_double(lsplash->line_step);
        }
    } else if (!arcs.empty()) {
        constexpr double kPi = 3.14159265358979323846;
        data::Catalog::ArcSplash src[2] = {};
        int band = 0;
        for (const data::Catalog::ArcSplash& a : arcs) {
            if (band >= 2) break;
            bool dup = false;
            for (int b = 0; b < band; ++b)
                if (src[b].arc_deg == a.arc_deg && src[b].radius == a.radius && src[b].frac == a.frac)
                    dup = true;
            if (dup) continue;
            src[band] = a;
            out.arc_radius[band] = Fixed::from_double(a.radius);
            out.arc_cos[band] = sim::fixed_math_old()
                                    ? Fixed::from_double(std::cos(a.arc_deg * 0.5 * kPi / 180.0))
                                    : sim::cos_degrees(Fixed::from_double(a.arc_deg * 0.5));
            out.arc_frac[band] = Fixed::from_double(a.frac);
            ++band;
        }
        if (std::getenv("OMC_CLEAVE_BANDS_OLD") == nullptr) {
            const data::Catalog::SplashFilters sf = cat.weapon_splash_filters(w);
            out.splash_affiliation = sf.affiliation;
            out.splash_planes = sf.planes;
            out.splash_excludes_structure = sf.excludes_structure;
            out.splash_same_cliff = sf.same_cliff && !std::getenv("OMC_CLIFF_COMPARE_OLD");
        }
    } else if (auto rings = cat.weapon_splash(w); rings.size() >= 1) {
        const data::Catalog::SplashFilters sf = cat.weapon_splash_filters(w);
        out.splash_affiliation = sf.affiliation;
        out.splash_planes = sf.planes;
        out.splash_excludes_structure = sf.excludes_structure;
        out.splash_offset_by_radius = sf.offset_by_radius;
        out.splash_same_cliff = sf.same_cliff && !std::getenv("OMC_CLIFF_COMPARE_OLD");
        order_splash_rings(rings);
        const auto& lo = rings.front();
        const auto& hi = rings.back();
        const auto& mid = rings[rings.size() / 2];
        out.splash_inner = Fixed::from_double(lo.first);
        out.splash_outer = Fixed::from_double(hi.first);
        out.splash_mid = Fixed::from_double(mid.first);
        out.splash_inner_frac = Fixed::from_double(lo.second);
        out.splash_mid_frac = Fixed::from_double(mid.second);
        out.splash_outer_frac = Fixed::from_double(hi.second);
    }
    if (auto thr = cat.weapon_radius_split_no_splash(w)) out.no_splash_radius = Fixed::from_double(*thr);
    if (auto bs = cat.weapon_bounce(w); bs && !bs->amounts.empty()) {
        const int nb = std::min<int>(int(bs->amounts.size()), sim::Unit::kMaxBounce);
        out.bounce_count = nb;
        out.bounce_range = Fixed::from_double(bs->range);
        for (int k = 0; k < nb; ++k) out.bounce_amount[k] = Fixed::from_double(bs->amounts[k]);
    }
    return out;
}

bool stowed_area_old() { return OMC_ENV_ONCE("OMC_STOWED_AREA_OLD") != nullptr; }

void widen_weapon_area(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& weapon,
                       const std::vector<std::string>& held, sim::Unit::WeaponArea& area) {
    if (OMC_ENV_ONCE("OMC_WEAPON_RADIUS_OLD")) return;
    const auto radius = [](const data::UpgradeEffect& e) {
        const std::string& r = e.reference;
        return e.catalog == "Effect" && r.find(",AreaArray[") != std::string::npos && r.size() > 8 && r.compare(r.size() - 8, 8, "].Radius") == 0;
    };
    std::string key;
    for (const std::string& id : held) {
        if (!up.contains(id)) continue;
        const std::vector<data::UpgradeEffect>& all = up.resolve(id);
        if (std::any_of(all.begin(), all.end(), radius)) key += id + '\x1f';
    }
    if (key.empty()) return;
    std::shared_ptr<const data::Catalog>& slot = up.layer(cat, "radius\x1e" + key);
    if (!slot) {
        std::shared_ptr<data::Catalog> layer = data::Catalog::layer_over(cat);
        for (const std::string& id : held) {
            if (!up.contains(id)) continue;
            for (const data::UpgradeEffect& e : up.resolve(id)) {
                if (!radius(e)) continue;
                const std::string path = e.reference.substr(e.reference.find(",AreaArray[") + 1);
                char text[48];
                std::snprintf(text, sizeof text, "%.9g", e.apply(std::strtod(layer->value_at("CEffect", e.entry, path).c_str(), nullptr)));
                layer->write_over("CEffect", e.entry, path, text);
            }
        }
        slot = std::move(layer);
    }
    const sim::Unit::WeaponArea now = read_weapon_area(*slot, weapon);
    area.splash_inner = now.splash_inner;
    area.splash_mid = now.splash_mid;
    area.splash_outer = now.splash_outer;
    area.splash_line_radius = now.splash_line_radius;
    std::copy(std::begin(now.arc_radius), std::end(now.arc_radius), std::begin(area.arc_radius));
}

static bool hides(const data::Catalog& cat, const std::string& behavior) {
    for (const core::XmlNode& n : cat.resolved("CBehavior", behavior)) {
        if (n.name != "Modification") continue;
        for (const core::XmlNode& c : n.children)
            if (c.name == "StateFlags" && c.attr_or("index", "") == "Cloak" && c.attr_or("value", "1") != "0") return true;
    }
    return false;
}

static void set_body(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    u.hp = field_or_class_default(cat, "CUnit", unit_id, "LifeMax");
    u.hp_max = u.hp;
    u.shields_max = field(cat, "CUnit", unit_id, "ShieldsMax");
    u.shields = u.shields_max;
    if (u.shields_max.raw() > 0) {
        const auto sr = cat.shield_regen(unit_id);
        u.shield_regen_rate = Fixed::from_double(sr.rate);
        u.shield_regen_delay = Fixed::from_double(sr.delay);
    }
    for (const std::string& abil : cat.array_links("CUnit", unit_id, "AbilArray")) {
        if (abil.empty()) continue;
        if (auto d = cat.cloak_drain(abil)) { u.cloak_drain = Fixed::from_double(*d); break; }
    }
    if (u.cloak_drain.raw() == 0 && !OMC_ENV_ONCE("OMC_CLOAK_OWN_NAME_OLD"))
        for (const std::string& abil : cat.array_links("CUnit", unit_id, "AbilArray")) {
            const data::Catalog::Entry* e = abil.empty() ? nullptr : cat.find("CAbil", abil);
            if (!e || e->tag != "CAbilBehavior") continue;
            for (const std::string& b : cat.array_links("CAbil", abil, "BehaviorArray"))
                if (const auto d = hides(cat, b) ? cat.cloak_drain(b) : std::nullopt) u.cloak_drain = Fixed::from_double(*d);
        }
    u.commandable = cat.unit_commandable(unit_id);
    {
        std::string rally = cat.unit_rally_ability(unit_id);
        if (rally.empty()) rally = cat.unit_rally_ability(cat.liftoff_target(unit_id));
        if (!rally.empty()) u.rally_abil_tag = behavior_id_hash(rally);
    }
    u.train_morphs_self = cat.train_morph_unit(unit_id).has_value();
    u.fog_visibility = std::uint8_t(cat.unit_fog_visibility(unit_id));
    for (const std::string& abil : cat.array_links("CUnit", unit_id, "AbilArray")) {
        const data::Catalog::Entry* e = abil.empty() ? nullptr : cat.find("CAbil", abil);
        if (e && e->tag == "CAbilHarvest") {
            u.is_worker = true;
            if (auto ar = cat.scalar_num("CAbil", abil, "AcquireRadius"))
                u.acquire_radius = Fixed::from_double(*ar);
            else if (auto d = cat.tag_default_scalar(e->tag, "AcquireRadius"))
                u.acquire_radius = Fixed::from_double(std::strtod(d->c_str(), nullptr));
            break;
        }
    }
    if (const double dr = cat.detector_range(unit_id); dr > 0) {
        u.detector = true;
        u.detect_range = Fixed::from_double(dr);
    }
    u.armor = field(cat, "CUnit", unit_id, "LifeArmor");
    u.speed = field(cat, "CUnit", unit_id, "Speed");
    u.accel = field(cat, "CUnit", unit_id, "Acceleration");
    {
        static const bool kDecelOld = std::getenv("OMC_DECEL_FIRST_OLD") != nullptr;
        Fixed base = u.accel;
        if (!kDecelOld)
            if (const std::string* a = cat.first_own_value("CUnit", unit_id, "Acceleration"); a && !a->empty())
                base = Fixed::parse(*a);
        u.decel = field(cat, "CUnit", unit_id, "Deceleration", base);
    }
    u.lateral_accel = field(cat, "CUnit", unit_id, "LateralAcceleration");
    u.radius = field(cat, "CUnit", unit_id, "Radius", Fixed::from_ratio(1, 2));
    u.radius = Fixed::from_double(cat.unit_body_radius(unit_id, u.radius.to_double()));
    u.cargo_size = int(field(cat, "CUnit", unit_id, "CargoSize").round());
    u.cargo_space = cat.transport_capacity(unit_id);
    if (!OMC_ENV_ONCE("OMC_CARGO_COUNT_OLD")) u.cargo_count = cat.transport_capacity(unit_id, "MaxCargoCount");
    u.hall_trained = cat.trained_by_spawner(unit_id);
    if (const double dr = cat.death_off_creep_radius(unit_id); dr >= 0) u.death_off_creep = Fixed::from_double(dr);
    if (const auto oc = cat.off_creep_decay(unit_id); oc.period > 0) {
        u.offcreep_period = u.offcreep_timer = Fixed::from_double(oc.period);
        u.offcreep_amount = Fixed::from_double(oc.amount);
    }
}

static void set_building(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    for (const std::string& ab : cat.array_links("CUnit", unit_id, "AbilArray")) {
        const data::Catalog::Entry* ae = ab.empty() ? nullptr : cat.find("CAbil", ab);
        if (!ae || ae->tag != "CAbilBuild") continue;
        for (const data::SlotCharge& sc : data::ability_charges(cat, ab)) {
            if (sc.charge.count_max <= 0) continue;
            const data::CooldownSpec cd = data::ability_cooldown(cat, ab, sc.index);
            u.build_charges = int32_t(sc.charge.count_start > 0 ? sc.charge.count_start : sc.charge.count_max);
            u.build_cd = Fixed::from_double(cd.time_start);
            u.build_cd_use = Fixed::from_double(cd.time_use);
            u.build_range = field(cat, "CAbil", ab, "Range");
            break;
        }
        if (u.build_charges >= 0) break;
    }
    for (const std::string& ab : cat.array_links("CUnit", unit_id, "AbilArray")) {
        const data::Catalog::Entry* ae = ab.empty() ? nullptr : cat.find("CAbil", ab);
        if (!ae || ae->tag != "CAbilBuild") continue;
        const Fixed fmax = field_or_class_default(cat, "CAbil", ab, "FidgetDelayMax");
        if (fmax.raw() <= 0) continue;
        u.fidget_min = field_or_class_default(cat, "CAbil", ab, "FidgetDelayMin");
        u.fidget_max = fmax;
        break;
    }
}

static void set_charge_order(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    for (const std::string& ab : cat.array_links("CUnit", unit_id, "AbilArray")) {
        const data::Catalog::Entry* ae = ab.empty() ? nullptr : cat.find("CAbil", ab);
        if (!ae || ae->tag != "CAbilAugment") continue;
        std::string eff;
        if (auto s = cat.scalar("CAbil", ab, "Effect"); s && !s->empty()) eff = *s;
        else if (auto d = cat.tag_default_scalar("CAbilAugment", "Effect"); d && !d->empty()) eff = *d;
        for (size_t p; (p = eff.find("##id##")) != std::string::npos;) eff.replace(p, 6, ab);
        const auto beh = cat.effect_apply_behavior(eff);
        const auto bb = beh ? cat.behavior_buff(*beh) : std::nullopt;
        if (!bb) continue;
        u.charge_augment = true;
        u.charge_duration = Fixed::from_double(bb->duration);
        u.charge_speed_mult = Fixed::from_double(bb->move_speed_mult);
        for (const std::string& val : cat.array_links("CEffect", eff, "ValidatorArray")) {
            const data::Catalog::Entry* ve = cat.find("CValidator", val);
            if (!ve) continue;
            if (ve->tag == "CValidatorLocationCompareRange") u.charge_range = field(cat, "CValidator", val, "Range");
            else if (ve->tag == "CValidatorUnitCompareOrderTargetRange") u.charge_min = field(cat, "CValidator", val, "Value");
        }
        for (const core::XmlNode& n : cat.resolved("CAbil", ab)) {
            if (n.name != "Cost") continue;
            for (const core::XmlNode& cd : n.children)
                if (cd.name == "Cooldown")
                    if (const std::string* tu = cd.attr("TimeUse"); tu && !tu->empty()) u.charge_cd = Fixed::parse(*tu);
        }
        for (const core::XmlNode& n : cat.resolved("CAbil", ab)) {
            if (n.name != "CmdButtonArray" || n.attr_or("index", "") != "Execute") continue;
            const std::string* req = n.attr("Requirements");
            if (!req || req->empty()) continue;
            const data::RequirementNodeRef node = data::requirement_node(cat, *req, "Use");
            if (!node.has_node || node.link.empty()) continue;
            for (const core::XmlNode& c : cat.resolved("CRequirement", node.link))
                if (c.name == "Count")
                    if (const std::string* link = c.attr("Link"); link && !link->empty()) u.charge_requirement = *link;
        }
        break;
    }
}

static void set_carrying(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    u.load_range = Fixed::from_double(cat.transport_load_range(unit_id));
    for (const auto& [x, y] : cat.unit_board_ring(unit_id)) u.board_ring.emplace_back(Fixed::from_double(x), Fixed::from_double(y));
    u.build_verb = worker_build_verb(cat, unit_id);
    {
        const data::Catalog::PeonBuildMode pm = cat.worker_build_mode(unit_id);
        u.build_range_to_centre = pm.found && !pm.range_includes_building;
    }
    if (auto ox = cat.scalar("CUnit", unit_id, "AddOnOffsetX"); ox && !ox->empty()) u.addon_slot_host = true;
    static const bool kAddonOffsetOld = std::getenv("OMC_ADDON_OFFSET_OLD") != nullptr;
    if (!kAddonOffsetOld)
        for (const data::Catalog::BuildProduct& bp : cat.unit_build_products(unit_id)) {
            if (!bp.instant_placement) continue;
            const auto ox = cat.scalar("CUnit", bp.unit, "AddOnOffsetX");
            const auto oy = cat.scalar("CUnit", bp.unit, "AddOnOffsetY");
            if (!ox || ox->empty() || !oy || oy->empty()) continue;
            u.addon_dx = Fixed::from_double(std::atof(ox->c_str()));
            u.addon_dy = Fixed::from_double(std::atof(oy->c_str()));
            break;
        }
    u.unload_period = Fixed::from_double(cat.transport_field(unit_id, "UnloadPeriod"));
    u.unload_initial_delay = Fixed::from_double(cat.transport_field(unit_id, "InitialUnloadDelay"));
    u.max_cargo_size = int32_t(cat.transport_field(unit_id, "MaxCargoSize"));
    u.player_hold = cat.transport_player_hold(unit_id);
    static const bool kCargoLivesOld = std::getenv("OMC_CARGO_DEATH_OLD") != nullptr;
    u.cargo_death = !kCargoLivesOld && u.cargo_space > 0 && cat.transport_flag(unit_id, "CargoDeath");
    if (u.cargo_space > 0 && !OMC_ENV_ONCE("OMC_ATTACK_RELAY_OLD"))
        for (const std::string& ab : cat.array_links("CUnit", unit_id, "AbilArray")) {
            const auto to = ab.empty() ? std::nullopt : cat.ability_redirect_target(ab);
            if (to && (*to == "attack" || *to == "Attack")) u.attack_relay = true;
        }

}

static void set_senses_and_cost(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    u.sight = field(cat, "CUnit", unit_id, "Sight");
    u.vision_height = field(cat, "CUnit", unit_id, "VisionHeight");
    u.fly_height = field(cat, "CUnit", unit_id, "Height");
    u.death_reveal_radius = field(cat, "CUnit", unit_id, "DeathRevealRadius", Fixed::from_int(2));
    static const bool kKillXpOld = std::getenv("OMC_KILL_XP_OLD") != nullptr;
    if (!kKillXpOld) u.kill_xp = std::max<int64_t>(0, field(cat, "CUnit", unit_id, "KillXP").round());
    u.minimap_radius = field_or_class_default(cat, "CUnit", unit_id, "MinimapRadius", Fixed::from_double(0.5));
    u.target_priority = int(field(cat, "CUnit", unit_id, "AttackTargetPriority", Fixed()).round());
    u.life_regen = field(cat, "CUnit", unit_id, "LifeRegenRate");
    u.life_regen_delay = field(cat, "CUnit", unit_id, "LifeRegenDelay");
    u.dual_rally = cat.unit_has_worker_rally(unit_id);
    static const bool kRallyNameOld = std::getenv("OMC_RALLY_EXEMPT_NAME_OLD") != nullptr;
    u.rally_exempt = kRallyNameOld ? unit_id == "Queen" : cat.unit_rally_exempt(unit_id);
    for (const std::string& ab : cat.array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        if (auto ms = cat.morph_spec(ab); ms && !ms->target.empty()) {
            const Fixed r = field(cat, "CUnit", ms->target, "LifeRegenRate");
            if (r > u.life_regen && r > u.burrow_regen) u.burrow_regen = r;
        }
    }
    u.energy_max = field(cat, "CUnit", unit_id, "EnergyMax");
    if (u.energy_max.raw() > 0) {
        u.energy = field(cat, "CUnit", unit_id, "EnergyStart");
        u.energy_regen = field_or_class_default(cat, "CUnit", unit_id, "EnergyRegenRate", Fixed::from_ratio(5625, 10000));
    }

    u.supply_provides = data::supply_provided(cat, unit_id);
    u.supply_uses = data::unit_cost(cat, unit_id).supply;
    u.repair_time = Fixed::from_double(cat.repair_time(unit_id).value_or(0.0));
    u.cost_minerals = data::unit_cost(cat, unit_id).minerals;
    u.cost_gas = data::unit_cost(cat, unit_id).gas;

    u.build_progress = Fixed::from_int(1);
}

struct WeaponBasics {
    Fixed damage, period, range, min_range;
    uint32_t filter;
};

static WeaponBasics weapon_basics(const data::Catalog& cat, const std::string& unit_id, const std::string& w, int amount) {
    const Fixed damage = Fixed::from_int(amount);
    const Fixed period = field(cat, "CWeapon", w, "Period", Fixed::from_double(0.8332));
    const Fixed range = field(cat, "CWeapon", w, "Range", Fixed::from_int(5));
    static const bool keep_dead_zone = [] { const char* e = std::getenv("OMC_QUEEN_DEAD_ZONE"); return e && e[0] == '1'; }();
    const Fixed min_range = (!keep_dead_zone && cat.hidden_sibling_covers_min_range(unit_id, w))
                                ? Fixed()
                                : field(cat, "CWeapon", w, "MinimumRange");
    uint32_t filter = 3;
    if (auto tf = cat.scalar("CWeapon", w, "TargetFilters"); tf && !tf->empty())
        filter = parse_target_filter(*tf);
    if (app::weapon_reaches_shielded(cat, w)) filter |= sim::kFilterShielded;
    return {damage, period, range, min_range, filter};
}

static void set_first_weapon(const data::Catalog& cat, const std::string& w, const WeaponBasics& b, sim::Unit& u) {
    const auto& [damage, period, range, min_range, filter] = b;
    u.wpn_id = w;
    {
        const auto dmg_id = cat.weapon_damage_effect_id(w);
        const auto kd = cat.scalar("CEffect", dmg_id ? *dmg_id : cat.weapon_effect_id(w), "Kind");
        const std::string ks = kd ? *kd : std::string();
        const std::uint8_t kb = ks == "Melee" ? sim::kDamageKindMelee : ks == "Splash" ? sim::kDamageKindSplash : ks == "Spell" ? sim::kDamageKindSpell : sim::kDamageKindRanged;
        u.wpn_kind = kb;
        u.wpn_death = sim::death_code_of(cat.scalar("CEffect", dmg_id ? *dmg_id : cat.weapon_effect_id(w), "Death").value_or(""));
    }
    u.wpn_damage = damage;
    for (const core::XmlNode& opt : cat.resolved("CWeapon", w))
        if (opt.name == "Options" && opt.attr_or("index", "") == "Melee") u.wpn_melee = opt.attr_or("value", "1") != "0";
    u.wpn_tag = app::behavior_id_hash(w);
    u.wpn_period = period;
    u.wpn_range = range;
    u.wpn_min_range = min_range;
    u.wpn_target_filter = filter;
    if (auto tf = cat.scalar("CWeapon", w, "TargetFilters"); tf && !tf->empty())
        u.wpn_target_no_structure = parse_acquire_no_structure(*tf);
    weapon_attribute_bonus(cat, w, u.wpn_bonus_attr, u.wpn_bonus_amount);
    u.wpn_damage_point = field(cat, "CWeapon", w, "DamagePoint", Fixed::from_double(0.1670));
    u.wpn_backswing = field(cat, "CWeapon", w, "Backswing", Fixed::from_double(0.5));
    u.wpn_fire_arc = Fixed::from_double(cat.weapon_fire_arc_deg(w));
    u.wpn_range_slop = Fixed::from_double(cat.weapon_range_slop(w));
    if (auto ap = cat.scalar("CWeapon", w, "AcquirePrioritization"); ap && !ap->empty()) {
        if (*ap == "ByAngle") u.acquire_sort = sim::kAcquireSortByAngle;
        else if (*ap == "ByDistanceFromTarget") u.acquire_sort = sim::kAcquireSortByDistanceFromTarget;
    }
    u.wpn_teleport_reset = field(cat, "CWeapon", w, "TeleportResetRange", Fixed::from_int(500));
    const auto rd = cat.weapon_random_delay(w);
    u.wpn_random_delay_min = Fixed::from_double(rd.first);
    u.wpn_random_delay_max = Fixed::from_double(rd.second);
    u.wpn_armor_reduction = Fixed::from_double(cat.weapon_armor_reduction(w));
    u.wpn_hits = cat.weapon_hit_count(w).value_or(1);
    if (auto ps = cat.missile_speed(w)) u.wpn_projectile_speed = Fixed::from_double(*ps);
    {
        const auto movers = weapon_movers(cat, w);
        u.wpn_mover_count = std::uint8_t(std::min<std::size_t>(movers.size(), 2));
        for (std::size_t k = 0; k < u.wpn_mover_count; ++k)
            u.wpn_movers[k] = {sim::Fixed::from_double(movers[k].range_lte), sim::Fixed::from_double(movers[k].phased ? movers[k].g_speed : movers[k].speed),
                             sim::Fixed::from_double(movers[k].phased ? movers[k].g_accel : movers[k].accel), sim::Fixed::from_double(movers[k].phased ? movers[k].g_max : movers[k].max_speed),
                             sim::Fixed::from_double(movers[k].pre_time)};
    }
    if (auto am = cat.scalar("CWeapon", w, "AllowedMovement"); am && (*am == "Moving" || *am == "Slowing")) {
        u.fire_slowing = *am == "Slowing";
        u.fire_while_moving = !u.fire_slowing;
    }
    const Fixed scan = field(cat, "CWeapon", w, "MinScanRange");
    const Fixed sight_scan = u.sight - Fixed::from_double(3.5);
    u.acquire_range = scan.raw() > 0 ? scan : (sight_scan.raw() > 0 ? sight_scan : range);
    static const bool kAcqRangeOld = std::getenv("OMC_ACQUIRE_WEAPON_RANGE_OLD") != nullptr;
    if (!kAcqRangeOld && range > u.acquire_range) u.acquire_range = range;
    static const bool kScanPadOld = std::getenv("OMC_SCAN_RANGE_PAD_OLD") != nullptr;
    if (!kScanPadOld && scan.raw() > 0 && range + Fixed::from_ratio(1, 2) > u.acquire_range)
        u.acquire_range = range + Fixed::from_ratio(1, 2);
    if (auto af = cat.scalar("CWeapon", w, "AcquireFilters"); af && !af->empty())
        u.wpn_acquire_no_structure = parse_acquire_no_structure(*af);
    u.set_first_area(read_weapon_area(cat, w));
}

static void set_second_weapon(const data::Catalog& cat, const std::string& unit_id, const std::string& w, const WeaponBasics& b, sim::Unit& u) {
    const auto& [damage, period, range, min_range, filter] = b;
    u.wpn2_area = read_weapon_area(cat, w);
    u.wpn2_id = w;
    {
        const auto dmg_id = cat.weapon_damage_effect_id(w);
        const auto kd = cat.scalar("CEffect", dmg_id ? *dmg_id : cat.weapon_effect_id(w), "Kind");
        const std::string ks = kd ? *kd : std::string();
        const std::uint8_t kb = ks == "Melee" ? sim::kDamageKindMelee : ks == "Splash" ? sim::kDamageKindSplash : ks == "Spell" ? sim::kDamageKindSpell : sim::kDamageKindRanged;
        u.wpn2_kind = kb;
        u.wpn2_death = sim::death_code_of(cat.scalar("CEffect", dmg_id ? *dmg_id : cat.weapon_effect_id(w), "Death").value_or(""));
    }
    u.wpn2_damage = damage;
    for (const core::XmlNode& opt : cat.resolved("CWeapon", w))
        if (opt.name == "Options" && opt.attr_or("index", "") == "Melee") u.wpn2_melee = opt.attr_or("value", "1") != "0";
    u.wpn2_tag = app::behavior_id_hash(w);
    u.wpn2_period = period;
    u.wpn2_range = range;
    u.wpn2_min_range = min_range;
    static const bool close_missile = [] { const char* e = std::getenv("OMC_QUEEN_CLOSE_MISSILE"); return e && e[0] == '1'; }();
    if (!close_missile && min_range.raw() == 0 && cat.hidden_sibling_covers_min_range(unit_id, w))
        u.wpn2_close_range = field(cat, "CWeapon", w, "MinimumRange");
    u.wpn2_target_filter = filter;
    if (auto tf = cat.scalar("CWeapon", w, "TargetFilters"); tf && !tf->empty())
        u.wpn2_target_no_structure = parse_acquire_no_structure(*tf);
    weapon_attribute_bonus(cat, w, u.wpn2_bonus_attr, u.wpn2_bonus_amount);
    u.wpn2_damage_point = field(cat, "CWeapon", w, "DamagePoint", Fixed::from_double(0.1670));
    u.wpn2_backswing = field(cat, "CWeapon", w, "Backswing", Fixed::from_double(0.5));
    u.wpn2_fire_arc = Fixed::from_double(cat.weapon_fire_arc_deg(w));
    u.wpn2_range_slop = Fixed::from_double(cat.weapon_range_slop(w));
    u.wpn2_teleport_reset = field(cat, "CWeapon", w, "TeleportResetRange", Fixed::from_int(500));
    const auto rd2 = cat.weapon_random_delay(w);
    u.wpn2_random_delay_min = Fixed::from_double(rd2.first);
    u.wpn2_random_delay_max = Fixed::from_double(rd2.second);
    u.wpn2_armor_reduction = Fixed::from_double(cat.weapon_armor_reduction(w));
    u.wpn2_hits = cat.weapon_hit_count(w).value_or(1);
    if (auto ps = cat.missile_speed(w)) u.wpn2_projectile_speed = Fixed::from_double(*ps);
    {
        const auto movers = weapon_movers(cat, w);
        u.wpn2_mover_count = std::uint8_t(std::min<std::size_t>(movers.size(), 2));
        for (std::size_t k = 0; k < u.wpn2_mover_count; ++k)
            u.wpn2_movers[k] = {sim::Fixed::from_double(movers[k].range_lte), sim::Fixed::from_double(movers[k].phased ? movers[k].g_speed : movers[k].speed),
                             sim::Fixed::from_double(movers[k].phased ? movers[k].g_accel : movers[k].accel), sim::Fixed::from_double(movers[k].phased ? movers[k].g_max : movers[k].max_speed),
                             sim::Fixed::from_double(movers[k].pre_time)};
    }
    const Fixed scan2 = field(cat, "CWeapon", w, "MinScanRange");
    const Fixed sight_scan2 = u.sight - Fixed::from_double(3.5);
    Fixed acq2 = scan2.raw() > 0 ? scan2 : (sight_scan2.raw() > 0 ? sight_scan2 : range);
    if (std::getenv("OMC_ACQUIRE_WEAPON_RANGE_OLD") == nullptr && range > acq2) acq2 = range;
    if (std::getenv("OMC_SCAN_RANGE_PAD_OLD") == nullptr && scan2.raw() > 0 && range + Fixed::from_ratio(1, 2) > acq2)
        acq2 = range + Fixed::from_ratio(1, 2);
    if (acq2 > u.acquire_range) u.acquire_range = acq2;
    if (auto af2 = cat.scalar("CWeapon", w, "AcquireFilters"); af2 && !af2->empty())
        u.wpn2_acquire_no_structure = parse_acquire_no_structure(*af2);
}

static void set_weapons(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u, const std::string& forced_toggle,
                        const std::vector<std::string>* armed) {
    int filled = 0;
    const std::string toggled_w = armed ? std::string() : forced_toggle.empty() ? cat.unit_toggled_weapon(unit_id) : forced_toggle;
    std::vector<std::string> born;
    if (!armed && toggled_w.empty() && birth_weapons(cat, unit_id, born, u)) armed = &born;
    for (const std::string& w : armed ? *armed : cat.equipped_weapons(unit_id,  !toggled_w.empty())) {
        auto dmg = cat.weapon_damage(w);
        if (!dmg) continue;
        const WeaponBasics basics = weapon_basics(cat, unit_id, w, *dmg);
        if (filled == 0) set_first_weapon(cat, w, basics, u);
        else set_second_weapon(cat, unit_id, w, basics, u);
        if (++filled == 2) break;
    }

    if (!toggled_w.empty() && filled == 1 && u.wpn2_damage.raw() == 0) {
        u.has_toggle_wpn = true;
        u.swap_weapon_block(u.toggle_wpn);
        for (const std::string& ab : cat.array_links("CUnit", unit_id, "AbilArray"))
            for (const std::string& beh : cat.array_links("CAbil", ab, "BehaviorArray"))
                if (cat.behavior_weapon_enable(beh) == toggled_w)
                    if (auto d = cat.cloak_drain(beh))
                        u.toggle_wpn_drain = Fixed::from_double(*d);
    }
}

static sim::Unit make_unit_with(const data::Catalog& cat, const std::string& unit_id, int player, Fixed x, Fixed y,
                                const std::string& forced_toggle, bool with_burrowed_form,
                                const std::vector<std::string>* armed = nullptr);

static void set_burrowed_weapon(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    if (const std::string bv = cat.burrowed_variant(unit_id); !bv.empty()) {
        u.burrow_speed = field(cat, "CUnit", bv, "Speed");
        u.can_burrow_move = u.burrow_speed.raw() > 0;
    }
    if (u.wpn_damage.raw() == 0 && u.wpn2_damage.raw() == 0) {
        const std::string bv = cat.burrowed_variant(unit_id);
        if (!bv.empty()) {
            sim::Unit bu = make_unit_with(cat, bv, u.player, Fixed(), Fixed(), std::string(), false);
            if (bu.wpn_damage.raw() > 0) {
                u.has_burrowed_wpn = true;
                u.burrowed_wpn.damage = bu.wpn_damage;
                u.burrowed_wpn.period = bu.wpn_period;
                u.burrowed_wpn.range = bu.wpn_range;
                u.burrowed_wpn.min_range = bu.wpn_min_range;
                u.burrowed_wpn.damage_point = bu.wpn_damage_point;
                u.burrowed_wpn.fire_arc = bu.wpn_fire_arc;
                u.burrowed_wpn.random_delay_min = bu.wpn_random_delay_min;
                u.burrowed_wpn.random_delay_max = bu.wpn_random_delay_max;
                u.burrowed_wpn.projectile_speed = bu.wpn_projectile_speed;
                u.burrowed_wpn.backswing = bu.wpn_backswing;
                u.burrowed_wpn.bonus_amount = bu.wpn_bonus_amount;
                u.burrowed_wpn.acquire = bu.acquire_range;
                u.burrowed_wpn.hits = bu.wpn_hits;
                u.burrowed_wpn.target_filter = bu.wpn_target_filter;
                u.burrowed_wpn.bonus_attr = bu.wpn_bonus_attr;
                if (!stowed_area_old()) u.burrowed_wpn.area = bu.first_area();
                u.burrowed_wpn.area.splash_line_count = bu.splash_line_count;
                u.burrowed_wpn.area.splash_line_first = bu.splash_line_first;
                u.burrowed_wpn.area.splash_line_step = bu.splash_line_step;
                u.burrowed_wpn.area.splash_line_radius = bu.splash_line_radius;
                u.burrowed_wpn.area.splash_line_from_source = bu.splash_line_from_source;
                u.burrowed_wpn.id = bu.wpn_id;
                u.burrow_catalog_id = bv;
            }
        }
    }
}

static void set_flight(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    read_attributes(cat, unit_id, u);
    {
        static const bool kFacingOld = std::getenv("OMC_SPAWN_FACING_OLD") != nullptr;
        if (!kFacingOld && (u.attributes & sim::kAttrStructure)) {
            double deg = field_or_class_default(cat, "CUnit", unit_id, "Facing").to_double() - 90.0;
            while (deg > 180.0) deg -= 360.0;
            while (deg <= -180.0) deg += 360.0;
            u.facing = Fixed::from_double(deg * 3.14159265358979323846 / 180.0);
        }
        static const bool kRandomOld = std::getenv("OMC_SPAWN_FACING_RANDOM_OLD") != nullptr;
        if (!kRandomOld && !(u.attributes & sim::kAttrStructure)) u.facing_random = true;
    }
    u.flying = read_flying(cat, unit_id);
    {
        const std::string air = cat.liftoff_target(unit_id);
        auto any_drop_off = [&](const std::string& id) {
            return !id.empty() && (is_resource_drop_off(cat, id, "Minerals") ||
                                   is_resource_drop_off(cat, id, "Vespene"));
        };
        u.drop_off_ground = any_drop_off(unit_id);
        u.drop_off_air = air.empty() ? u.drop_off_ground : any_drop_off(air);
        if (!air.empty()) u.speed_air = field(cat, "CUnit", air, "Speed", Fixed());
        if (!air.empty()) {
            const std::string land_ab = cat.morph_button_ability(air, "Land");
            if (!land_ab.empty()) {
                if (auto ls = cat.liftoff_spec(land_ab)) {
                    u.land_time = Fixed::from_double(ls->lock);
                    u.land_desc_delay = Fixed::from_double(ls->rise_delay);
                    u.land_desc = Fixed::from_double(ls->rise);
                } else if (auto ms = cat.morph_spec(land_ab)) {
                    u.land_time = Fixed::from_double(ms->morph_time);
                }
            }
        }
    }
    u.speed_mult_creep = field(cat, "CUnit", unit_id, "SpeedMultiplierCreep", Fixed::from_int(1));
}

static void set_mover(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    static const bool kMoverNameOld = std::getenv("OMC_MOVER_NAME_OLD") != nullptr;
    std::optional<std::string> mover = cat.scalar("CUnit", unit_id, "Mover");
    if (!mover && cat.find("CUnit", unit_id)) mover = cat.tag_default_scalar("CUnit", "Mover");
    if (auto mv = mover; mv && !mv->empty()) {
        if (kMoverNameOld) {
            if (*mv == "CliffJumper") u.can_jump = true;
        } else {
            if (auto pm = cat.scalar("CMover", *mv, "PathMode"); pm && *pm == "Jumper") u.can_jump = true;
            u.mover_requires_creep = cat.mover_placement_bit(*mv, "Require", "Creep");
            u.mover_avoids_nospawn = cat.mover_placement_bit(*mv, "Prevent", "GroundNoSpawn");
        }
    }
    if (u.can_jump)
        for (const std::string& b : cat.array_links("CUnit", unit_id, "BehaviorArray")) {
            const data::Catalog::Entry* e = b.empty() ? nullptr : cat.find("CBehavior", b);
            if (!e || e->tag != "CBehaviorJump") continue;
            if (auto r = cat.scalar_num("CBehavior", b, "JumpRangeMax")) u.jump_range = Fixed::from_double(*r);
            if (auto r = cat.scalar_num("CBehavior", b, "TriggerHeightDeltaMin")) u.jump_dh_min = Fixed::from_double(*r);
            if (auto r = cat.scalar_num("CBehavior", b, "TriggerHeightDeltaMax")) u.jump_dh_max = Fixed::from_double(*r);
        }
    if (auto mv = cat.scalar("CUnit", unit_id, "Mover"); mv && !mv->empty())
        if (auto pm = cat.scalar("CMover", *mv, "PathMode"); pm && *pm == "Scaler") u.walks_cliffs = true;
    static const bool kGlideOld = std::getenv("OMC_GROUND_GLIDE_OLD") != nullptr;
    u.glides = !kGlideOld && !u.flying && u.speed.raw() > 0 && mover && *mover == "Fly";
    if ((u.attributes & sim::kAttrMassive) && !u.flying) u.crushes_ff = true;
}

static void set_creep_source(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    if (const double cr = cat.creep_source_radius(unit_id); cr > 0) {
        u.creep_radius = int(cr);
        const double period_s = cat.creep_source_period(unit_id);
        u.creep_grow_period =
            period_s > 0 ? int(period_s * sim::World::kTicksPerSecond + 0.5) : 1;
        if (const std::string birth = cat.creep_source_footprint(unit_id, "Birth"); !birth.empty())
            u.creep_birth_radius = std::max(1, sim::mask_growth_radius(cat.footprint_place_offsets(birth)));
        if (period_s > 0) {
            const bool hall = !cat.creep_source_footprint(unit_id, "Build").empty();
            u.creep_cell_interval_x64 = hall ? kHallCreepCellInterval_x64
                                             : int(period_s * sim::World::kTicksPerSecond * 64.0 + 0.5);
        }
        const std::string start = cat.creep_source_footprint(unit_id, "Start");
        u.creep_starts_grown = !start.empty() && start == cat.creep_source_footprint(unit_id, "Grown");
    }
    if (const double tcr = cat.toggled_creep_radius(unit_id); tcr > 0) {
        u.has_toggle_creep = true;
        u.toggle_creep_radius = int(tcr);
        const double tp = cat.toggled_creep_period(unit_id);
        u.toggle_creep_period = tp > 0 ? int(tp * sim::World::kTicksPerSecond + 0.5) : 1;
        const std::string beh = cat.unit_toggled_creep_source(unit_id);
        const double delay = cat.scalar_num("CBehavior", beh, "Delay").value_or(0.0);
        u.toggle_creep_delay = int(delay * sim::World::kTicksPerSecond + 0.5);
        for (const std::string& vid : cat.array_links("CBehavior", beh, "DisableValidatorArray")) {
            const int r = compile_unit_validator(cat, vid, u.toggle_creep_ops);
            if (r >= 0) u.toggle_creep_roots.push_back(std::uint16_t(r));
        }
    }

}

static void set_ground_shape(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    if (auto offs = cat.unit_pathing_footprint_offsets(unit_id); !offs.empty()) {
        u.footprint_offsets.reserve(offs.size());
        for (const auto& [dx, dy] : offs)
            u.footprint_offsets.emplace_back(int16_t(dx), int16_t(dy));
        if (const double cut = cat.unit_footprint_corner_cut(unit_id); cut > 0)
            u.footprint_cut = Fixed::from_ratio_round(int32_t(cut * 16.0 + 0.5), 16);
        u.footprint_cuts4 = cat.unit_footprint_corner_cuts4(unit_id);
        static const bool kInsetOld = std::getenv("OMC_FOOTPRINT_INSET_OLD") != nullptr;
        if (const auto fp = cat.scalar("CUnit", unit_id, "Footprint"); fp && !kInsetOld)
            u.footprint_inset = Fixed::from_ratio(int32_t(cat.footprint_inset(*fp) * 16.0), 16);
    }
    u.requires_creep = cat.requires_creep(unit_id);
    if (auto ccs = cat.creep_check_offsets(unit_id); !ccs.empty()) {
        u.creep_check_offsets.reserve(ccs.size());
        for (const auto& [dx, dy] : ccs) u.creep_check_offsets.emplace_back(int16_t(dx), int16_t(dy));
    }
    static const bool kCreepForbidOld = std::getenv("OMC_CREEP_FORBID_OLD") != nullptr;
    if (!u.requires_creep && !kCreepForbidOld)
        for (const auto& [dx, dy] : cat.creep_forbidden_offsets(unit_id))
            u.creep_check_offsets.emplace_back(int16_t(dx), int16_t(dy));
    if (!OMC_ENV_ONCE("OMC_MOVER_NAME_OLD"))
        for (const auto& [dx, dy] : cat.placement_nospawn_offsets(unit_id))
            u.nospawn_offsets.emplace_back(int16_t(dx), int16_t(dy));
    for (const auto& [dx, dy] : cat.placement_nobuild_offsets(unit_id))
        u.nobuild_offsets.emplace_back(int16_t(dx), int16_t(dy));
    for (const auto& [dx, dy] : cat.near_resources_offsets(unit_id)) u.near_resources_offsets.emplace_back(int16_t(dx), int16_t(dy));
    for (const auto& [dx, dy] : cat.near_resources_check_offsets(unit_id))
        u.near_resources_check_offsets.emplace_back(int16_t(dx), int16_t(dy));
    u.requires_vespene = cat.structure_requires_vespene(unit_id);
}

static void set_power_and_turning(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    if (const data::Catalog::UnitPower pw = cat.unit_power(unit_id); pw.radius > 0 || pw.enabler_radius > 0) {
        if (pw.radius > 0) {
            u.power_radius = Fixed::from_double(pw.radius);
            u.power_reaches_higher = cat.power_source_reaches_higher(unit_id);
            u.power_level = int8_t(pw.level);
            u.power_boost_level = int8_t(pw.boosted_level);
            u.power_boost_min = int8_t(pw.boost_min_level);
        }
        if (pw.enabler_radius > 0) {
            u.enabler_radius = Fixed::from_double(pw.enabler_radius);
            u.enabler_level = int8_t(pw.enabler_level);
        }
    }
    u.needs_power = cat.requires_power(unit_id);
    if (!OMC_ENV_ONCE("OMC_POWER_UNMANAGED_OLD")) u.power_managed = u.needs_power;
    u.turn_rate = field_or_class_default(cat, "CUnit", unit_id, "TurningRate");
    u.stationary_turn_rate =
        field_or_class_default(cat, "CUnit", unit_id, "StationaryTurningRate");
    if (const double yr = cat.weapon_turret_yaw_rate(unit_id); yr > 0.0) u.turret_rate = Fixed::from_double(yr);
    if (!OMC_ENV_ONCE("OMC_TURRET_START_OLD"))
        u.turret_start = Fixed::from_double(cat.weapon_turret_yaw_start(unit_id) * 3.14159265358979 / 180.0);
    {
        Fixed sep_default;
        if (auto d = cat.tag_default_scalar("CUnit", "SeparationRadius"); d && !d->empty())
            sep_default = Fixed::parse(*d);
        u.sep_radius = field(cat, "CUnit", unit_id, "SeparationRadius", sep_default);
        static const bool kSepZeroOld = std::getenv("OMC_SEP_RADIUS_ZERO_OLD") != nullptr;
        if (!kSepZeroOld && u.sep_radius.raw() == 0) u.sep_radius = Fixed::from_raw(-1);
    }
}

static void set_flags(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    u.inner_radius = field(cat, "CUnit", unit_id, "InnerRadius", u.radius);
    u.push_priority = int32_t(field(cat, "CUnit", unit_id, "PushPriority", Fixed::from_int(10)).round());
    u.allied_push_priority =
        int32_t(field(cat, "CUnit", unit_id, "AlliedPushPriority", Fixed()).round());
    u.collide_flags = read_collide(cat, unit_id);
    u.armor_disabled_constructing = cat.unit_flag(unit_id, "ArmorDisabledWhileConstructing");
    u.turn_before_move = cat.unit_flag(unit_id, "TurnBeforeMove");
    u.town_alert = cat.unit_flag(unit_id, "TownAlert");
    u.race_index = std::int8_t(cat.unit_race_index(unit_id));
    u.race_code = std::int8_t(sim::race_code_of(cat.scalar("CUnit", unit_id, "Race").value_or("")));
    {
        const data::Catalog::LoadRule lr = cat.transport_load_rule(unit_id);
        u.load_require_race = std::int8_t(lr.require_race);
        u.load_require_types = lr.require_types;
        u.load_exclude_types = lr.exclude_types;
        for (const std::string& b : lr.block_behaviors)
            u.load_block_behaviors.push_back(app::behavior_id_hash(b));
    }
    u.prevent_defeat = cat.unit_flag(unit_id, "PreventDefeat");
    u.destructible = cat.unit_flag(unit_id, "Destructible") || unit_id.find("Destructible") != std::string::npos;
    if (!OMC_ENV_ONCE("OMC_NO_FLAG_CLOAK")) u.cloaked = cat.unit_flag(unit_id, "Cloaked");
}

static void set_cloak_field(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    if (!OMC_ENV_ONCE("OMC_NO_FLAG_CLOAK"))
        for (const std::string& beh : cat.array_links("CUnit", unit_id, "BehaviorArray")) {
            const std::string pe = cat.scalar("CBehavior", beh, "PeriodicEffect").value_or("");
            if (pe.empty()) continue;
            const auto area = cat.effect_enum_area(pe);
            if (!area || area->radius <= 0.0 || area->child.empty()) continue;
            const std::string applied = cat.scalar("CEffect", area->child, "Behavior").value_or("");
            if (applied.empty()) continue;
            const auto bb = cat.behavior_buff(applied);
            if (!bb || !bb->cloak) continue;
            u.cloak_field_radius = sim::Fixed::from_double(area->radius);
            for (const std::string& vid : cat.array_links("CEffect", area->child, "ValidatorArray")) {
                const data::Catalog::Entry* ve = vid.empty() ? nullptr : cat.find("CValidator", vid);
                if (!ve || ve->tag != "CValidatorUnitType") continue;
                const auto find_s = cat.scalar("CValidator", vid, "Find");
                if (find_s && *find_s == "0" && cat.scalar("CValidator", vid, "Value").value_or("") == unit_id)
                    u.cloak_field_self = false;
            }
        }
}

static void set_resources(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    u.unselectable = cat.unit_flag(unit_id, "Unselectable");
    static const bool kNoAimOld = std::getenv("OMC_UNTARGETABLE_FLAG_OLD") != nullptr;
    u.no_aim = !kNoAimOld && cat.unit_flag(unit_id, "Untargetable") && !cat.hangar_fighter(unit_id);
    u.invulnerable_flag = cat.unit_flag(unit_id, "Invulnerable");
    u.magazine_ammo = cat.calldown_ammo_unit(unit_id);
    u.catalog_id = unit_id;
    u.yield_amount = cat.resource_harvest_amount(unit_id);
    if (auto rd = cat.resource_return_delay(unit_id))
        u.return_delay = sim::Fixed::from_double(*rd);
    if (const int content = cat.resource_content(unit_id); content > 0) u.resource_left = content;
    if (auto rt = cat.scalar("CUnit", unit_id, "ResourceType"); rt && *rt == "Vespene") u.is_gas = true;
    if (auto rs = cat.scalar("CUnit", unit_id, "ResourceState"); rs && *rs == "Raw") u.resource_raw = true;
    set_custom_resource(cat, unit_id, u);
    if (u.resource_left > 0) {
        if (auto ideal = cat.resource_ideal_harvesters(unit_id)) u.miners_max = *ideal;
        else u.miners_max = u.is_gas ? 3 : 2;
    }
}

static void set_queues(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    if (!cat.unit_spawn_behavior(unit_id)) {
        for (const std::string& ab : cat.array_links("CUnit", unit_id, "AbilArray")) {
            if (ab.empty()) continue;
            if (const auto* ce = cat.find("CAbil", ab);
                ce && (ce->tag == "CAbilTrain" || ce->tag == "CAbilWarpTrain")) {
                u.train_slots = 1;
                break;
            }
        }
    }
    for (const std::string& ab : cat.array_links("CUnit", unit_id, "AbilArray")) {
        const auto* qe = ab.empty() ? nullptr : cat.find("CAbil", ab);
        if (!qe || qe->tag != "CAbilQueue") continue;
        if (auto qs = cat.scalar("CAbil", ab, "QueueSize")) u.queue_size = std::atoi(qs->c_str());
        break;
    }
    if (u.queue_size > 0)
        for (const core::XmlNode& n : cat.resolved("CBehavior", "ReactorQueue"))
            if (n.name == "Modification") {
                if (const std::string* qs = n.attr("QueueSize")) u.queue_bonus_reactor = std::atoi(qs->c_str());
                if (const std::string* qc = n.attr("QueueCount")) u.reactor_slots = 1 + std::atoi(qc->c_str());
            }
    if (auto rsp = cat.scalar("CUnit", unit_id, "Response"); rsp && *rsp == "Flee") u.flees_when_attacked = true;
    if (auto lvl = cat.scalar("CUnit", unit_id, "DefaultAcquireLevel"); lvl && *lvl == "Defensive")
        u.idle_hold = true;
    if (auto ht = cat.resource_harvest_time(unit_id)) u.harvest_time = Fixed::from_double(*ht);
}

static void set_damage_behaviors(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    for (const std::string& b : cat.array_links("CUnit", unit_id, "BehaviorArray")) {
        if (b.empty()) continue;
        const auto dr = cat.behavior_damage_response(b);
        if (dr.modify_limit > 0) u.barrier_max = Fixed::from_double(dr.modify_limit);
        if (dr.cooldown > 0) u.barrier_cd_max = Fixed::from_double(dr.cooldown);
        if (!dr.handled.empty() && dr.cooldown > 0)
            for (const std::string& eff : cat.array_links("CEffect", dr.handled, "EffectArray")) {
                std::string ab;
                for (const core::XmlNode& en : cat.resolved("CEffect", eff))
                    if (en.name == "Behavior")
                        if (const std::string* bv = en.attr("value"); bv && !bv->empty()) ab = *bv;
                const auto bb = ab.empty() ? std::nullopt : cat.behavior_buff(ab);
                if (!bb || bb->duration <= 0) continue;
                u.barrier_dur = Fixed::from_double(bb->duration);
                u.barrier_beh_tag = behavior_id_hash(ab);
                break;
            }
        apply_wander_behavior(cat, u, b);
        if (b == "TerranBuildingBurnDown") {
            u.burns_down = true;
            u.burn_src = behavior_id_hash(b);
            if (auto p = cat.scalar_num("CBehavior", b, "Period"); p && *p > 0) u.burn_period = Fixed::from_double(*p);
            if (const std::string eff = cat.scalar("CBehavior", b, "PeriodicEffect").value_or(""); !eff.empty())
                if (auto a = cat.effect_amount(eff); a && *a > 0) u.burn_amount = Fixed::from_double(*a);
        }
    }
}

static sim::Unit make_unit_with(const data::Catalog& cat, const std::string& unit_id, int player, Fixed x, Fixed y,
                                const std::string& forced_toggle, bool with_burrowed_form,
                                const std::vector<std::string>* armed) {
    sim::Unit u;
    u.player = player;
    u.x = x;
    u.y = y;
    set_body(cat, unit_id, u);
    set_building(cat, unit_id, u);
    set_charge_order(cat, unit_id, u);
    set_carrying(cat, unit_id, u);
    set_senses_and_cost(cat, unit_id, u);
    set_weapons(cat, unit_id, u, forced_toggle, armed);
    if (auto pd = cat.point_defense_of(unit_id)) {
        u.point_defense_radius = Fixed::from_double(pd->radius);
        u.point_defense_max = pd->max;
    }
    if (with_burrowed_form) set_burrowed_weapon(cat, unit_id, u);
    set_flight(cat, unit_id, u);
    set_mover(cat, unit_id, u);
    set_creep_source(cat, unit_id, u);
    set_ground_shape(cat, unit_id, u);
    set_power_and_turning(cat, unit_id, u);
    set_flags(cat, unit_id, u);
    set_cloak_field(cat, unit_id, u);
    set_resources(cat, unit_id, u);
    set_queues(cat, unit_id, u);
    set_damage_behaviors(cat, unit_id, u);
    return u;
}

sim::Unit make_unit(const data::Catalog& cat, const std::string& unit_id, int player, Fixed x, Fixed y) {
    return make_unit_with(cat, unit_id, player, x, y, std::string(), true);
}

sim::Unit make_unit_armed(const data::Catalog& cat, const std::string& unit_id, int player, const std::vector<std::string>& weapons) {
    return make_unit_with(cat, unit_id, player, Fixed(), Fixed(), std::string(), false, &weapons);
}

bool apply_wander_behavior(const data::Catalog& cat, sim::Unit& u, const std::string& beh) {
    const data::Catalog::Entry* we = cat.find("CBehavior", beh);
    if (!we || we->tag != "CBehaviorWander") return false;
    if (auto r = cat.scalar_num("CBehavior", beh, "Range"); r && *r > 0) u.wander_range = Fixed::from_double(*r);
    if (auto d = cat.scalar_num("CBehavior", beh, "Delay"); d && *d > 0) u.wander_delay = Fixed::from_double(*d);
    u.wander_leash = cat.scalar("CBehavior", beh, "Leash").value_or("0") == "1";
    u.wander_timer = u.wander_delay;
    return true;
}

bool arm_enabled_weapon(const data::Catalog& cat, sim::Unit& u, const std::string& weapon,
                        const sim::World::UnitRefold& refold) {
    if (weapon.empty() || !cat.weapon_disabled(weapon)) return false;
    bool listed = false;
    for (const std::string& w : cat.array_links("CUnit", u.catalog_id, "WeaponArray"))
        if (w == weapon) listed = true;
    if (!listed) return false;
    if (u.has_toggle_wpn) return true;
    sim::Unit probe = make_unit_with(cat, u.catalog_id, u.player, u.x, u.y, weapon, true);
    if (!probe.has_toggle_wpn || probe.toggle_wpn.damage.raw() <= 0) return false;
    static const bool kUpgradeOld = std::getenv("OMC_SCRIPT_WEAPON_UPGRADE_OLD") != nullptr;
    if (refold && !kUpgradeOld) {
        refold(u);
        refold(probe);
    }
    u.has_toggle_wpn = true;
    u.toggle_wpn_on = false;
    u.toggle_wpn = probe.toggle_wpn;
    u.toggle_wpn_drain = probe.toggle_wpn_drain;
    if (u.wpn_id.empty()) {
        u.wpn_id = probe.wpn_id;
        u.wpn_kind = probe.wpn_kind;
        u.wpn_death = probe.wpn_death;
        u.wpn_tag = probe.wpn_tag;
        u.wpn_melee = probe.wpn_melee;
    }
    return true;
}

sim::BuildVerb worker_build_verb(const data::Catalog& cat, const std::string& worker_unit_id) {
    const data::Catalog::PeonBuildMode m = cat.worker_build_mode(worker_unit_id);
    if (!m.found) return sim::BuildVerb::Committed;
    if (m.consumed) return sim::BuildVerb::Morph;
    return m.maintained ? sim::BuildVerb::Committed : sim::BuildVerb::Warp;
}

}
