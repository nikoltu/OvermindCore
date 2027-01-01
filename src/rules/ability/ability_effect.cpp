#include "ability_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <utility>

#include "omc/rules/spawn.hpp"
#include "omc/core/env_once.hpp"
#include "omc/core/xml.hpp"
#include "omc/data/behavior_layers.hpp"
#include "omc/data/economy.hpp"
#include "omc/sim/fixed_math.hpp"
#include "omc/sim/weapon.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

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

}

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

void fill_buff_fields(const data::Catalog::BehaviorBuff& bbv, sim::EffectNode& n) {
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
    n.beh_stasis = bb->stasis;
    n.beh_life_armor = sim::Fixed::from_double(bb->life_armor_bonus);
    n.beh_shield_armor = sim::Fixed::from_double(bb->shield_armor_bonus);
    n.beh_ranged_range = sim::Fixed::from_double(bb->ranged_weapon_range_bonus);
    n.beh_no_detect = bb->no_detect;
}

bool area_growth_old() {
    static const bool v = std::getenv("OMC_AREA_GROWTH_OLD") != nullptr;
    return v;
}

double area_radius_bonus(const data::Catalog& cat, const std::string& eff) {
    if (area_growth_old() || cat.effect_subclass(eff) != "EnumArea") return 0.0;
    double bonus = 0.0;
    for (const core::XmlNode& a : cat.resolved("CEffect", eff))
        if (a.name == "AreaArray")
            if (const std::string* v = a.attr("RadiusBonus")) bonus = std::strtod(v->c_str(), nullptr);
    return bonus;
}

bool growing_area(const AbilityBuild& t) {
    for (const sim::EffectNode& n : t.tree)
        if (n.radius_bonus.raw() > 0) return true;
    return false;
}

static bool mark_any_old() { return OMC_ENV_ONCE("OMC_MARK_ANY_EFFECT_OLD") != nullptr; }

void read_marker_count(const data::Catalog& cat, const std::string& vid, sim::ValidatorOp& op) {
    const std::string compare = cat.scalar("CValidator", vid, "Compare").value_or("");
    op.marker_count = compare.empty() || (compare == "EQ" && !mark_any_old());
    const std::string link = cat.scalar("CValidator", vid, "MarkerLink").value_or("");
    if (!link.empty() && link.find("##id##") == std::string::npos && !mark_any_old()) op.marker_link = behavior_id_hash(link);
}

struct OwnMark {
    std::string link;
    std::int32_t ticks = 0;
};

static OwnMark own_mark(const data::Catalog& cat, const std::string& eff) {
    static const bool kOld = std::getenv("OMC_CAST_MARK_OLD") != nullptr;
    OwnMark out{"Effect/" + eff, 0};
    double seconds = 0.0;
    for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
        if (f.name != "Marker") continue;
        if (const std::string* v = f.attr("Link"); v && !v->empty()) out.link = *v;
        if (const std::string* v = f.attr("Duration")) seconds = std::strtod(v->c_str(), nullptr);
        for (const core::XmlNode& c : f.children)
            if (const std::string* v = c.attr("value")) {
                if (c.name == "Link") out.link = *v;
                if (c.name == "Duration") seconds = std::strtod(v->c_str(), nullptr);
            }
    }
    if (const std::size_t at = out.link.find("##id##"); at != std::string::npos) out.link.replace(at, 6, eff);
    if (kOld || seconds <= 0.0) return out;
    const int ticks = std::max(1, int(std::ceil(seconds * double(sim::World::kTicksPerSecond) - 1e-6)));
    if (!mark_any_old()) out.ticks = ticks;
    else
        for (const std::string& vid : cat.array_links("CEffect", eff, "ValidatorArray")) {
            const auto* ve = cat.find("CValidator", vid);
            if (ve && ve->tag == "CValidatorUnitCompareMarkerCount" && cat.scalar("CValidator", vid, "MarkerLink").value_or(out.link) == out.link)
                out.ticks = ticks;
        }
    return out;
}

