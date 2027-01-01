#include "omc/data/catalog.hpp"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace omc::data {

using core::XmlNode;

std::vector<std::string> Catalog::morph_finish_autocast_off(const std::string& abil_id) const {
    std::vector<std::string> out;
    const Entry* e = find("CAbil", abil_id);
    if (!e || e->tag != "CAbilMorph") return out;
    std::vector<std::string> fins;
    for (const core::XmlNode& info : resolved("CAbil", abil_id)) {
        if (info.name != "InfoArray") continue;
        for (const core::XmlNode& sec : info.children) {
            if (sec.name != "SectionArray" || sec.attr_or("index", "") != "Abils") continue;
            for (const core::XmlNode& ea : sec.children)
                if (ea.name == "EffectArray" && ea.attr_or("index", "") == "Finish")
                    if (const std::string* v = ea.attr("value"); v && !v->empty()) fins.push_back(*v);
        }
    }
    for (const std::string& f : fins) {
        std::string beh = f;
        if (!find("CBehavior", beh)) {
            if (effect_subclass(f) != "ApplyBehavior") continue;
            beh = scalar("CEffect", f, "Behavior").value_or("");
            if (beh.empty() || !find("CBehavior", beh)) continue;
        }
        std::vector<std::string> effs = array_links("CBehavior", beh, "PeriodicEffectArray");
        for (const char* field : {"PeriodicEffect", "InitialEffect"})
            if (auto p = scalar("CBehavior", beh, field); p && !p->empty()) effs.push_back(*p);
        for (const std::string& eid : effs) {
            const Entry* ee = find("CEffect", eid);
            if (!ee || ee->tag != "CEffectIssueOrder") continue;
            bool set = false, on = false;
            for (const core::XmlNode& n : resolved("CEffect", eid)) {
                if (n.name != "CmdFlags") continue;
                const std::string idx = n.attr_or("index", "");
                const std::string v = n.attr_or("value", "1");
                const bool b = !v.empty() && v != "0";
                if (idx == "SetAutoCast") set = b;
                else if (idx == "SetAutoCastOn") on = b;
            }
            const std::string a = scalar("CEffect", eid, "Abil").value_or("");
            if (set && !on && !a.empty() && std::find(out.begin(), out.end(), a) == out.end()) out.push_back(a);
        }
    }
    return out;
}

std::optional<Catalog::MorphSpec> Catalog::morph_spec(const std::string& abil_id) const {
    return morph_spec(abil_id, MorphFieldFold());
}

std::vector<std::string> Catalog::next_forms(const std::string& unit_id) const {
    std::vector<std::string> out;
    for (const std::string& ability : array_links("CUnit", unit_id, "AbilArray"))
        if (const auto spec = ability.empty() ? std::nullopt : morph_spec(ability); spec) out.insert(out.end(), spec->chain.begin(), spec->chain.end());
    return out;
}

