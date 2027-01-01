#include "catalog_walk.hpp"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

namespace omc::data {

std::vector<std::string> Catalog::walk_effect_set(const std::string& start) const {
    std::vector<std::string> out;
    if (start.empty()) return out;
    std::vector<std::string> stack{start};
    out.reserve(8);
    auto seen = [&out](const std::string& s) {
        for (const std::string& o : out) if (o == s) return true;
        return false;
    };
    while (!stack.empty()) {
        std::string cur = stack.back();
        stack.pop_back();
        if (seen(cur)) continue;
        out.push_back(cur);
        const Entry* e = find("CEffect", cur);
        if (e && e->tag == "CEffectSet")
            for (const std::string& c : array_links("CEffect", cur, "EffectArray"))
                if (!c.empty() && !seen(c)) stack.push_back(c);
    }
    return out;
}

PhaseShiftSpec Catalog::phase_shift_spec(const std::string& abil_id) const {
    const Entry* ae = find("CAbil", abil_id);
    if (!ae || ae->tag != "CAbilEffectTarget") return {};
    const std::string root = scalar("CAbil", abil_id, "Effect").value_or("");
    if (root.empty()) return {};
    std::string shade, spawn_eff;
    for (const std::string& eid : walk_effect_set(root)) {
        const Entry* ee = find("CEffect", eid);
        if (ee && ee->tag == "CEffectCreateUnit") {
            shade = scalar("CEffect", eid, "SpawnUnit").value_or("");
            spawn_eff = scalar("CEffect", eid, "SpawnEffect").value_or("");
            break;
        }
    }
    if (shade.empty() || spawn_eff.empty()) return {};
    PhaseShiftSpec spec;
    spec.shade = shade;
    for (const std::string& eid : walk_effect_set(root)) {
        const Entry* ee = find("CEffect", eid);
        if (!ee || ee->tag != "CEffectApplyBehavior") continue;
        std::string who;
        for (const core::XmlNode& k : resolved("CEffect", eid))
            if (k.name == "WhichUnit")
                if (const std::string* v = k.attr("Value") ? k.attr("Value") : k.attr("value")) who = *v;
        if (who != "Caster") continue;
        spec.caster_behavior = scalar("CEffect", eid, "Behavior").value_or("");
        spec.caster_duration = scalar_num("CBehavior", spec.caster_behavior, "Duration").value_or(0);
        break;
    }
    for (const std::string& eid : walk_effect_set(spawn_eff)) {
        const Entry* ee = find("CEffect", eid);
        if (!ee || ee->tag != "CEffectApplyBehavior") continue;
        const std::string beh = scalar("CEffect", eid, "Behavior").value_or("");
        if (beh.empty()) continue;
        auto dur = scalar_num("CBehavior", beh, "Duration");
        const std::string expire = scalar("CBehavior", beh, "ExpireEffect").value_or("");
        if (!dur || *dur <= 0 || expire.empty()) continue;
        for (const std::string& teid : walk_effect_set(expire)) {
            const Entry* te = find("CEffect", teid);
            if (!te || te->tag != "CEffectTeleport") continue;
            spec.found = true;
            spec.duration = *dur;
            for (const std::string& vid : array_links("CBehavior", beh, "RemoveValidatorArray")) {
                const Entry* ve = find("CValidator", vid);
                if (ve && ve->tag == "CValidatorUnitCompareBehaviorCount")
                    spec.cancel_behavior = scalar("CValidator", vid, "Behavior").value_or("");
                if (!spec.cancel_behavior.empty()) break;
            }
            return spec;
        }
    }
    return {};
}

PhaseShiftInfo Catalog::phase_shift_ability(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        if (auto ps = phase_shift_spec(ab); ps.found) return {true, ab, ps.shade, ps.duration};
    }
    return {};
}