static void take_own_mark(const data::Catalog& cat, const std::string& eff, sim::EffectNode& n) {
    if (mark_any_old() && n.kind != sim::EffectKind::Damage) return;
    const OwnMark mark = own_mark(cat, eff);
    n.marker_ticks = mark.ticks;
    if (mark_any_old()) return;
    n.marker_link = behavior_id_hash(mark.link);
    for (sim::ValidatorOp& op : n.validators)
        if (op.marker_count && op.marker_link == 0) op.marker_link = n.marker_link;
}

static bool mark_asked(const AbilityBuild& t, std::uint32_t link) {
    return std::any_of(t.tree.begin(), t.tree.end(), [link](const sim::EffectNode& n) {
        return std::any_of(n.validators.begin(), n.validators.end(), [link](const sim::ValidatorOp& op) { return op.marker_count && op.marker_link == link; });
    });
}

static bool mark_left(const AbilityBuild& t, std::uint32_t link) {
    return std::any_of(t.tree.begin(), t.tree.end(), [link](const sim::EffectNode& n) { return n.marker_ticks > 0 && n.marker_link == link; });
}

bool timed_marks(const AbilityBuild& t) {
    for (const sim::EffectNode& n : t.tree)
        if (n.marker_ticks > 0 && (mark_any_old() || mark_asked(t, n.marker_link))) return true;
    return false;
}

static void mark_by_link(AbilityBuild& t) {
    for (sim::EffectNode& n : t.tree) {
        if (n.kind == sim::EffectKind::CreatePersistent) n.persist_marks = true;
        n.marks_ticks = n.kind == sim::EffectKind::ApplyBehavior && n.periodic >= 0;
        n.adds_marker = n.marker_ticks > 0 && mark_asked(t, n.marker_link);
        for (sim::ValidatorOp& op : n.validators)
            if (op.marker_count && mark_left(t, op.marker_link)) op.kind = sim::ValidatorOp::NoMarker;
    }
    const bool rest = std::any_of(t.tree.begin(), t.tree.end(), [](const sim::EffectNode& n) {
        return std::any_of(n.validators.begin(), n.validators.end(), [](const sim::ValidatorOp& op) { return op.marker_count && op.kind != sim::ValidatorOp::NoMarker; });
    });
    if (rest) return;
    t.tolerated.erase(std::remove_if(t.tolerated.begin(), t.tolerated.end(), [](const std::string& s) { return s.find("(marker count") != std::string::npos; }), t.tolerated.end());
}

void mark_growing_area(AbilityBuild& t) {
    const bool grows = growing_area(t);
    if (!grows && !timed_marks(t)) return;
    if (!grows && !mark_any_old()) return mark_by_link(t);
    for (sim::EffectNode& n : t.tree) {
        if (grows) n.marker_ticks = 0;
        else if (n.kind != sim::EffectKind::CreatePersistent && n.marker_ticks <= 0) continue;
        if (n.kind == sim::EffectKind::CreatePersistent) n.persist_marks = true;
        for (sim::ValidatorOp& op : n.validators) {
            if (!op.marker_count) continue;
            op.marker_link = 0;
            op.kind = sim::ValidatorOp::NoMarker;
            if (n.kind == sim::EffectKind::Damage) n.adds_marker = true;
        }
    }
}

namespace {

int32_t build_effect_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff, AbilityBuild& b, int depth);

}

