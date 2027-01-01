#include "ability_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <unordered_map>
#include <utility>

#include "omc/rules/spawn.hpp"
#include "omc/core/env_once.hpp"
#include "omc/core/xml.hpp"
#include "omc/data/behavior_layers.hpp"
#include "omc/data/requirements.hpp"
#include "omc/sim/weapon.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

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

void read_queue_bonus(const data::Catalog& cat, const std::string& beh, sim::EffectNode& n) {
    if (beh == "ReactorQueue" || OMC_ENV_ONCE("OMC_BEHAVIOR_QUEUE_OLD")) return;
    for (const core::XmlNode& m : cat.resolved("CBehavior", beh)) {
        if (m.name != "Modification") continue;
        auto read = [&](const std::string& name, const std::string& value) {
            if (name == "QueueCount") n.beh_queue_count = std::atoi(value.c_str());
            if (name == "QueueSize") n.beh_queue_size = std::atoi(value.c_str());
        };
        for (const auto& a : m.attrs) read(a.first, a.second);
        for (const core::XmlNode& c : m.children) read(c.name, c.attr_or("value", ""));
    }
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
        if (const std::string c = read(dr, "Chance"); !c.empty() && std::strtod(c.c_str(), nullptr) != 1.0 && response_chance_old())
            return false;
        if (read(dr, "Location") == "Attacker" || !read(dr, "ValidatorArray").empty()) return false;
        if (const std::string f = read(dr, "TargetFilters"); f.find_first_not_of("-;,") != std::string::npos) return false;
    }
    return true;
}

std::vector<int32_t> add_tree(const data::Catalog& cat, sim::World& world, AbilityBuild& t) {
    for (const auto& sp : t.tree_spawns)
        if (sp.first >= 0 && sp.first < int32_t(t.tree.size()) && t.tree[std::size_t(sp.first)].spawn_proto < 0)
            t.tree[std::size_t(sp.first)].spawn_proto = world.add_spawn_proto(make_unit(cat, sp.second, 0));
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
        to_global(node.refresh);
        to_global(node.issue_effect);
        to_global(node.missile_interrupt);
        to_global(node.missile_launch);
        to_global(node.missile_launch_fx);
        for (sim::EffectRef& c : node.periodic_seq) to_global(c);
        remap[std::size_t(i)] = world.add_effect(std::move(node));
    }
    return remap;
}

double behavior_life_regen(const data::Catalog& cat, const std::string& beh) {
    double rate = 0.0;
    for (const core::XmlNode& m : cat.resolved("CBehavior", beh)) {
        if (m.name != "Modification") continue;
        for (const core::XmlNode& v : m.children)
            if (v.name == "VitalRegenArray" && v.attr_or("index", "") == "Life")
                rate = std::strtod(v.attr_or("value", "0").c_str(), nullptr);
    }
    return rate;
}

void add_owner_need(const data::Catalog& cat, const std::string& req, sim::EffectNode& n) {
    sim::ValidatorOp need;
    need.kind = sim::ValidatorOp::PlayerRequirement;
    need.requirement = req;
    need.on_caster = true;
    need.owner_need = data::eval_requirement(cat, req, "Use", data::TechState{}) ? 1 : 0;
    n.beh_disable_roots.push_back(std::uint16_t(n.beh_disable_ops.size()));
    n.beh_disable_ops.push_back(std::move(need));
}

void read_response_share(const data::Catalog& cat, const std::string& beh, sim::EffectNode& n,
                         std::vector<std::string>* gaps_out) {
    const data::Catalog::DamageResponse dmg = cat.behavior_damage_response(beh);
    if (dmg.fraction != 1.0 && !sim::innate_stats_old()) {
        if (plain_damage_response(cat, beh, dmg)) {
            n.beh_resp_fraction = sim::Fixed::from_double(dmg.fraction);
            if (!OMC_ENV_ONCE("OMC_SPELL_RESPONSE_OLD")) n.beh_resp_kinds = dmg.kinds;
        } else if (gaps_out) gaps_out->push_back("the damage fraction of " + beh + " depends on a condition");
    }
    if (dmg.modify_amount < 0.0 && !OMC_ENV_ONCE("OMC_INNATE_RESPONSE_AMOUNT_OLD")) {
        if (plain_damage_response(cat, beh, dmg)) {
            n.beh_resp_amount = sim::Fixed::from_double(dmg.modify_amount);
            n.beh_resp_kinds = dmg.kinds;
        } else if (gaps_out) {
            gaps_out->push_back("the damage reduction of " + beh + " depends on a condition");
        }
    }
}

