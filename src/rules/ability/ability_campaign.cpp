#include "ability_internal.hpp"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <sstream>
#include <utility>

#include "omc/core/env_once.hpp"
#include "omc/core/xml.hpp"
#include "omc/sim/effect_shares.hpp"

namespace omc::app {

bool campaign_tree_old() { return OMC_ENV_ONCE("OMC_CAMPAIGN_ABILITY_TREE_OLD") != nullptr; }

bool response_chance_old() { return OMC_ENV_ONCE("OMC_RESP_CHANCE_OLD"); }

std::int32_t response_chance(const data::Catalog::DamageResponse& response) {
    if (response_chance_old()) return sim::kAlways;
    return std::clamp(sim::Fixed::from_double(response.chance).raw(), 0, sim::kAlways);
}

bool read_edge_shifts(const data::Catalog& cat, const std::string& eff, sim::EffectNode& n) {
    static const bool kOld = std::getenv("OMC_PERSIST_EDGE_OFFSET_OLD") != nullptr;
    if (kOld) return false;
    const auto shift = [&](const char* field) {
        const std::string text = cat.scalar("CEffect", eff, field).value_or("");
        const std::size_t comma = text.find(',');
        const double x = std::strtod(text.c_str(), nullptr);
        const double y = comma == std::string::npos ? 0.0 : std::strtod(text.c_str() + comma + 1, nullptr);
        return std::pair<Fixed, Fixed>(Fixed::from_double(-y), Fixed::from_double(-x));
    };
    n.persist_initial_shift = shift("InitialOffset");
    n.persist_expire_shift = shift("ExpireOffset");
    return sim::shifted(n.persist_initial_shift) || sim::shifted(n.persist_expire_shift);
}

bool weapon_effect_fields(const data::Catalog& cat, const std::string& eff, int depth) {
    if (depth > 12 || eff.empty() || !cat.find("CEffect", eff)) return false;
    const std::string sub = cat.effect_subclass(eff);
    const auto below = [&](const std::string& next) { return weapon_effect_fields(cat, next, depth + 1); };
    const auto named = [&](const char* field) { return below(cat.scalar("CEffect", eff, field).value_or("")); };
    if (sub == "Teleport") return !teleport_effect_old() && !cat.scalar("CEffect", eff, "TeleportEffect").value_or("").empty();
    if (sub == "LaunchMissile") return named("ImpactEffect");
    if (sub == "Set") {
        const std::vector<std::string> children = cat.effect_set_children(eff);
        return std::any_of(children.begin(), children.end(), below);
    }
    if (sub == "EnumArea") {
        if (std::getenv("OMC_SEARCH_MINIMUM_OLD") == nullptr && cat.scalar_num("CEffect", eff, "MinCount").value_or(0) > 1) return true;
        const auto area = cat.effect_enum_area(eff);
        return area && below(area->child);
    }
    if (sub != "CreatePersistent") return false;
    sim::EffectNode probe;
    if (read_edge_shifts(cat, eff, probe) || named("InitialEffect") || named("ExpireEffect")) return true;
    const std::vector<std::string> periodic = cat.array_links("CEffect", eff, "PeriodicEffectArray");
    return std::any_of(periodic.begin(), periodic.end(), below);
}

bool teleport_effect_old() {
    static const bool kOld = std::getenv("OMC_TELEPORT_EFFECT_OLD") != nullptr;
    return kOld;
}

static bool behavior_multiplier_old() {
    static const bool kOld = std::getenv("OMC_BEHAVIOR_MULTIPLIER_OLD") != nullptr;
    return kOld;
}

bool campaign_field(const std::string& name, const std::string& index, const std::string& value, sim::EffectNode* n) {
    if (campaign_tree_old()) return false;
    if (name == "ModifyFlags" && index == "Detected") {
        if (n) n->beh_detected = value == "1";
        return true;
    }
    const Fixed v = Fixed::from_double(std::strtod(value.c_str(), nullptr));
    Fixed sim::EffectNode::*slot = nullptr;
    if (index.empty() && name == "SightMaximum") slot = &sim::EffectNode::beh_sight_cap;
    else if (index.empty() && name == "TimeScale") slot = &sim::EffectNode::beh_time_scale;
    else if (index.empty() && name == "MoveSpeedMinimum") slot = &sim::EffectNode::beh_speed_floor;
    else if (index == "Shields" && name == "VitalMaxArray") slot = &sim::EffectNode::beh_shields_max;
    else if (index.empty() && name == "SightBonus") slot = &sim::EffectNode::beh_sight_bonus;
    else if (behavior_multiplier_old()) return false;
    else if (index.empty() && name == "EnergyCostMultiplier") slot = &sim::EffectNode::beh_energy_cost;
    else if (index == "Life" && name == "VitalRegenMultiplier") slot = &sim::EffectNode::beh_regen_life;
    else if (index == "Shields" && name == "VitalRegenMultiplier") slot = &sim::EffectNode::beh_regen_shields;
    else if (index == "Energy" && name == "VitalRegenMultiplier") slot = &sim::EffectNode::beh_regen_energy;
    if (!slot) return false;
    if (n && !value.empty()) n->*slot = v;
    return true;
}

void read_campaign_fields(const data::Catalog& cat, const std::string& beh, sim::EffectNode& n) {
    for (const core::XmlNode& m : cat.resolved("CBehavior", beh)) {
        if (m.name != "Modification") continue;
        for (const auto& a : m.attrs) campaign_field(a.first, "", a.second, &n);
        for (const core::XmlNode& g : m.children) campaign_field(g.name, g.attr_or("index", ""), g.attr_or("value", ""), &n);
    }
}

void read_lasting_rates(const data::Catalog& cat, const std::string& beh, sim::EffectNode& n) {
    if (OMC_ENV_ONCE("OMC_LASTING_RATE_OLD")) return;
    for (const core::XmlNode& m : cat.resolved("CBehavior", beh)) {
        if (m.name != "Modification") continue;
        for (const core::XmlNode& g : m.children) {
            const std::string index = g.attr_or("index", ""), value = g.attr_or("value", "");
            if (g.name != "RateMultiplierArray" || value.empty()) continue;
            const Fixed rate = Fixed::from_double(std::strtod(value.c_str(), nullptr));
            if (index == "Queueable") n.beh_queue_rate = rate;
            if (index == "Progress") n.beh_progress_rate = rate;
        }
    }
}

bool campaign_payload(const sim::EffectNode& n) {
    const Fixed one = Fixed::from_int(1);
    if (n.beh_energy_cost != one || n.beh_regen_life != one || n.beh_regen_shields != one || n.beh_regen_energy != one) return true;
    return n.force_by_amount || n.beh_speed_floor.raw() >= 0 || sim::leeches(n) || n.area_exclude != 0 || !n.area_exclude_frames.empty() || n.beh_detected || n.beh_shields_max.raw() != 0 || n.beh_sight_bonus.raw() != 0 || n.beh_sight_cap.raw() >= 0 || n.beh_time_scale.raw() != Fixed::from_int(1).raw();
}

bool damage_parts(const sim::EffectNode& n) {
    static const bool kOld = std::getenv("OMC_LONE_DAMAGE_OLD") != nullptr;
    if (kOld || n.kind != sim::EffectKind::Damage) return false;
    return n.area_ring_count > 0 || n.wpn_bonus_attr != 0 || n.shield_bonus.raw() != 0 || n.damage_kill || n.dmg_frac_cur_life.raw() != 0 ||
           n.dmg_frac_cur_shields.raw() != 0 || n.dmg_frac_max_life.raw() != 0 || n.dmg_frac_max_shields.raw() != 0 ||
           n.dmg_frac_max_energy.raw() != 0 || n.armor_reduction != sim::EffectNode().armor_reduction;
}

static bool field_search_old() { return OMC_ENV_ONCE("OMC_FIELD_SEARCH_OLD") != nullptr; }
static bool field_tree_old() { return OMC_ENV_ONCE("OMC_FIELD_TREE_OLD") != nullptr; }

static bool has_end(const sim::EffectNode& n) {
    return n.kind == sim::EffectKind::CreatePersistent && (n.expire >= 0 || n.final_effect >= 0) && !sim::persist_end_old();
}

static bool own_start(const AbilityBuild& t) {
    static const bool kOld = std::getenv("OMC_RAIN_START_OLD") != nullptr;
    const auto tag = [&](sim::EffectRef r) { return t.tree[std::size_t(r)].frame_tag; };
    return !kOld && std::any_of(t.tree.begin(), t.tree.end(), [&](const sim::EffectNode& n) {
        if (n.kind != sim::EffectKind::CreatePersistent || n.initial < 0) return false;
        if (n.periodic < 0 || tag(n.initial) == tag(n.periodic)) return n.periodic < 0;
        const sim::EffectNode& first = t.tree[std::size_t(n.initial)];
        return first.kind != sim::EffectKind::EnumArea || first.children.empty() || tag(first.children[0]) != tag(n.periodic) || first.radius.raw() != n.radius.raw();
    });
}

bool field_parts(const AbilityBuild& t) {
    if (own_start(t)) return true;
    if (std::any_of(t.tree.begin(), t.tree.end(), has_end)) return true;
    if (field_tree_old()) return false;
    return std::any_of(t.tree.begin(), t.tree.end(), [](const sim::EffectNode& n) {
        if (n.kind == sim::EffectKind::CreatePersistent) return !n.persist_offsets.empty() || !n.period_seq.empty() || (n.persist_channeled && !sim::channel_wait_old());
        if (n.kind == sim::EffectKind::EnumArea) return (n.search_max_count > 0 && !field_search_old()) || ((n.search_req_attr | n.search_exc_attr) & ~filter_attr_bit("Structure")) != 0 || (n.search_req_plane | n.search_exc_plane) != 0;
        return n.kind == sim::EffectKind::Damage && (n.wpn_bonus_attr != 0 || n.shield_bonus.raw() != 0 || n.damage_kill || sim::leeches(n) ||
                                                    n.dmg_frac_max_life.raw() != 0 || n.dmg_frac_max_shields.raw() != 0 || n.dmg_frac_max_energy.raw() != 0 ||
                                                    n.dmg_frac_cur_life.raw() != 0 || n.dmg_frac_cur_shields.raw() != 0);
    });
}

static bool buff_works(const data::Catalog& cat, const std::string& eff, std::vector<std::string>& seen) {
    if (std::find(seen.begin(), seen.end(), eff) != seen.end()) return false;
    seen.push_back(eff);
    if (cat.effect_subclass(eff) == "ApplyBehavior") {
        const auto rows = cat.resolved("CBehavior", cat.scalar("CEffect", eff, "Behavior").value_or(""));
        return std::any_of(rows.begin(), rows.end(), [](const core::XmlNode& m) {
            return m.name == "DamageResponse" || (m.name == "Modification" && (!m.attrs.empty() || !m.children.empty()));
        });
    }
    for (const core::XmlNode& f : cat.resolved("CEffect", eff))
        for (const char* key : {"value", "Effect"})
            if (const std::string* v = f.attr(key); v && !v->empty() && cat.find("CEffect", *v) && buff_works(cat, *v, seen)) return true;
    return false;
}

bool more_parts(const data::Catalog& cat, const std::string& eff, const AbilityBuild& t, const AbilityBuild& flat) {
    static const bool kOld = std::getenv("OMC_FIELD_PARTS_OLD") != nullptr;
    if (kOld) return false;
    std::vector<std::pair<sim::EffectKind, std::uint32_t>> seen;
    for (const sim::EffectNode& n : t.tree) {
        if (n.kind == sim::EffectKind::Set || n.kind == sim::EffectKind::EnumArea || n.kind == sim::EffectKind::CreatePersistent) continue;
        if (std::find(seen.begin(), seen.end(), std::make_pair(n.kind, n.frame_tag)) == seen.end()) seen.emplace_back(n.kind, n.frame_tag);
    }
    for (const auto& [kind, tag] : seen) {
        const auto same = [kind = kind](const auto& n) { return n.kind == kind; };
        if (std::count_if(seen.begin(), seen.end(), [kind = kind](const auto& n) { return n.first == kind; }) > std::count_if(flat.tree.begin(), flat.tree.end(), same)) return true;
    }
    std::vector<std::string> walked;
    return buff_works(cat, eff, walked);
}

static bool picks_or_rings(const data::Catalog& cat, const std::string& search) {
    if (field_search_old()) return false;
    int rows = 0;
    bool picks = cat.scalar_num("CEffect", search, "MaxCount").value_or(0) > 0;
    for (const core::XmlNode& a : cat.resolved("CEffect", search)) {
        if (a.name != "AreaArray") continue;
        rows += a.attr("index") == nullptr;
        picks = picks || std::atoi(a.attr_or("MaxCount", "0").c_str()) > 0;
    }
    return picks || rows > 1;
}

bool field_filters(const data::Catalog& cat, const std::string& eff) {
    if (field_tree_old()) return false;
    for (const std::string& search : cat.array_links("CEffect", eff, "PeriodicEffectArray")) {
        if (cat.effect_subclass(search) != "EnumArea") continue;
        if (picks_or_rings(cat, search)) return true;
        std::string words = cat.scalar("CEffect", search, "SearchFilters").value_or("");
        std::replace(words.begin(), words.end(), ';', ',');
        std::istringstream in(words);
        for (std::string word; std::getline(in, word, ',');)
            if (word == "Ground" || word == "Air" || (word != "Structure" && filter_attr_bit(word) != 0)) return true;
    }
    return false;
}

bool campaign_tree(const AbilityBuild& b) {
    static const bool kOld = std::getenv("OMC_ROOT_TREE_OLD") != nullptr;
    if (kOld) return false;
    return b.campaign_part || std::any_of(b.tree.begin(), b.tree.end(), [](const sim::EffectNode& n) {
        if ((n.search_req_attr | n.search_exc_attr) != 0 || (n.search_req_plane | n.search_exc_plane) != 0) return true;
        return campaign_payload(n) || n.area_on_unit || n.dmg_frac_max_life.raw() != 0 || n.dmg_frac_max_shields.raw() != 0 ||
               n.dmg_frac_max_energy.raw() != 0;
    });
}

bool read_area_excludes(const data::Catalog& cat, const std::string& eff, sim::EffectNode& n, AbilityBuild& b) {
    if (campaign_tree_old()) return false;
    std::vector<std::pair<std::string, std::string>> rows;
    for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
        if (f.name != "ExcludeArray") continue;
        const std::string ix = f.attr_or("index", "");
        const std::size_t at = ix.empty() ? rows.size() : std::size_t(std::strtoul(ix.c_str(), nullptr, 10));
        if (f.attr_or("removed", "") == "1") {
            if (at < rows.size()) rows.erase(rows.begin() + long(at));
            continue;
        }
        if (at > rows.size()) return false;
        if (at == rows.size()) rows.emplace_back();
        if (const std::string* v = f.attr("Value")) rows[at].first = *v;
        if (const std::string* v = f.attr("Effect")) rows[at].second = *v;
    }
    for (const auto& [who, frame] : rows) {
        if (who == "Outer") continue;
        const bool target = who.empty() || who == "Target" || who == "TargetUnit";
        if (!frame.empty()) {
            if (!target) return false;
            n.area_exclude_frames.push_back(behavior_id_hash(frame));
            b.frame_refs.push_back(n.area_exclude_frames.back());
        } else if (target) {
            n.area_exclude |= sim::kExcludeTarget;
        } else if (who == "Source" || who == "SourceUnit") {
            n.area_exclude |= sim::kExcludeSource;
        } else if (who == "Caster" || who == "CasterUnit") {
            n.area_exclude |= sim::kExcludeCaster;
        } else {
            return false;
        }
    }
    n.area_at_point = effect_cap_value(cat, eff, "ImpactLocation") == "TargetPoint";
    return true;
}