std::optional<Catalog::MorphSpec> Catalog::morph_spec(const std::string& abil_id, const MorphFieldFold& fold) const {
    const Entry* e = find("CAbil", abil_id);
    if (!e || (e->tag != "CAbilMorph" && e->tag != "CAbilMorphPlacement")) return std::nullopt;

    struct Section { std::string name; double delay = 0, dur = 0; };
    struct Stage { std::string unit; std::vector<Section> secs; Section actor{"Actor", 0, 0}; int slot = 0; double rd_min = 0, rd_max = 0; };
    std::vector<Stage> stages;
    std::string finish_effect;
    bool transient = false;
    int autopos = 0;
    std::vector<std::string> beh_on, beh_off;
    auto stage_at = [&](int slot) -> Stage& {
        if (slot < 0) slot = 0;
        if (slot > 65535) slot = 65535;
        if (int(stages.size()) <= slot) stages.resize(slot + 1);
        stages[slot].slot = slot;
        return stages[slot];
    };
    for (const XmlNode& info : resolved("CAbil", abil_id)) {
        if (info.name == "Flags" && info.attr_or("index", "") == "Transient") transient = info.attr_or("value", "0") != "0";
        if (info.name == "BehaviorOn" || info.name == "BehaviorOff") {
            const std::string v = info.attr_or("value", "");
            std::vector<std::string>& dst = info.name == "BehaviorOn" ? beh_on : beh_off;
            if (!v.empty() && std::find(dst.begin(), dst.end(), v) == dst.end()) dst.push_back(v);
        }
        if (info.name != "InfoArray") continue;
        const std::string* idxa = info.attr("index");
        Stage& st = stage_at(idxa ? std::atoi(idxa->c_str()) : autopos++);
        if (const std::string* u = info.attr("Unit"); u && !u->empty()) st.unit = *u;
        if (const std::string* v = info.attr("RandomDelayMin")) st.rd_min = std::atof(v->c_str());
        if (const std::string* v = info.attr("RandomDelayMax")) st.rd_max = std::atof(v->c_str());
        for (const XmlNode& c : info.children) {
            if (c.name != "RandomDelayMin" && c.name != "RandomDelayMax") continue;
            const std::string* v = c.attr("value");
            if (!v) continue;
            (c.name == "RandomDelayMin" ? st.rd_min : st.rd_max) = std::atof(v->c_str());
        }
        for (const XmlNode& sec : info.children) {
            if (sec.name != "SectionArray") continue;
            const std::string sname = sec.attr_or("index", "");
            for (const XmlNode& ef : sec.children)
                if (ef.name == "EffectArray" && ef.attr_or("index", "") == "Finish")
                    if (const std::string* v = ef.attr("value"); v && !v->empty()) finish_effect = *v;
            Section* slot = nullptr;
            if (sname == "Actor") slot = &st.actor;
            else
                for (Section& s : st.secs)
                    if (s.name == sname) { slot = &s; break; }
            if (!slot) { st.secs.push_back({sname, 0, 0}); slot = &st.secs.back(); }
            for (const XmlNode& d : sec.children) {
                if (d.name != "DurationArray") continue;
                const std::string* v = d.attr("value");
                const double val = v ? std::atof(v->c_str()) : 0.0;
                const std::string idx = d.attr_or("index", "");
                if (idx == "Delay") slot->delay = val;
                else if (idx == "Duration") slot->dur = val;
            }
        }
    }

    static const bool kDropRepeats = std::getenv("OMC_MORPH_REPEATED_STAGES") == nullptr;
    MorphSpec spec;
    const Stage* prev = nullptr;
    for (const Stage& st : stages) {
        if (st.unit.empty() || st.unit.find("##") != std::string::npos) continue;
        static const bool kSameUnitOne = std::getenv("OMC_MORPH_SAME_UNIT_STAGES") == nullptr;
        if (kDropRepeats && kSameUnitOne && prev && prev->unit == st.unit) continue;
        static const bool kChainOnce = std::getenv("OMC_MORPH_REPEATED_CHAIN") == nullptr;
        if (kDropRepeats && kChainOnce && std::find(spec.chain.begin(), spec.chain.end(), st.unit) != spec.chain.end()) continue;
        if (kDropRepeats && prev && prev->unit == st.unit && prev->secs.size() == st.secs.size()) {
            bool same = true;
            for (std::size_t k = 0; k < st.secs.size() && same; ++k)
                same = prev->secs[k].name == st.secs[k].name && prev->secs[k].delay == st.secs[k].delay && prev->secs[k].dur == st.secs[k].dur;
            if (same) continue;
        }
        prev = &st;
        auto timer = [&](const std::string& sec, const char* which, double v) {
            if (!fold) return v;
            const double f = fold("InfoArray[" + std::to_string(st.slot) + "].SectionArray[" + sec + "].DurationArray[" + which + "]", v);
            return f > 0.0 ? f : 0.0;
        };
        double stage_time = 0.0, order_stage = 0.0, abils_delay = 0.0, stats_end = 0.0;
        spec.stats_delay = 0.0;
        spec.collide_delay = 0.0;
        for (const Section& s : st.secs) {
            const double d = timer(s.name, "Delay", s.delay), du = timer(s.name, "Duration", s.dur);
            if (d + du > stage_time) stage_time = d + du;
            if (s.name == "Stats") {
                spec.stats_delay = d;
                stats_end = d + du;
            }
            if (s.name == "Collide") spec.collide_delay = d;
            if (s.name == "Abils") abils_delay = d;
        }
        order_stage = std::max(stage_time, timer("Actor", "Delay", st.actor.delay) + timer("Actor", "Duration", st.actor.dur));
        if (spec.chain.empty()) {
            spec.random_delay_min = st.rd_min;
            spec.random_delay_max = st.rd_max;
        }
        spec.stages.push_back({st.unit, spec.morph_time + abils_delay, spec.morph_time + std::max(abils_delay, stats_end)});
        spec.chain.push_back(st.unit);
        spec.morph_time += stage_time;
        spec.order_time += order_stage;
    }
    if (spec.chain.empty()) return std::nullopt;
    spec.target = spec.chain.back();
    spec.finish_effect = finish_effect;
    spec.transient = transient;
    spec.behavior_on = std::move(beh_on);
    spec.behavior_off = std::move(beh_off);
    return spec;
}