MassRecallInfo Catalog::mass_recall_ability(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* ae = find("CAbil", ab);
        if (!ae || ae->tag != "CAbilEffectTarget") continue;
        const std::string root = scalar("CAbil", ab, "Effect").value_or("");
        if (root.empty()) continue;
        double radius = 0;
        bool has_teleport = false;
        std::vector<std::string> stack{root}, seen;
        seen.reserve(16);
        auto mark = [&seen](const std::string& s) {
            for (const std::string& o : seen)
                if (o == s) return true;
            seen.push_back(s);
            return false;
        };
        while (!stack.empty() && seen.size() < 64) {
            const std::string cur = stack.back();
            stack.pop_back();
            if (cur.empty() || mark(cur)) continue;
            const Entry* e = find("CEffect", cur);
            if (!e) continue;
            if (e->tag == "CEffectTeleport") {
                has_teleport = true;
            } else if (e->tag == "CEffectSet") {
                for (const std::string& c : array_links("CEffect", cur, "EffectArray"))
                    if (!c.empty()) stack.push_back(c);
            } else if (e->tag == "CEffectEnumArea") {
                std::string applied;
                for (const core::XmlNode& n : resolved("CEffect", cur))
                    if (n.name == "AreaArray") {
                        if (radius <= 0)
                            if (const std::string* r = n.attr("Radius"))
                                radius = std::strtod(r->c_str(), nullptr);
                        if (const std::string* a = n.attr("Effect")) applied = *a;
                        break;
                    }
                if (!applied.empty()) stack.push_back(applied);
            } else if (e->tag == "CEffectApplyBehavior") {
                const std::string beh = scalar("CEffect", cur, "Behavior").value_or("");
                if (!beh.empty())
                    for (const char* k : {"ExpireEffect", "FinalEffect", "PeriodicEffect"}) {
                        const std::string nx = scalar("CBehavior", beh, k).value_or("");
                        if (!nx.empty()) stack.push_back(nx);
                    }
            }
        }
        if (radius > 0 && has_teleport) return {true, ab, radius};
    }
    return {};
}

std::optional<RecallSpec> Catalog::recall_spec(const std::string& abil_id) const {
    const Entry* ae = find("CAbil", abil_id);
    if (!ae || ae->tag != "CAbilEffectTarget") return std::nullopt;
    const std::string root = scalar("CAbil", abil_id, "Effect").value_or("");
    if (root.empty() || effect_subclass(root) != "EnumArea") return std::nullopt;
    auto ea = effect_enum_area(root);
    if (!ea || ea->radius <= 0) return std::nullopt;
    bool has_teleport = false;
    struct Step {
        std::string id;
        double delay = 0;
        std::string hold;
    };
    RecallSpec spec{root, ea->radius, 0.0, {}};
    std::vector<Step> stack{Step{root, 0.0, {}}};
    std::vector<std::string> seen;
    seen.reserve(16);
    auto mark = [&seen](const std::string& s) {
        for (const std::string& o : seen)
            if (o == s) return true;
        seen.push_back(s);
        return false;
    };
    while (!stack.empty() && seen.size() < 64) {
        const Step cur = stack.back();
        stack.pop_back();
        if (cur.id.empty() || mark(cur.id)) continue;
        const Entry* e = find("CEffect", cur.id);
        if (!e) continue;
        if (e->tag == "CEffectTeleport") {
            if (!has_teleport || cur.delay > spec.delay) {
                spec.delay = cur.delay;
                spec.hold_behavior = cur.hold;
            }
            has_teleport = true;
        } else if (e->tag == "CEffectSet") {
            for (const std::string& c : array_links("CEffect", cur.id, "EffectArray"))
                if (!c.empty()) stack.push_back(Step{c, cur.delay, cur.hold});
        } else if (e->tag == "CEffectEnumArea") {
            for (const core::XmlNode& n : resolved("CEffect", cur.id))
                if (n.name == "AreaArray") {
                    if (const std::string* a = n.attr("Effect")) {
                        if (!a->empty()) stack.push_back(Step{*a, cur.delay, cur.hold});
                    }
                    break;
                }
        } else if (e->tag == "CEffectApplyBehavior") {
            const std::string beh = scalar("CEffect", cur.id, "Behavior").value_or("");
            if (!beh.empty()) {
                const double dur = scalar_num("CBehavior", beh, "Duration").value_or(0.0);
                for (const char* k : {"ExpireEffect", "FinalEffect", "PeriodicEffect"}) {
                    const std::string nx = scalar("CBehavior", beh, k).value_or("");
                    if (nx.empty()) continue;
                    if (std::string(k) == "ExpireEffect" && dur > 0)
                        stack.push_back(Step{nx, cur.delay + dur, beh});
                    else
                        stack.push_back(Step{nx, cur.delay, cur.hold});
                }
            }
        }
    }
    if (!has_teleport) return std::nullopt;
    return spec;
}