bool read_leech(const std::string& vital, double part, sim::EffectNode& n) {
    if (campaign_tree_old() || part < 0) return false;
    Fixed* slot = vital == "Life" ? &n.leech_life : vital == "Shields" ? &n.leech_shields : vital == "Energy" ? &n.leech_energy : nullptr;
    if (slot) *slot = Fixed::from_double(part);
    return slot != nullptr;
}

bool impact_frame(const std::string& sub, const std::string& field, const std::string& value, const std::string& frame,
                  sim::EffectNode& n, AbilityBuild& b) {
    if (campaign_tree_old()) return false;
    const bool point = value == "TargetPoint";
    if (sub == "ApplyForce" && field == "WhichLocation" && point) {
        n.ctx_frame = behavior_id_hash(frame);
        n.ctx_frame_point = true;
        b.frame_refs.push_back(n.ctx_frame);
        return true;
    }
    if (field != "ImpactLocation") return false;
    if (!point && !value.empty() && value != "TargetUnit") return false;
    if (sub == "LaunchMissile" ? n.kind != sim::EffectKind::LaunchMissile || n.missile_launch_loc > 1 : sub != "Damage") return false;
    n.ctx_frame = behavior_id_hash(frame);
    n.ctx_frame_point = point;
    b.frame_refs.push_back(n.ctx_frame);
    return true;
}