sim::EffectRef innate_behavior_node(const data::Catalog& cat, sim::World& world, const std::string& beh,
                                    std::vector<std::string>* gaps_out = nullptr) {
    AbilityBuild t;
    t.full_tree = true;
    TreeBuild tb;
    tb.full_validators = true;
    tb.full_tolerated = &t.tolerated;
    sim::EffectNode n;
    n.kind = sim::EffectKind::ApplyBehavior;
    n.behavior_tag = behavior_id_hash(beh);
    n.beh_permanent = true;
    auto sub = [&](const std::string& eff) -> int32_t {
        if (eff.empty()) return -1;
        const std::size_t gaps = t.unbuilt.size();
        const int32_t k = build_effect_rec(cat, tb, eff, t, 1);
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
        const int r = compile_validator(cat, tb, vid, n.beh_disable_ops, 0, false);
        if (r >= 0) n.beh_disable_roots.push_back(std::uint16_t(r));
        else disable_built = false;
    }
    read_queue_bonus(cat, beh, n);
    n.beh_off_constructing = cat.behavior_buff_flag(beh, "DisableWhileUnderConstruction");
    if (!disable_built) {
        n.beh_disable_ops.clear();
        n.beh_disable_roots.clear();
        if (gaps_out) gaps_out->push_back("a DisableValidator of " + beh + " not built");
    }
    const std::string req = cat.scalar("CBehavior", beh, "Requirements").value_or("");
    const bool own_path = req.empty() || beh == "ReactorQueue" || cat.requires_off_creep(req);
    const bool needs_owner = !own_path && !OMC_ENV_ONCE("OMC_BEHAVIOR_REQ_OLD");
    if (needs_owner) add_owner_need(cat, req, n);
    n.beh_checks_lost = !disable_built || (!req.empty() && !needs_owner);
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
        n.beh_resp_chance = response_chance(dmg);
        static const bool kRespMinOld = std::getenv("OMC_RESP_MINIMUM_OLD") != nullptr;
        if (!kRespMinOld && dmg.present) {
            n.beh_resp_kinds = dmg.kinds;
            n.beh_resp_min = sim::Fixed::from_double(dmg.minimum);
            n.beh_resp_clamp_min = sim::Fixed::from_double(dmg.clamp_min);
            n.beh_resp_clamp_max = sim::Fixed::from_double(dmg.clamp_max);
        }
    }
    bool gated = (!req.empty() && !needs_owner) || innate_hand_path(cat, beh);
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
            const int r = compile_validator(cat, tb, vid, rv_ops, 0, false);
            if (r >= 0) rv_roots.push_back(std::uint16_t(r));
            else rv_built = false;
        }
        if (rv_built) {
            if (auto bb = cat.behavior_buff(beh)) {
                data::fold_modification_layers(cat, beh, *bb);
                fill_buff_fields(*bb, n);
                n.beh_cloak = bb->cloak;
                read_lasting_rates(cat, beh, n);
                if (needs_owner) n.beh_life_regen = sim::Fixed::from_double(behavior_life_regen(cat, beh));
                if (!sim::innate_stats_old()) {
                    n.beh_food = sim::Fixed::from_double(bb->food);
                    n.beh_life_max = sim::Fixed::from_double(bb->life_max_bonus);
                }
            }
            read_response_share(cat, beh, n, gaps_out);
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
        } else {
            n.beh_checks_lost = true;
            if (gaps_out) gaps_out->push_back("a RemoveValidator of " + beh + " not built");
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
    static const bool kInnateFramesOld = std::getenv("OMC_INNATE_FRAMES_OLD") != nullptr;
    if (!kInnateFramesOld)
        for (sim::EffectNode& fn : t.tree)
            if (fn.frame_tag != 0 && std::find(t.frame_refs.begin(), t.frame_refs.end(), fn.frame_tag) != t.frame_refs.end())
                fn.frame_saved = true;
    t.tree.push_back(std::move(n));
    return add_tree(cat, world, t).back();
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

sim::EffectRef effect_by_id(const data::Catalog& cat, sim::World& world, const std::string& effect_id,
                            std::vector<std::string>* gaps_out) {
    if (effect_id.empty() || !cat.find("CEffect", effect_id)) return sim::kNoEffect;
    AbilityBuild t;
    t.full_tree = true;
    TreeBuild tb;
    tb.full_validators = true;
    tb.full_tolerated = &t.tolerated;
    tb.until_destroyed = true;
    const int32_t root = build_effect(cat, tb, effect_id, t);
    if (root < 0 || !t.unbuilt.empty()) {
        if (gaps_out) *gaps_out = t.unbuilt;
        return sim::kNoEffect;
    }
    mark_growing_area(t);
    for (sim::EffectNode& fn : t.tree)
        if (std::find(t.frame_refs.begin(), t.frame_refs.end(), fn.frame_tag) != t.frame_refs.end()) fn.frame_saved = true;
    return add_tree(cat, world, t)[std::size_t(root)];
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

bool weapon_holds_channel(const data::Catalog& cat, const std::string& top) {
    static const bool kOld = std::getenv("OMC_WEAPON_CHANNEL_OLD") != nullptr;
    const auto channels = [&](const std::string& eff) { return cat.effect_subclass(eff) == "CreatePersistent" && cat.effect_flag_set(eff, "Channeled"); };
    if (kOld || !channels(top)) return false;
    const std::string next = cat.scalar("CEffect", top, "ExpireEffect").value_or("");
    return !next.empty() && channels(next) && cat.effect_flag_set(next, "PersistUntilDestroyed");
}

bool weapon_fields_old() {
    static const bool kOld = std::getenv("OMC_WEAPON_EFFECT_FIELDS_OLD") != nullptr;
    return kOld || campaign_tree_old();
}

sim::EffectRef weapon_field_tree(const data::Catalog& cat, sim::World& world, const std::string& weapon, std::vector<std::string>* gaps_out) {
    std::string top = cat.weapon_effect_id(weapon);
    const bool channel = weapon_holds_channel(cat, top);
    if (!channel && (weapon_fields_old() || !weapon_effect_fields(cat, top, 0))) return sim::kNoEffect;
    const bool flies = cat.effect_subclass(top) == "LaunchMissile";
    if (flies) top = cat.scalar("CEffect", top, "ImpactEffect").value_or("");
    AbilityBuild t;
    t.full_tree = true;
    TreeBuild tb;
    tb.ability_tree = tb.full_validators = true;
    tb.full_tolerated = &t.tolerated;
    tb.until_destroyed = channel;
    tb.weapon_tag = behavior_id_hash(weapon);
    tb.weapon_display = cat.weapon_damage_effect_id(weapon).value_or("");
    const int32_t built = build_effect_rec(cat, tb, top, t, 1);
    if (built < 0) t.unbuilt.push_back("effect " + top + " not built");
    if (!flies && cat.missile_speed(weapon)) t.unbuilt.push_back("missile inside the effects of " + weapon);
    if (!t.unbuilt.empty()) {
        if (gaps_out) gaps_out->insert(gaps_out->end(), t.unbuilt.begin(), t.unbuilt.end());
        return sim::kNoEffect;
    }
    mark_growing_area(t);
    const bool reaches = weapon_reaches_shielded(cat, weapon);
    for (sim::EffectNode& fn : t.tree) {
        fn.weapon_hold = channel;
        fn.reaches_shielded = reaches;
        if (std::find(t.frame_refs.begin(), t.frame_refs.end(), fn.frame_tag) != t.frame_refs.end()) fn.frame_saved = true;
    }
    sim::EffectNode root;
    root.kind = sim::EffectKind::Set;
    root.children = {built};
    t.tree.push_back(std::move(root));
    return add_tree(cat, world, t).back();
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
    if (!tree)
        if (const sim::EffectRef own = weapon_field_tree(cat, world, weapon, gaps_out); own >= 0) {
            if (whole) *whole = true;
            return own;
        }
    if (tree) effs.push_back(top);
    else weapon_side_behaviors(cat, top, 0, effs);
    if (effs.empty()) return -1;
    TreeBuild tb;
    tb.weapon_tree = tree;
    tb.effect_fields = !weapon_fields_old();
    tb.weapon_display = spine ? cat.scalar("CWeapon", weapon, "DisplayEffect").value_or("") : std::string();
    AbilityBuild t;
    t.full_tree = true;
    tb.full_validators = true;
    tb.full_tolerated = &t.tolerated;
    sim::EffectNode root;
    root.kind = sim::EffectKind::Set;
    for (const std::string& eff : effs) {
        const std::size_t gaps = t.unbuilt.size();
        const int32_t k = build_effect_rec(cat, tb, eff, t, 1);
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
    if (root.children.empty()) return -1;
    if (spine || escort)
        for (sim::EffectNode& fn : t.tree) {
            if (fn.frame_tag != 0 && std::find(t.frame_refs.begin(), t.frame_refs.end(), fn.frame_tag) != t.frame_refs.end())
                fn.frame_saved = true;
            if (fn.kind == sim::EffectKind::Damage)
                for (const sim::ValidatorOp& op : fn.validators)
                    if (op.kind == sim::ValidatorOp::NoMarker) fn.adds_marker = true;
        }
    t.tree.push_back(std::move(root));
    return add_tree(cat, world, t).back();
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

}