bool Catalog::persistent_applies_stun(const std::string& root) const {
    std::vector<std::string> starts;
    if (auto s = scalar("CEffect", root, "InitialEffect"); s && !s->empty()) starts.push_back(*s);
    for (const core::XmlNode& c : resolved("CEffect", root))
        if (c.name == "PeriodicEffectArray") {
            std::string v = c.attr_or("value", "");
            if (v.empty()) v = c.attr_or("Link", "");
            if (!v.empty()) starts.push_back(v);
        }
    for (const std::string& st : starts)
        for (const std::string& eid : walk_effect_set(st)) {
            const Entry* ee = find("CEffect", eid);
            if (!ee || ee->tag != "CEffectApplyBehavior") continue;
            const std::string beh = scalar("CEffect", eid, "Behavior").value_or("");
            if (!beh.empty() && behavior_has_state(beh, "Stun")) return true;
        }
    return false;
}

AirLift Catalog::persistent_airlift(const std::string& root) const {
    std::vector<std::string> starts;
    if (auto s = scalar("CEffect", root, "InitialEffect"); s && !s->empty()) starts.push_back(*s);
    for (const core::XmlNode& c : resolved("CEffect", root))
        if (c.name == "PeriodicEffectArray") {
            std::string v = c.attr_or("value", "");
            if (v.empty()) v = c.attr_or("Link", "");
            if (!v.empty()) starts.push_back(v);
        }
    for (const std::string& st : starts)
        for (const std::string& eid : walk_effect_set(st)) {
            const Entry* ee = find("CEffect", eid);
            if (!ee || ee->tag != "CEffectApplyBehavior") continue;
            const std::string beh = scalar("CEffect", eid, "Behavior").value_or("");
            if (beh.empty() || !behavior_raises_air(beh)) continue;
            AirLift r;
            for (const core::XmlNode& m : resolved("CBehavior", beh)) {
                if (m.name != "Modification") continue;
                if (const std::string* h = m.attr("Height")) r.height = std::atof(h->c_str());
                for (const core::XmlNode& s : m.children) {
                    if (s.name == "Height") r.height = std::atof(s.attr_or("value", "0").c_str());
                    if (s.name != "HeightTime") continue;
                    const std::string idx = s.attr_or("index", "");
                    const double v = std::atof(s.attr_or("value", "0").c_str());
                    if (idx == "Start") r.up = v;
                    else if (idx == "Stop") r.down = v;
                }
            }
            if (r.height > 0) return r;
        }
    return AirLift{};
}

bool Catalog::persistent_applies_airlift(const std::string& root) const {
    std::vector<std::string> starts;
    if (auto s = scalar("CEffect", root, "InitialEffect"); s && !s->empty()) starts.push_back(*s);
    for (const core::XmlNode& c : resolved("CEffect", root))
        if (c.name == "PeriodicEffectArray") {
            std::string v = c.attr_or("value", "");
            if (v.empty()) v = c.attr_or("Link", "");
            if (!v.empty()) starts.push_back(v);
        }
    for (const std::string& st : starts)
        for (const std::string& eid : walk_effect_set(st)) {
            const Entry* ee = find("CEffect", eid);
            if (!ee || ee->tag != "CEffectApplyBehavior") continue;
            const std::string beh = scalar("CEffect", eid, "Behavior").value_or("");
            if (!beh.empty() && behavior_raises_air(beh)) return true;
        }
    return false;
}