std::optional<Catalog::MergeSpec> Catalog::merge_spec(const std::string& abil_id) const {
    const Entry* e = find("CAbil", abil_id);
    if (!e || e->tag != "CAbilMerge") return std::nullopt;
    MergeSpec spec;
    for (const XmlNode& info : resolved("CAbil", abil_id)) {
        if (info.name != "Info") continue;
        if (const std::string* u = info.attr("Unit"); u && !u->empty()) spec.target = *u;
        if (const std::string* t = info.attr("Time")) spec.time = std::atof(t->c_str());
        for (const XmlNode& c : info.children) {
            if (c.name == "Unit") {
                if (const std::string* v = c.attr("value"); v && !v->empty()) spec.target = *v;
                else if (!c.text.empty()) spec.target = c.text;
            } else if (c.name == "Time") {
                if (const std::string* v = c.attr("value")) spec.time = std::atof(v->c_str());
                else if (!c.text.empty()) spec.time = std::atof(c.text.c_str());
            }
        }
    }
    if (spec.target.empty()) return std::nullopt;
    return spec;
}

std::pair<double, double> Catalog::morph_actor_section(const std::string& abil_id) const {
    for (const XmlNode& info : resolved("CAbil", abil_id)) {
        if (info.name != "InfoArray") continue;
        for (const XmlNode& sec : info.children) {
            if (sec.name != "SectionArray" || sec.attr_or("index", "") != "Actor") continue;
            double delay = 0.0, dur = 0.0;
            for (const XmlNode& d : sec.children) {
                if (d.name != "DurationArray") continue;
                const std::string* v = d.attr("value");
                const double val = v ? std::atof(v->c_str()) : 0.0;
                const std::string idx = d.attr_or("index", "");
                if (idx == "Delay") delay = val;
                else if (idx == "Duration") dur = val;
            }
            return {delay, dur};
        }
    }
    return {0.0, 0.0};
}

std::string Catalog::merge_ability(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* e = find("CAbil", ab);
        if (e && e->tag == "CAbilMerge") return ab;
    }
    return {};
}

std::string Catalog::burrow_ability(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* e = find("CAbil", ab);
        if (!e || e->tag != "CAbilMorph") continue;
        if (auto k = scalar("CAbil", ab, "ActorKey"); k && *k == "BurrowDown") return ab;
    }
    return {};
}

std::string Catalog::unburrow_ability(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* e = find("CAbil", ab);
        if (!e || e->tag != "CAbilMorph") continue;
        if (auto k = scalar("CAbil", ab, "ActorKey"); k && *k == "BurrowUp") return ab;
    }
    return {};
}

std::string Catalog::burrowed_variant(const std::string& unit_id) const {
    const std::string ab = burrow_ability(unit_id);
    if (ab.empty()) return {};
    if (auto ms = morph_spec(ab)) return ms->target;
    return {};
}

const std::string& Catalog::burrowed_form(const std::string& unit_id) const {
    auto it = burrowed_forms_.find(unit_id);
    if (it == burrowed_forms_.end()) {
        std::string v = burrowed_variant(unit_id);
        if (!v.empty() && !find("CUnit", v)) v.clear();
        it = burrowed_forms_.emplace(unit_id, std::move(v)).first;
    }
    return it->second.empty() ? unit_id : it->second;
}

std::optional<LiftSpec> Catalog::liftoff_spec(const std::string& abil_id) const {
    const Entry* e = find("CAbil", abil_id);
    if (!e || (e->tag != "CAbilMorph" && e->tag != "CAbilMorphPlacement")) return std::nullopt;
    LiftSpec s;
    bool any = false;
    for (const core::XmlNode& info : resolved("CAbil", abil_id)) {
        if (info.name != "InfoArray") continue;
        for (const core::XmlNode& sec : info.children) {
            if (sec.name != "SectionArray") continue;
            const std::string sname = sec.attr_or("index", "");
            double delay = 0, dur = 0;
            for (const core::XmlNode& d : sec.children) {
                if (d.name != "DurationArray") continue;
                const std::string* v = d.attr("value");
                const double val = v ? std::atof(v->c_str()) : 0.0;
                const std::string idx = d.attr_or("index", "");
                if (idx == "Delay") delay = val;
                else if (idx == "Duration") dur = val;
            }
            any = true;
            if (sname == "Actor") {
                s.actor = delay + dur;
                continue;
            }
            if (sname == "Mover") {
                s.rise_delay = delay;
                s.rise = dur;
            }
            if (delay + dur > s.lock) s.lock = delay + dur;
        }
    }
    if (!any) return std::nullopt;
    return s;
}