int32_t build_effect_rec(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff, AbilityBuild& b, int depth) {
    const int32_t idx = build_effect_node(cat, tb, eff, b, depth);
    if (idx >= 0) attach_validators(cat, tb, eff, b.tree[std::size_t(idx)], b.full_tree ? &b.unbuilt : nullptr);
    if (idx >= 0 && !eff.empty()) {
        sim::EffectNode& tn = b.tree[std::size_t(idx)];
        if (tb.full_validators) take_own_mark(cat, eff, tn);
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
                    if (tb.ability_tree && impact_frame(fsub, f.name, fv, *fx, b.tree[std::size_t(idx)], b)) continue;
                    b.unbuilt.push_back("Frame " + f.name + " Effect=" + *fx + " on " + eff);
                }
    if (const char* t = std::getenv("OMC_ABIL_TRACE"); t && *t && *t != '0')
        std::fprintf(stderr, "[abil] %*s%s (%s) -> %s\n", depth * 2, "", eff.c_str(),
                     cat.effect_subclass(eff).c_str(), idx >= 0 ? "built" : "REFUSED");
    return idx;
}

static int32_t set_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                        AbilityBuild& b, int depth) {
    std::vector<int32_t> kids;
    for (const std::string& c : cat.effect_set_children(eff)) {
        const int32_t k = build_effect_rec(cat, tb, c, b, depth + 1);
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
    if (!first_point) n.gates = parse_effect_vital_gates(cat, eff, tb.outer_is_source);
    b.tree.push_back(std::move(n));
    return int32_t(b.tree.size()) - 1;
}

static int32_t switch_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                           AbilityBuild& b, int depth) {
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
            const int32_t k = build_effect_rec(cat, tb, *cef, b, depth + 1);
            if (k < 0) return -1;
            through_kids.push_back(k);
            continue;
        }
        if (vid->empty()) {
            uncond = build_effect_rec(cat, tb, *cef, b, depth + 1);
            if (uncond < 0) return -1;
            break;
        }
        const int r = compile_validator(cat, tb, *vid, case_ops, 0, false, true);
        if (r < 0 && b.full_tree) b.unbuilt.push_back("Switch case validator " + *vid + " on " + eff);
        if (r < 0) continue;
        const int32_t k = build_effect_rec(cat, tb, *cef, b, depth + 1);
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
            dk = build_effect_rec(cat, tb, def, b, depth + 1);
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

static int32_t teleport_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff, AbilityBuild& b, int depth) {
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
    if (const std::string then = cat.scalar("CEffect", eff, "TeleportEffect").value_or("");
        !then.empty() && tb.reads_effect_fields() && b.full_tree && !teleport_effect_old()) {
        const std::size_t gaps = b.unbuilt.size();
        n.impact = build_effect_rec(cat, tb, then, b, depth + 1);
        if (n.impact < 0 || b.unbuilt.size() != gaps) {
            b.unbuilt.resize(gaps);
            b.tolerated.push_back("TeleportEffect " + then + " on " + eff);
            n.impact = sim::kNoEffect;
        }
        b.campaign_part = b.campaign_part || n.impact != sim::kNoEffect;
    }
    b.tree.push_back(std::move(n));
    return int32_t(b.tree.size()) - 1;
}

static int32_t modify_player_node(const data::Catalog& cat, const std::string& eff, AbilityBuild& b) {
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

static int32_t random_point_in_circle_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                                           AbilityBuild& b, int depth) {
    static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    if (kBlindOld || !b.full_tree) return -1;
    const int32_t child = build_effect_rec(cat, tb, cat.scalar("CEffect", eff, "Effect").value_or(""), b, depth + 1);
    if (child < 0) return -1;
    sim::EffectNode n;
    n.kind = sim::EffectKind::RandomPointInCircle;
    n.children = {child};
    n.circle_radius = sim::Fixed::from_double(cat.scalar_num("CEffect", eff, "Radius").value_or(0));
    n.circle_edge = cat.scalar_num("CEffect", eff, "RestrictToCircumference").value_or(0) != 0;
    b.tree.push_back(std::move(n));
    return int32_t(b.tree.size()) - 1;
}

static int32_t enum_transport_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                                   AbilityBuild& b, int depth) {
    static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    if (kBlindOld) return -1;
    const std::string each = cat.scalar("CEffect", eff, "Effect").value_or("");
    const int32_t child = build_effect_rec(cat, tb, each, b, depth + 1);
    if (child < 0) return -1;
    sim::EffectNode n;
    n.kind = sim::EffectKind::EnumTransport;
    n.children = {child};
    b.tree.push_back(std::move(n));
    return int32_t(b.tree.size()) - 1;
}