RevelationInfo Catalog::reveal_ability(const std::string& abil_id) const {
    if (abil_id.empty() || !find("CAbil", abil_id)) return {};
    const std::string root = cabil_effect_link(abil_id);
    if (root.empty()) return {};
    {
        double area_radius = 0, reveal_radius = 0, reveal_dur = 0;
        bool has_reveal = false, detect = false;
        std::vector<std::string> stack{root}, seen;
        seen.reserve(16);
        auto mark = [&seen](const std::string& s) {
            for (const std::string& o : seen)
                if (o == s) return true;
            seen.push_back(s);
            return false;
        };
        while (!stack.empty() && seen.size() < 128) {
            const std::string cur = stack.back();
            stack.pop_back();
            if (cur.empty() || mark(cur)) continue;
            const Entry* e = find("CEffect", cur);
            if (!e) continue;
            if (e->tag == "CEffectCreatePersistent") {
                if (auto rr = scalar_num("CEffect", cur, "RevealRadius"); rr && *rr > 0) {
                    has_reveal = true;
                    reveal_radius = *rr;
                    if (auto ed = scalar_num("CEffect", cur, "ExpireDelay")) reveal_dur = *ed;
                    for (const core::XmlNode& rf : resolved("CEffect", cur))
                        if (rf.name == "RevealFlags" && rf.attr_or("index", "") == "Detect")
                            detect = rf.attr_or("value", "1") != "0";
                }
                if (auto s = scalar("CEffect", cur, "InitialEffect"); s && !s->empty()) stack.push_back(*s);
            } else if (e->tag == "CEffectSet") {
                for (const std::string& c : array_links("CEffect", cur, "EffectArray"))
                    if (!c.empty()) stack.push_back(c);
            } else if (e->tag == "CEffectEnumArea") {
                std::string applied;
                for (const core::XmlNode& n : resolved("CEffect", cur))
                    if (n.name == "AreaArray") {
                        if (area_radius <= 0)
                            if (const std::string* r = n.attr("Radius"))
                                area_radius = std::strtod(r->c_str(), nullptr);
                        if (const std::string* a = n.attr("Effect")) applied = *a;
                        break;
                    }
                if (!applied.empty()) stack.push_back(applied);
            } else if (e->tag == "CEffectApplyBehavior") {
                const std::string beh = scalar("CEffect", cur, "Behavior").value_or("");
                if (!beh.empty())
                    for (const char* k : {"InitialEffect", "FinalEffect", "ExpireEffect", "PeriodicEffect"}) {
                        const std::string nx = scalar("CBehavior", beh, k).value_or("");
                        if (!nx.empty()) stack.push_back(nx);
                    }
            }
        }
        if (has_reveal && reveal_dur > 0)
            return {true, abil_id, area_radius, reveal_radius, reveal_dur, detect};
    }
    return {};
}

RevelationInfo Catalog::oracle_revelation_ability(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* ae = find("CAbil", ab);
        if (!ae || ae->tag != "CAbilEffectTarget") continue;
        RevelationInfo r = reveal_ability(ab);
        if (r.found && r.search_radius > 0) return r;
    }
    return {};
}

GravitonBeamInfo Catalog::graviton_beam_ability(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* ae = find("CAbil", ab);
        if (!ae || ae->tag != "CAbilEffectTarget") continue;
        std::string root = scalar("CAbil", ab, "Effect").value_or("");
        if (root.empty()) root = ab;
        const Entry* re = find("CEffect", root);
        if (!re || re->tag != "CEffectCreatePersistent") continue;
        if (!effect_flag_set(root, "Channeled")) continue;
        auto pc = scalar_num("CEffect", root, "PeriodCount");
        auto pp = scalar_num("CEffect", root, "PeriodicPeriodArray");
        if (!pc || !pp || *pc <= 0 || *pp <= 0) continue;
        if (!persistent_applies_stun(root)) continue;
        return {true, ab, (*pc) * (*pp)};
    }
    return {};
}

std::optional<double> Catalog::yankback_mover_flighttime(const std::string& mover_id) const {
    if (mover_id.empty()) return std::nullopt;
    bool restore_height = false;
    std::optional<double> flight;
    for (const core::XmlNode& n : resolved("CMover", mover_id)) {
        if (n.name == "Flags" && n.attr_or("index", "") == "RestoreHeight" &&
            n.attr_or("value", "0") != "0")
            restore_height = true;
        if (n.name == "MotionPhases")
            for (const core::XmlNode& c : n.children)
                if (c.name == "FlightTime")
                    if (const std::string* v = c.attr("value"); v && !v->empty()) {
                        const double d = std::strtod(v->c_str(), nullptr);
                        if (d > 0) flight = d;
                    }
    }
    return (restore_height && flight) ? flight : std::nullopt;
}