void keep_frames(const AbilityBuild& b, std::size_t first, sim::EffectNode& n) {
    for (std::size_t k = first; k < b.tree.size(); ++k) {
        const sim::EffectNode& t = b.tree[k];
        if (!t.area_exclude_frames.empty() || t.ctx_frame_point ||
            (t.kind == sim::EffectKind::LaunchMissile && t.ctx_frame != 0))
            n.persist_keeps_frames = true;
    }
}

int32_t apply_force_node(const data::Catalog& cat, const std::string& eff, AbilityBuild& b) {
    sim::EffectNode n;
    n.kind = sim::EffectKind::Force;
    n.force_by_amount = true;
    n.amount = Fixed::from_double(cat.scalar_num("CEffect", eff, "Amount").value_or(0));
    static const char* const kKnown[] = {"Amount", "WhichUnit", "WhichLocation", "ValidatorArray", "EditorCategories"};
    for (const core::XmlNode& f : cat.resolved("CEffect", eff))
        if (std::find(std::begin(kKnown), std::end(kKnown), f.name) == std::end(kKnown))
            b.unbuilt.push_back("Force " + f.name + " on " + eff);
    const std::string who = effect_cap_value(cat, eff, "WhichUnit"), from = effect_cap_value(cat, eff, "WhichLocation");
    if (!who.empty() && who != "Target" && who != "TargetUnit") b.unbuilt.push_back("Force WhichUnit " + who + " on " + eff);
    n.force_from_source = from.rfind("Caster", 0) == 0 || from.rfind("Source", 0) == 0;
    if (!from.empty() && from != "TargetPoint" && !n.force_from_source)
        b.unbuilt.push_back("Force WhichLocation " + from + " on " + eff);
    b.tree.push_back(std::move(n));
    return int32_t(b.tree.size()) - 1;
}