std::string Catalog::liftoff_ability(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* e = find("CAbil", ab);
        if (!e || e->tag != "CAbilMorph") continue;
        if (auto k = scalar("CAbil", ab, "ActorKey"); k && *k == "LiftOffLand") return ab;
    }
    return {};
}

std::string Catalog::land_ability(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* e = find("CAbil", ab);
        if (!e || e->tag != "CAbilMorphPlacement") continue;
        if (auto k = scalar("CAbil", ab, "ActorKey"); k && *k == "LiftOffLand") return ab;
    }
    return {};
}

std::string Catalog::landed_form(const std::string& unit_id) const {
    const std::string land = land_ability(unit_id);
    if (land.empty()) return {};
    const auto spec = morph_spec(land);
    return spec && spec->target != unit_id && liftoff_target(spec->target) == unit_id ? spec->target : std::string();
}

std::string Catalog::liftoff_target(const std::string& unit_id) const {
    const std::string ab = liftoff_ability(unit_id);
    if (ab.empty()) return {};
    for (const Entry* e = find("CAbil", ab); e;
         e = e->parent.empty() ? nullptr : find("CAbil", e->parent))
        if (const std::string* u = e->attr("unit"); u && !u->empty()) return *u;
    return {};
}

std::string Catalog::morph_button_ability(const std::string& unit_id, const std::string& face) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* e = find("CAbil", ab);
        if (!e || (e->tag != "CAbilMorph" && e->tag != "CAbilMorphPlacement")) continue;
        for (const core::XmlNode& n : resolved("CAbil", ab))
            if (n.name == "CmdButtonArray" && n.attr_or("index", "") == "Execute" &&
                n.attr_or("DefaultButtonFace", "") == face)
                return ab;
    }
    return {};
}

std::string Catalog::unit_toggled_weapon(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray"))
        for (const std::string& beh : array_links("CAbil", ab, "BehaviorArray")) {
            const std::string w = behavior_weapon_enable(beh);
            if (!w.empty() && weapon_disabled(w)) return w;
        }
    return {};
}

std::string Catalog::morph_finish_behavior(const std::string& abil_id) const {
    const Entry* e = find("CAbil", abil_id);
    if (!e || e->tag != "CAbilMorph") return {};
    std::string effect;
    for (const core::XmlNode& info : resolved("CAbil", abil_id)) {
        if (info.name != "InfoArray") continue;
        for (const core::XmlNode& sec : info.children) {
            if (sec.name != "SectionArray" || sec.attr_or("index", "") != "Abils") continue;
            for (const core::XmlNode& ea : sec.children)
                if (ea.name == "EffectArray" && ea.attr_or("index", "") == "Finish")
                    if (const std::string* v = ea.attr("value"))
                        if (!v->empty()) effect = *v;
        }
    }
    if (effect.empty()) return {};
    if (effect_subclass(effect) != "ApplyBehavior") return {};
    std::string beh = scalar("CEffect", effect, "Behavior").value_or("");
    if (beh.empty()) beh = effect;
    return find("CBehavior", beh) ? beh : std::string{};
}

MorphAbilityCost Catalog::morph_ability_cost(const std::string& abil_id) const {
    MorphAbilityCost out;
    for (const core::XmlNode& c : resolved("CAbil", abil_id)) {
        if (c.name != "Cost") continue;
        for (const core::XmlNode& r : c.children) {
            if (r.name != "Resource") continue;
            const std::string idx = r.attr_or("index", "");
            const std::string* v = r.attr("value");
            if (!v) continue;
            const int n = std::atoi(v->c_str());
            if (n < 0) continue;
            if (idx == "Minerals") { out.minerals = n; out.found = true; }
            else if (idx == "Vespene") { out.gas = n; out.found = true; }
        }
    }
    return out;
}

std::optional<std::string> Catalog::train_morph_unit(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* e = find("CAbil", ab);
        if (!e || e->tag != "CAbilTrain") continue;
        if (auto mu = scalar("CAbil", ab, "MorphUnit"); mu && !mu->empty()) return *mu;
    }
    return std::nullopt;
}

}