std::optional<double> Catalog::yank_pull_of_ability(const std::string& ab) const {
    std::string root = scalar("CAbil", ab, "Effect").value_or("");
    if (root.empty()) root = ab;
    std::optional<double> pull;
    std::vector<std::string> stack{root}, seen;
    auto seen_before = [&seen](const std::string& s) {
        for (const std::string& o : seen) if (o == s) return true;
        return false;
    };
    while (!stack.empty() && seen.size() < 256) {
        const std::string cur = stack.back();
        stack.pop_back();
        if (cur.empty() || seen_before(cur)) continue;
        seen.push_back(cur);
        const Entry* ee = find("CEffect", cur);
        if (!ee) continue;
        if (ee->tag == "CEffectLaunchMissile") {
            std::string mover;
            for (const core::XmlNode& n : resolved("CEffect", cur))
                if (n.name == "Movers") {
                    std::string m = n.attr_or("Link", "");
                    if (m.empty()) m = n.attr_or("value", "");
                    if (!m.empty()) mover = m;
                }
            if (auto ft = yankback_mover_flighttime(mover)) { pull = ft; break; }
        }
        for (const core::XmlNode& n : resolved("CEffect", cur)) {
            std::string id;
            if (n.name == "EffectArray" || n.name == "PeriodicEffectArray") {
                id = n.attr_or("value", "");
                if (id.empty()) id = n.attr_or("Link", "");
            } else if (n.name == "CaseArray") {
                id = n.attr_or("Effect", "");
            } else if (n.name == "CaseDefault" || n.name == "Effect" || n.name == "SpawnEffect" ||
                       n.name == "ImpactEffect" || n.name == "FinishEffect" ||
                       n.name == "InitialEffect") {
                id = n.attr_or("value", "");
                if (id.empty()) id = n.attr_or("Effect", "");
            }
            if (!id.empty() && !seen_before(id)) stack.push_back(id);
        }
    }
    return pull;
}

AbductInfo Catalog::abduct_ability(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* ae = find("CAbil", ab);
        if (!ae || ae->tag != "CAbilEffectTarget") continue;
        auto pull = yank_pull_of_ability(ab);
        if (!pull || *pull <= 0) continue;
        const double range = scalar_num("CAbil", ab, "Range").value_or(0.0);
        return {true, ab, *pull, range};
    }
    return {};
}

std::optional<double> Catalog::abduct_pull_time(const std::string& abil_id) const {
    const Entry* ae = find("CAbil", abil_id);
    if (!ae || ae->tag != "CAbilEffectTarget") return std::nullopt;
    auto pull = yank_pull_of_ability(abil_id);
    return (pull && *pull > 0) ? pull : std::nullopt;
}