static int32_t issue_order_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                                AbilityBuild& b, int depth) {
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
        const int32_t body = build_effect_rec(cat, tb, ordered, b, depth + 1);
        if (body < 0) return -1;
        sim::EffectNode n;
        n.kind = sim::EffectKind::IssueOrder;
        n.issue_effect = body;
        n.issue_keep_target = tb.weapon_tree && !std::getenv("OMC_LOCUST_SWOOP_OLD");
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

static int32_t create_healer_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                                  AbilityBuild& b, int depth) {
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
        const int32_t child = build_effect_rec(cat, tb, *ie, b, depth + 1);
        if (child >= 0) n.children = {child};
    }
    b.tree.push_back(std::move(n));
    return int32_t(b.tree.size()) - 1;
}

static int32_t use_calldown_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                                 AbilityBuild& b, int depth) {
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
    const int32_t child = build_effect_rec(cat, tb, ce, b, depth + 1);
    if (child < 0) return -1;
    sim::EffectNode n;
    n.kind = sim::EffectKind::UseCalldown;
    n.children = {child};
    n.calldown_unit = ammo;
    n.calldown_count = std::max(1, int(cat.scalar_num("CEffect", eff, "CalldownCount").value_or(1)));
    b.tree.push_back(std::move(n));
    return int32_t(b.tree.size()) - 1;
}

static int32_t destroy_persistent_node(const data::Catalog& cat, const std::string& eff, AbilityBuild& b) {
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

static int32_t cancel_order_node(const data::Catalog& cat, const std::string& eff, AbilityBuild& b) {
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

static int32_t transfer_behavior_node(const data::Catalog& cat, const std::string& eff, AbilityBuild& b) {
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

static int32_t user_data_node(const std::string& eff, AbilityBuild& b) {
    b.tolerated.push_back("UserData " + eff + " (no reader of the value in the data)");
    sim::EffectNode nn;
    nn.kind = sim::EffectKind::Set;
    b.tree.push_back(std::move(nn));
    return int32_t(b.tree.size()) - 1;
}

static int32_t add_tracked_unit_node(const data::Catalog& cat, const std::string& eff, AbilityBuild& b) {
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

static int32_t magazine_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& sub, const std::string& eff,
                             AbilityBuild& b, int depth) {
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
        const int32_t ri = in.empty() ? -1 : build_effect_rec(cat, tb, in, b, depth + 1);
        const int32_t re = ex.empty() ? -1 : build_effect_rec(cat, tb, ex, b, depth + 1);
        if ((!in.empty() && ri < 0) || (!ex.empty() && re < 0)) return -1;
        nn.initial = ri;
        nn.impact = re;
        nn.search_max_count = int32_t(cat.scalar_num("CEffect", eff, "MaxCount").value_or(0));
    }
    b.tree.push_back(std::move(nn));
    return int32_t(b.tree.size()) - 1;
}

static int32_t remove_behavior_node(const data::Catalog& cat, const std::string& eff, AbilityBuild& b) {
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

static int32_t modify_cost_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff, AbilityBuild& b) {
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
        n.gates = parse_effect_vital_gates(cat, eff, tb.outer_is_source);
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
            static const bool kRestockOld = std::getenv("OMC_MINE_RESTOCK_OLD") != nullptr;
            if (const std::string use = f.attr_or("ChargeCountUse", ""); !kRestockOld && !use.empty())
                n.charge_delta = -int32_t(std::lround(std::strtod(use.c_str(), nullptr)));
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

static int32_t vital_change_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff, const data::Catalog::VitalChange& vc, bool on_caster,
                                 AbilityBuild& b) {
    sim::EffectNode n;
    n.kind = sim::EffectKind::ModifyVitals;
    n.vit_life = sim::Fixed::from_double(vc.life);
    n.vit_life_frac = sim::Fixed::from_double(vc.life_frac);
    n.vit_shields = sim::Fixed::from_double(vc.shields);
    n.vit_shields_frac = sim::Fixed::from_double(vc.shields_frac);
    n.vit_energy = sim::Fixed::from_double(vc.energy);
    n.vit_energy_frac = sim::Fixed::from_double(vc.energy_frac);
    n.beh_on_caster = on_caster;
    n.gates = parse_effect_vital_gates(cat, eff, tb.outer_is_source);
    b.tree.push_back(std::move(n));
    return int32_t(b.tree.size()) - 1;
}

static int32_t whole_vital_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff, AbilityBuild& b) {
    if (OMC_ENV_ONCE("OMC_VITAL_WHOLE_OLD")) return -1;
    const auto vc = cat.effect_vital_change(eff);
    if (!vc.any) return -1;
    bool on_caster = which_unit(cat, "CEffect", eff).on_caster(), cost = false;
    for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
        if (f.name == "Weapon" || f.name == "SalvageFactor" || f.name == "ModifyFlags" || f.name == "ModifyTurret") return -1;
        if (f.name == "Cost" && !f.attr_or("Abil", "").empty()) cost = true;
        if (f.name == "ImpactUnit")
            if (const std::string* v = f.attr("Value")) on_caster = WhichUnitRef{*v, {}}.on_caster();
    }
    const int vitals = int(vc.life != 0 || vc.life_frac != 0) + int(vc.shields != 0 || vc.shields_frac != 0) +
                       int(vc.energy != 0 || vc.energy_frac != 0);
    if (!on_caster && !cost && vitals < 2) return -1;
    b.campaign_part = true;
    const int32_t change = vital_change_node(cat, tb, eff, vc, on_caster, b);
    if (!cost) return change;
    const int32_t price = modify_cost_node(cat, tb, eff, b);
    if (price < 0) return -1;
    sim::EffectNode both;
    both.kind = sim::EffectKind::Set;
    both.children = {change, price};
    b.tree.push_back(std::move(both));
    return int32_t(b.tree.size()) - 1;
}