int32_t nothing_node(AbilityBuild& b) {
    sim::EffectNode n;
    n.kind = sim::EffectKind::Set;
    b.tree.push_back(std::move(n));
    return int32_t(b.tree.size()) - 1;
}

bool effect_without_data(const data::Catalog& cat, const std::string& eff) {
    return !campaign_tree_old() && eff.find("##") == std::string::npos && !cat.find("CEffect", eff);
}

bool search_without_child(const data::Catalog& cat, const std::string& eff) {
    if (campaign_tree_old()) return false;
    for (const core::XmlNode& a : cat.resolved("CEffect", eff)) {
        if (a.name != "AreaArray" || a.attr_or("removed", "0") != "0") continue;
        if (!a.attr_or("Effect", "").empty()) return false;
        for (const core::XmlNode& c : a.children)
            if (c.name == "Effect") return false;
    }
    return true;
}

void read_period_steps(const data::Catalog& cat, const std::string& eff, sim::EffectNode& n, AbilityBuild& b) {
    if (!n.period_seq.empty() || n.periodic < 0 || OMC_ENV_ONCE("OMC_PERIOD_STEPS_OLD")) return;
    std::vector<Fixed> steps;
    for (const std::string& p : cat.array_links("CEffect", eff, "PeriodicPeriodArray"))
        steps.push_back(Fixed::from_double(std::strtod(p.c_str(), nullptr)));
    if (steps.empty() || std::all_of(steps.begin(), steps.end(), [&](Fixed p) { return p.raw() == steps[0].raw(); })) return;
    b.campaign_part = true;
    n.period_seq = std::move(steps);
    n.period = n.period_seq.front();
    n.persist_wait_first = n.persist_wait_first || n.initial < 0;
}

void read_death_response(const data::Catalog& cat, const TreeBuild& tb, const std::string& beh, sim::EffectNode& n, AbilityBuild& b,
                         int depth) {
    if (OMC_ENV_ONCE("OMC_APPLIED_DEATH_OLD")) return;
    const data::Catalog::DeathResponse dr = cat.behavior_death_response(beh);
    if (!dr.present || dr.effect.empty()) return;
    if (dr.chance < 1.0) {
        b.tolerated.push_back("Behavior " + beh + " DeathResponse with a chance");
        return;
    }
    n.death_resp = build_effect_rec(cat, tb, dr.effect, b, depth + 1);
    b.campaign_part = b.campaign_part || n.death_resp >= 0;
    for (const std::string& ty : dr.off_types)
        for (std::uint8_t c = 0; c < std::size(sim::kDeathKindNames); ++c)
            if (ty == sim::kDeathKindNames[c]) n.death_resp_off |= std::uint16_t(1u << c);
}

}