InjectSpec Catalog::inject_spec(const std::string& abil_id) const {
    const Entry* ae = find("CAbil", abil_id);
    if (!ae || ae->tag != "CAbilEffectTarget") return {};
    auto walk = [this](const std::string& root, auto&& visit) {
        std::vector<std::string> stack{root}, seen;
        auto seen_before = [&seen](const std::string& s) {
            for (const std::string& o : seen) if (o == s) return true;
            return false;
        };
        while (!stack.empty() && seen.size() < 256) {
            const std::string cur = stack.back();
            stack.pop_back();
            if (cur.empty() || seen_before(cur)) continue;
            seen.push_back(cur);
            const Entry* ee = find("CEffect", cur);
            if (!ee) continue;
            visit(cur, *ee);
            for (const core::XmlNode& n : resolved("CEffect", cur)) {
                std::string id;
                if (n.name == "EffectArray" || n.name == "PeriodicEffectArray") {
                    id = n.attr_or("value", "");
                    if (id.empty()) id = n.attr_or("Link", "");
                } else if (n.name == "CaseArray") {
                    id = n.attr_or("Effect", "");
                } else if (n.name == "CaseDefault" || n.name == "Effect" || n.name == "SpawnEffect" ||
                           n.name == "ImpactEffect" || n.name == "FinishEffect" ||
                           n.name == "InitialEffect") {
                    id = n.attr_or("value", "");
                    if (id.empty()) id = n.attr_or("Effect", "");
                }
                if (!id.empty() && !seen_before(id)) stack.push_back(id);
            }
        }
    };
    std::string root = scalar("CAbil", abil_id, "Effect").value_or("");
    if (root.empty()) root = abil_id;
    double delay = 0, stun = 0;
    std::string expire;
    walk(root, [&](const std::string& cur, const Entry& ee) {
        if (ee.tag != "CEffectApplyBehavior") return;
        const std::string buff = scalar("CEffect", cur, "Behavior").value_or("");
        if (buff.empty()) return;
        const Entry* be = find("CBehavior", buff);
        if (!be || be->tag != "CBehaviorBuff") return;
        const double dur = scalar_num("CBehavior", buff, "Duration").value_or(0.0);
        if (dur <= 0) return;
        const std::string exp = scalar("CBehavior", buff, "ExpireEffect").value_or("");
        if (!exp.empty()) {
            if (delay <= 0) { delay = dur; expire = exp; }
        } else if (stun <= 0) {
            stun = dur;
        }
    });
    if (delay <= 0 || expire.empty()) return {};
    int count = 0;
    walk(expire, [&](const std::string& cur, const Entry& ee) {
        if (count > 0) return;
        if (ee.tag != "CEffectApplyBehavior") return;
        if (auto c = scalar_num("CEffect", cur, "Count")) count = int(*c);
    });
    if (count <= 0) return {};
    int stack_max = 0;
    double stack_delay = 0;
    walk(root, [&](const std::string& cur, const Entry& ee) {
        if (stack_max > 0 || ee.tag != "CEffectApplyBehavior") return;
        const std::string buff = scalar("CEffect", cur, "Behavior").value_or("");
        if (buff.empty()) return;
        const Entry* be = find("CBehavior", buff);
        if (!be || be->tag != "CBehaviorBuff") return;
        if (scalar_num("CBehavior", buff, "Duration").value_or(0.0) > 0) return;
        const int mx = int(scalar_num("CBehavior", buff, "MaxStackCount").value_or(0.0));
        const std::string fin = scalar("CBehavior", buff, "FinalEffect").value_or("");
        if (mx <= 1 || fin.empty()) return;
        const Entry* fe = find("CEffect", fin);
        if (!fe || fe->tag != "CEffectCreatePersistent") return;
        const std::vector<std::string> pp = array_links("CEffect", fin, "PeriodicPeriodArray");
        const double per = pp.empty() ? 0.0 : std::strtod(pp[0].c_str(), nullptr);
        const double cnt = scalar_num("CEffect", fin, "PeriodCount").value_or(1.0);
        stack_max = mx;
        stack_delay = per * (cnt > 0 ? cnt : 1.0);
    });
    InjectSpec out{true, count, delay, stun};
    out.stack_max = stack_max;
    out.stack_delay = stack_delay;
    return out;
}

InjectInfo Catalog::inject_ability(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        if (auto iv = inject_spec(ab); iv.found) return {true, ab, iv.count, iv.delay, iv.stun};
    }
    return {};
}