static int32_t modify_unit_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff,
                                AbilityBuild& b, int depth) {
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
    if (tb.ability_tree)
        if (const int32_t whole = whole_vital_node(cat, tb, eff, b); whole >= 0) return whole;
    if (auto f = cat.effect_energy_fraction(eff); f && *f > 0) {
        sim::EffectNode n;
        n.kind = sim::EffectKind::ModifyEnergy;
        n.energy_fraction = sim::Fixed::from_double(*f);
        const auto own = cat.effect_vital_change(eff);
        n.vit_energy = sim::Fixed::from_double(own.energy);
        n.vit_energy_frac = sim::Fixed::from_double(own.energy_frac);
        n.gates = parse_effect_vital_gates(cat, eff, tb.outer_is_source);
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (auto h = cat.effect_life_change(eff); h && *h > 0) {
        sim::EffectNode n;
        n.kind = sim::EffectKind::Heal;
        n.amount = sim::Fixed::from_double(*h);
        n.gates = parse_effect_vital_gates(cat, eff, tb.outer_is_source);
        b.tree.push_back(std::move(n));
        return int32_t(b.tree.size()) - 1;
    }
    if (auto ec = cat.effect_flat_energy_change(eff); ec && *ec < 0.0) {
        sim::EffectNode n;
        n.kind = sim::EffectKind::DrainEnergy;
        n.amount = sim::Fixed::from_double(-*ec);
        n.gates = parse_effect_vital_gates(cat, eff, tb.outer_is_source);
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
    if (const auto vc = cat.effect_vital_change(eff); vc.any)
        return vital_change_node(cat, tb, eff, vc, which_unit(cat, "CEffect", eff).on_caster(), b);
    {
        static const bool kLockOnOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
        for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
            if (kLockOnOld || !b.full_tree || f.name != "ModifyTurret") continue;
            sim::EffectNode n;
            n.kind = sim::EffectKind::ModifyTurret;
            n.beh_on_caster = true;
            n.turret_clear = f.attr_or("Action", "") == "ClearTarget";
            if (const std::string aim = f.attr_or("AimCompleteEffect", ""); !aim.empty()) {
                const int32_t k = build_effect_rec(cat, tb, aim, b, depth + 1);
                if (k < 0) return -1;
                n.impact = k;
            }
            b.tree.push_back(std::move(n));
            return int32_t(b.tree.size()) - 1;
        }
    }
    return modify_cost_node(cat, tb, eff, b);
}

namespace {

int32_t build_effect_node(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff, AbilityBuild& b,
                          int depth) {
    if (depth > 32 || eff.empty()) return -1;
    if (depth > 0 && tb.ability_tree && effect_without_data(cat, eff)) return nothing_node(b);
    const std::string sub = cat.effect_subclass(eff);

    if (sub == "CreateUnit") return create_unit_node(cat, tb, eff, b, depth);
    if (sub == "LaunchMissile") return launch_missile_node(cat, tb, eff, b, depth);
    if (sub == "EnumArea") return enum_area_node(cat, tb, eff, b, depth);
    if (sub == "CreatePersistent") return create_persistent_node(cat, tb, eff, b, depth);
    if (sub == "Set") return set_node(cat, tb, eff, b, depth);
    if (sub == "Switch") return switch_node(cat, tb, eff, b, depth);
    if (sub == "Teleport") return teleport_node(cat, tb, eff, b, depth);
    if (sub == "ModifyPlayer") return modify_player_node(cat, eff, b);
    if (sub == "RandomPointInCircle") return random_point_in_circle_node(cat, tb, eff, b, depth);
    if (sub == "EnumTransport") return enum_transport_node(cat, tb, eff, b, depth);
    if (sub == "IssueOrder") return issue_order_node(cat, tb, eff, b, depth);
    if (sub == "CreateHealer") return create_healer_node(cat, tb, eff, b, depth);
    if (sub == "ApplyForce" && tb.ability_tree) return apply_force_node(cat, eff, b);
    if (sub == "Damage") return damage_node(cat, tb, eff, b);
    if (sub == "ApplyBehavior") return apply_behavior_node(cat, tb, eff, b, depth);
    if (sub == "UseCalldown") return use_calldown_node(cat, tb, eff, b, depth);
    if (sub == "DestroyPersistent") return destroy_persistent_node(cat, eff, b);
    if (sub == "CancelOrder") return cancel_order_node(cat, eff, b);
    if (sub == "TransferBehavior") return transfer_behavior_node(cat, eff, b);
    static const bool kMagazineOld = std::getenv("OMC_MAGAZINE_OLD") != nullptr;
    if (!kMagazineOld && sub == "UserData") return user_data_node(eff, b);
    if (!kMagazineOld && sub == "AddTrackedUnit") return add_tracked_unit_node(cat, eff, b);
    if (!kMagazineOld && (sub == "EnumMagazine" || sub == "ReleaseMagazine")) return magazine_node(cat, tb, sub, eff, b, depth);
    if (sub == "RemoveBehavior") return remove_behavior_node(cat, eff, b);
    if (sub == "ModifyUnit") return modify_unit_node(cat, tb, eff, b, depth);
    return -1;
}

}

int32_t build_effect(const data::Catalog& cat, const TreeBuild& tb, const std::string& effect_id, AbilityBuild& b) {
    const int32_t root = build_effect_rec(cat, tb, effect_id, b, 0);
    b.tree_root = root;
    return root;
}

int32_t build_effect(const data::Catalog& cat, const std::string& effect_id, AbilityBuild& b) {
    return build_effect(cat, TreeBuild{}, effect_id, b);
}

}