MuleCalldownSpec Catalog::mule_calldown_spec(const std::string& abil_id) const {
    const Entry* ae = find("CAbil", abil_id);
    if (!ae || ae->tag != "CAbilEffectTarget") return {};
    const std::string root = scalar("CAbil", abil_id, "Effect").value_or("");
    if (root.empty()) return {};
    auto is_harvester = [this](const std::string& uid) {
        for (const std::string& ab : array_links("CUnit", uid, "AbilArray")) {
            const Entry* e = ab.empty() ? nullptr : find("CAbil", ab);
            if (e && e->tag == "CAbilHarvest") return true;
        }
        return false;
    };
    std::string unit;
    double life = 0;
    std::vector<std::string> stack{root}, seen;
    while (!stack.empty() && seen.size() < 256) {
        const std::string cur = stack.back();
        stack.pop_back();
        if (cur.empty() || std::find(seen.begin(), seen.end(), cur) != seen.end()) continue;
        seen.push_back(cur);
        const Entry* ee = find("CEffect", cur);
        if (!ee) continue;
        if (ee->tag == "CEffectCreateUnit") {
            const std::string su = scalar("CEffect", cur, "SpawnUnit").value_or("");
            if (unit.empty() && !su.empty() && is_harvester(su)) unit = su;
        } else if (ee->tag == "CEffectApplyBehavior") {
            const std::string buff = scalar("CEffect", cur, "Behavior").value_or("");
            if (!buff.empty())
                if (const Entry* be = find("CBehavior", buff); be && be->tag == "CBehaviorBuff")
                    if (const double dur = scalar_num("CBehavior", buff, "Duration").value_or(0.0);
                        dur > life && !scalar("CBehavior", buff, "ExpireEffect").value_or("").empty())
                        life = dur;
        }
        for (const core::XmlNode& n : resolved("CEffect", cur))
            if (n.name == "EffectArray" || n.name == "PeriodicEffectArray" || n.name == "CaseArray" ||
                n.name == "CaseDefault" || n.name == "Effect" || n.name == "SpawnEffect" ||
                n.name == "FinalEffect" || n.name == "ImpactEffect") {
                std::string id = n.attr_or("value", "");
                if (id.empty()) id = n.attr_or("Effect", "");
                if (id.empty()) id = n.attr_or("Link", "");
                if (!id.empty()) stack.push_back(id);
            }
    }
    if (unit.empty()) return {};
    return {true, unit, life};
}

CreepTumorInfo Catalog::creep_tumor_ability(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* ae = find("CAbil", ab);
        if (!ae || ae->tag != "CAbilBuild") continue;
        for (const core::XmlNode& n : resolved("CAbil", ab)) {
            if (n.name != "InfoArray") continue;
            const std::string built = n.attr_or("Unit", "");
            if (built.empty()) continue;
            if (creep_source_radius(built) <= 0) continue;
            double energy = 0;
            for (const core::XmlNode& g : n.children)
                if (g.name == "Vital" && g.attr_or("index", "") == "Energy") {
                    const std::string v = g.attr_or("value", "");
                    if (!v.empty()) energy = std::atof(v.c_str());
                }
            if (energy <= 0) continue;
            return {true, ab, built, energy};
        }
    }
    return {};
}

AutoTurretInfo Catalog::auto_turret_ability(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* ae = find("CAbil", ab);
        if (!ae || ae->tag != "CAbilEffectTarget") continue;
        std::string eff;
        for (const core::XmlNode& n : resolved("CAbil", ab))
            if (n.name == "Effect") {
                const std::string v = n.attr_or("value", "");
                if (!v.empty()) eff = v;
            }
        if (eff.empty()) continue;
        const auto cu = effect_create_unit(eff);
        if (!cu || cu->unit.empty()) continue;
        bool places = false;
        for (const core::XmlNode& n : resolved("CAbil", ab))
            if (n.name == "PlaceUnit" && n.attr_or("value", "") == cu->unit) places = true;
        if (!places) continue;
        double energy = 0;
        for (const core::XmlNode& c : resolved("CAbil", ab)) {
            if (c.name != "Cost") continue;
            for (const core::XmlNode& g : c.children)
                if (g.name == "Vital" && g.attr_or("index", "") == "Energy") {
                    const std::string v = g.attr_or("value", "");
                    if (!v.empty()) energy = std::atof(v.c_str());
                }
        }
        double life = 0;
        if (!cu->spawn_effect.empty())
            if (auto beh = effect_apply_behavior(cu->spawn_effect))
                if (auto bb = behavior_buff(*beh))
                    life = bb->duration;
        return {true, ab, cu->unit, energy, life};
    }
    return {};
}

InfestedTerranInfo Catalog::infested_terran_spec(const std::string& abil_id) const {
    const Entry* ae = find("CAbil", abil_id);
    if (!ae || ae->tag != "CAbilEffectTarget") return {};
    std::string eff;
    for (const core::XmlNode& n : resolved("CAbil", abil_id))
        if (n.name == "Effect") {
            const std::string v = n.attr_or("value", "");
            if (!v.empty()) eff = v;
        }
    if (eff.empty()) return {};
    const auto cu = effect_create_unit(eff);
    if (!cu || cu->unit.empty()) return {};
    const std::string egg = cu->unit;
    std::string combat, finish_effect;
    for (const std::string& m : array_links("CUnit", egg, "AbilArray")) {
        if (m.empty()) continue;
        const Entry* me = find("CAbil", m);
        if (!me || me->tag != "CAbilMorph") continue;
        for (const core::XmlNode& info : resolved("CAbil", m)) {
            if (info.name != "InfoArray") continue;
            std::string u = info.attr_or("Unit", "");
            if (u.empty())
                for (const core::XmlNode& ch : info.children)
                    if (ch.name == "Unit") {
                        if (const std::string* v = ch.attr("value")) u = *v;
                        break;
                    }
            if (u.empty()) continue;
            combat = u;
            for (const core::XmlNode& sec : info.children) {
                if (sec.name != "SectionArray") continue;
                for (const core::XmlNode& fx : sec.children)
                    if (fx.name == "EffectArray" && fx.attr_or("index", "") == "Finish") {
                        const std::string v = fx.attr_or("value", "");
                        if (!v.empty()) finish_effect = v;
                    }
            }
        }
        if (!combat.empty()) break;
    }
    if (combat.empty()) return {};
    double energy = 0;
    for (const core::XmlNode& c : resolved("CAbil", abil_id)) {
        if (c.name != "Cost") continue;
        for (const core::XmlNode& g : c.children)
            if (g.name == "Vital" && g.attr_or("index", "") == "Energy") {
                const std::string v = g.attr_or("value", "");
                if (!v.empty()) energy = std::atof(v.c_str());
            }
    }
    double life = 0;
    if (!finish_effect.empty())
        if (auto beh = effect_apply_behavior(finish_effect))
            if (auto bb = behavior_buff(*beh))
                life = bb->duration;
    return {true, abil_id, egg, combat, cu->count, energy, life};
}

InfestedTerranInfo Catalog::infested_terran_ability(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        if (auto s = infested_terran_spec(ab); s.found) return s;
    }
    return {};
}

bool Catalog::calldown_ammo_unit(const std::string& unit_id) const {
    if (!calldown_ammo_built_) {
        for (const std::string& id : ids("CAbil"))
            if (calldown_magazine(id))
                for (const AbilInfoRow& r : ability_info_rows(id))
                    if (!r.self_macro && !r.unit.empty()) calldown_ammo_.insert(r.unit);
        calldown_ammo_built_ = true;
    }
    return calldown_ammo_.count(unit_id) != 0;
}

bool Catalog::hangar_fighter(const std::string& unit_id) const {
    if (!hangar_fighters_built_) {
        for (const std::string& id : ids("CUnit"))
            if (const auto mag = interceptor_magazine_of(id); mag && !mag->external) hangar_fighters_.insert(mag->unit);
        hangar_fighters_built_ = true;
    }
    return hangar_fighters_.count(unit_id) != 0;
}

SalvageSpec Catalog::salvage_spec(const std::string& abil_id) const {
    SalvageSpec s;
    for (const std::string& beh : array_links("CAbil", abil_id, "BehaviorArray")) {
        if (auto bb = behavior_buff(beh)) s.delay = bb->duration;
        s.found = true;
        break;
    }
    if (!s.found) return s;
    for (const core::XmlNode& c : resolved("CEffect", "SalvageShared")) {
        if (c.name != "SalvageFactor") continue;
        for (const core::XmlNode& r : c.children) {
            if (r.name != "Resource") continue;
            const std::string idx = r.attr_or("index", "");
            const double v = std::atof(r.attr_or("value", "0").c_str());
            if (idx == "Minerals") s.mineral_frac = v < 0 ? -v : v;
            else if (idx == "Vespene") s.gas_frac = v < 0 ? -v : v;
        }
    }
    return s;
}

std::optional<double> Catalog::cloak_drain(const std::string& behavior_id) const {
    for (const core::XmlNode& n : resolved("CBehavior", behavior_id)) {
        if (n.name != "Modification") continue;
        for (const core::XmlNode& v : n.children)
            if (v.name == "VitalRegenArray" && v.attr_or("index", "") == "Energy")
                if (const std::string* val = v.attr("value")) {
                    const double d = std::atof(val->c_str());
                    if (d < 0) return -d;
                }
    }
    return std::nullopt;
}

}
