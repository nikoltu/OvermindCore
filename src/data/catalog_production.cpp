#include "omc/data/catalog.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace omc::data {

using core::XmlNode;

std::string Catalog::ability_command_requirement(const std::string& abil_id,
                                                 const std::string& cmd_index) const {
    static const bool kClearOld = std::getenv("OMC_CMD_REQ_CLEAR_OLD") != nullptr;
    std::string req;
    for (const core::XmlNode& n : resolved("CAbil", abil_id)) {
        if (n.name != "CmdButtonArray") continue;
        if (n.attr_or("index", "") != cmd_index) continue;
        const std::string* r = n.attr("Requirements");
        if (!r) continue;
        if (!r->empty() || !kClearOld) req = *r;
    }
    return req;
}

std::string Catalog::button_requirement(const std::string& abil_id,
                               const std::string& cmd_index) const {
    if (const auto row = ability_info_row(abil_id, cmd_index))
        if (row->requirement_written) return row->requirement;
    return ability_command_requirement(abil_id, cmd_index);
}

std::optional<Catalog::BuildSpec> Catalog::build_spec(const std::string& abil_id) const {
    const Entry* e = find("CAbil", abil_id);
    if (!e || e->tag != "CAbilBuild") return std::nullopt;
    for (const XmlNode& info : resolved("CAbil", abil_id)) {
        if (info.name != "InfoArray") continue;
        const std::string built = info.attr_or("Unit", "");
        if (built.empty()) continue;
        double energy = 0;
        for (const XmlNode& g : info.children)
            if (g.name == "Vital" && g.attr_or("index", "") == "Energy") {
                const std::string v = g.attr_or("value", "");
                if (!v.empty()) energy = std::atof(v.c_str());
            }
        if (energy <= 0) continue;
        BuildSpec spec;
        spec.unit = built;
        spec.energy = energy;
        spec.time = std::atof(info.attr_or("Time", "0").c_str());
        return spec;
    }
    return std::nullopt;
}

bool Catalog::unit_can_build_addon(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* e = find("CAbil", ab);
        if (!e || e->tag != "CAbilBuild") continue;
        if (auto t = scalar("CAbil", ab, "Type"); t && *t == "AddOn") return true;
    }
    return false;
}

bool Catalog::structure_requires_vespene(const std::string& unit_id) const {
    if (unit_id.empty()) return false;
    const auto& all = ground().families_;
    auto fam = all.find("CAbil");
    if (fam == all.end()) return false;
    for (const auto& [abil_id, entry] : fam->second) {
        if (entry.tag != "CAbilBuild") continue;
        for (const core::XmlNode& n : resolved("CAbil", abil_id)) {
            if (n.name != "InfoArray") continue;
            const std::string* built = n.attr("Unit");
            if (!built || *built != unit_id) continue;
            auto names_resource_validator = [&](const std::string& v) {
                if (v.empty()) return false;
                const Entry* ve = find("CValidator", v);
                return ve && ve->tag == "CValidatorUnitCompareResourceContents";
            };
            if (const std::string* va = n.attr("ValidatorArray");
                va && names_resource_validator(*va))
                return true;
            for (const core::XmlNode& c : n.children) {
                if (c.name != "ValidatorArray") continue;
                if (const std::string* v = c.attr("value"); v && names_resource_validator(*v))
                    return true;
            }
        }
    }
    return false;
}

std::vector<Catalog::AbilInfoRow> Catalog::ability_info_rows(const std::string& abil_id) const {
    const Entry* e = find("CAbil", abil_id);
    if (!e) return {};
    const bool is_merge = e->tag == "CAbilMerge";
    const bool is_warp = e->tag == "CAbilWarpTrain";
    std::vector<AbilInfoRow> out;
    std::unordered_map<std::string, std::size_t> at;
    std::vector<std::vector<std::string>> units;
    for (const core::XmlNode& info : resolved("CAbil", abil_id)) {
        if (info.name != "InfoArray" && !(is_merge && info.name == "Info")) continue;
        const std::string index = info.attr_or("index", "");
        auto it = at.find(index);
        if (it == at.end()) {
            at[index] = out.size();
            out.push_back(AbilInfoRow{});
            out.back().index = index;
            it = at.find(index);
            units.emplace_back();
        }
        AbilInfoRow& r = out[it->second];
        std::vector<std::string>& named = units[it->second];

        if (const std::string* u = info.attr("Unit")) {
            r.unit = *u;
            r.unit_written = true;
            r.unit_count = 1;
            named = {*u};
        } else {
            bool any = false;
            for (const core::XmlNode& ch : info.children) {
                if (ch.name != "Unit") continue;
                const std::string* place = layered_on() ? ch.attr("index") : nullptr;
                if (!place && !any) named.clear();
                any = true;
                const std::size_t k = place ? std::min<std::size_t>(std::strtoul(place->c_str(), nullptr, 10), 63) : named.size();
                if (k >= named.size()) named.resize(k + 1);
                named[k] = ch.attr_or("value", "");
            }
            if (any) {
                const auto filled = [](const std::string& v) { return !v.empty(); };
                const auto first = std::find_if(named.begin(), named.end(), filled);
                r.unit = first == named.end() ? std::string() : *first;
                r.unit_written = true;
                r.unit_count = std::max(1, int(std::count_if(named.begin(), named.end(), filled)));
            }
        }
        if (const std::string* u = info.attr("Upgrade")) {
            r.upgrade = *u;
            r.upgrade_written = true;
            if (!u->empty()) r.upgrade_named = true;
        } else {
            for (const core::XmlNode& ch : info.children) {
                if (ch.name != "Upgrade") continue;
                r.upgrade = ch.attr_or("value", "");
                r.upgrade_written = true;
                if (!r.upgrade.empty()) r.upgrade_named = true;
                break;
            }
        }
        if (const std::string* fx = info.attr("Effect")) r.effect = *fx;
        if (const std::string* at = info.attr("Location")) r.location = *at;
        if (const std::string t = info.attr_or("Time", ""); !t.empty()) r.time = authored_seconds(t.c_str());
        for (const core::XmlNode& ch : info.children) {
            if (ch.name == "Time") {
                if (const std::string* v = ch.attr("value")) r.time = authored_seconds(v->c_str());
            } else if (ch.name == "Location") {
                if (const std::string* v = ch.attr("value")) r.location = *v;
            } else if (ch.name == "Effect") {
                if (const std::string* v = ch.attr("value")) r.effect = *v;
            } else if (ch.name == "Resource") {
                const std::string idx = ch.attr_or("index", "");
                const std::string val = ch.attr_or("value", "");
                if (idx == "Minerals") r.minerals = std::atoi(val.c_str());
                else if (idx == "Vespene") r.gas = std::atoi(val.c_str());
            } else if (ch.name == "ValidatorArray") {
                if (ch.attr_or("value", "").find("Vespene") != std::string::npos) r.is_gas = true;
            } else if (ch.name == "Button") {
                if (const std::string* req = ch.attr("Requirements")) {
                    r.requirement = *req;
                    r.requirement_written = true;
                }
            } else if (is_warp && ch.name == "Charge") {
                std::string v = ch.attr_or("TimeUse", "");
                if (v.empty())
                    for (const core::XmlNode& tu : ch.children)
                        if (tu.name == "TimeUse") { v = tu.text.empty() ? tu.attr_or("value", "") : tu.text; break; }
                if (!v.empty()) r.warp_charge = std::strtod(v.c_str(), nullptr);
            }
        }
        r.self_macro = r.unit.find("##") != std::string::npos;
    }
    return out;
}

std::optional<Catalog::AbilInfoRow> Catalog::ability_info_row(const std::string& abil_id,
                                                              const std::string& index) const {
    for (AbilInfoRow& r : ability_info_rows(abil_id))
        if (r.index == index) return r;
    return std::nullopt;
}

bool Catalog::trained_by_spawner(const std::string& unit_id) const {
    if (!spawner_trained_built_) {
        for (const std::string& id : ids("CUnit"))
            if (unit_spawn_behavior(id))
                for (const TrainProduct& tp : unit_train_products(id)) spawner_trained_.insert(tp.unit);
        spawner_trained_built_ = true;
    }
    return spawner_trained_.count(unit_id) != 0;
}

std::vector<TrainProduct> Catalog::unit_train_products(const std::string& producer_id) const {
    std::vector<TrainProduct> out;
    for (const AbilityCardButton& b : unit_ability_card_buttons(producer_id)) {
        const Entry* e = find("CAbil", b.ability);
        if (!e || (e->tag != "CAbilTrain" && !calldown_magazine(b.ability))) continue;
        if (b.command.empty()) continue;
        if (!unit_carries_ability(producer_id, b.ability)) continue;
        const auto row = ability_info_row(b.ability, b.command);
        if (!row || row->unit.empty()) continue;
        TrainProduct p;
        p.ability = b.ability;
        p.command = b.command;
        p.face = b.face;
        p.row = b.row;
        p.col = b.col;
        p.card = b.card;
        p.unit = row->unit;
        p.time = row->time;
        p.requirement = button_requirement(b.ability, b.command);
        p.row_minerals = row->minerals;
        p.row_gas = row->gas;
        p.count = row->unit_count;
        p.effect = row->effect;
        p.location = row->location;
        out.push_back(std::move(p));
    }
    return out;
}

std::vector<TrainProduct> Catalog::unit_warp_products(const std::string& producer_id) const {
    std::vector<TrainProduct> out;
    for (const AbilityCardButton& b : unit_ability_card_buttons(producer_id)) {
        const Entry* e = find("CAbil", b.ability);
        if (!e || e->tag != "CAbilWarpTrain") continue;
        if (b.command.empty()) continue;
        if (!unit_carries_ability(producer_id, b.ability)) continue;
        const auto row = ability_info_row(b.ability, b.command);
        if (!row || row->unit.empty()) continue;
        TrainProduct p;
        p.ability = b.ability;
        p.command = b.command;
        p.face = b.face;
        p.row = b.row;
        p.col = b.col;
        p.card = b.card;
        p.unit = row->unit;
        p.time = row->time;
        p.warp_charge = row->warp_charge;
        p.requirement = button_requirement(b.ability, b.command);
        out.push_back(std::move(p));
    }
    return out;
}

std::vector<BuildProduct> Catalog::unit_build_products(const std::string& worker_id) const {
    std::vector<BuildProduct> out;
    for (const AbilityCardButton& b : unit_ability_card_buttons(worker_id)) {
        const Entry* e = find("CAbil", b.ability);
        if (!e || e->tag != "CAbilBuild") continue;
        if (b.command.empty()) continue;
        const auto row = ability_info_row(b.ability, b.command);
        if (!row || !row->unit_written || row->unit.empty()) continue;
        BuildProduct p;
        p.ability = b.ability;
        p.command = b.command;
        p.face = b.face;
        p.row = b.row;
        p.col = b.col;
        p.card = b.card;
        p.unit = row->unit;
        p.time = row->time;
        p.is_gas = row->is_gas;
        p.instant_placement = ability_flag(b.ability, "InstantPlacement");
        p.requirement = button_requirement(b.ability, b.command);
        out.push_back(std::move(p));
    }
    return out;
}

std::vector<std::string> Catalog::research_slots(const std::string& abil_id) const {
    const Entry* e = find("CAbil", abil_id);
    if (!e || e->tag != "CAbilResearch") return {};
    std::vector<std::string> out;
    for (const AbilInfoRow& r : ability_info_rows(abil_id))
        if (!r.upgrade.empty()) out.push_back(r.index);
    return out;
}

ResearchInfo Catalog::research_slot_info(const std::string& abil_id, const std::string& index) const {
    ResearchInfo out;
    const Entry* e = find("CAbil", abil_id);
    if (!e || e->tag != "CAbilResearch") return out;
    auto r = ability_info_row(abil_id, index);
    if (!r || r->upgrade.empty()) return out;
    out.found = true;
    out.minerals = r->minerals;
    out.gas = r->gas;
    out.time = r->time;
    return out;
}

ResearchInfo Catalog::research_info(const std::string& upgrade_id) const {
    struct Candidate { std::string ability; std::string index; };
    std::vector<Candidate> candidates;
    std::vector<Candidate> carded;
    for (const std::string& ab : ids("CAbil")) {
        const Entry* e = find("CAbil", ab);
        if (!e || e->tag != "CAbilResearch") continue;
        for (const AbilInfoRow& r : ability_info_rows(ab)) {
            if (upgrade_id.empty() || r.upgrade != upgrade_id) continue;
            candidates.push_back(Candidate{ab, r.index});
            if (carded_ability_commands().count(ab + "," + r.index))
                carded.push_back(Candidate{ab, r.index});
        }
    }
    const Candidate* pick = nullptr;
    if (carded.size() == 1) pick = &carded[0];
    else if (!candidates.empty()) pick = &candidates[0];
    if (pick) {
        const auto row = ability_info_row(pick->ability, pick->index);
        ResearchInfo out;
        out.found = true;
        out.minerals = row->minerals;
        out.gas = row->gas;
        out.time = row->time;
        return out;
    }
    for (const std::string& ab : ids("CAbil")) {
        const Entry* e = find("CAbil", ab);
        if (!e || e->tag != "CAbilResearch") continue;
        for (const core::XmlNode& info : resolved("CAbil", ab)) {
            if (info.name != "InfoArray") continue;
            if (info.attr_or("Upgrade", "") == upgrade_id) {
                ResearchInfo r;
                r.found = true;
                return r;
            }
            for (const core::XmlNode& ch : info.children)
                if (ch.name == "Upgrade" && ch.attr_or("value", "") == upgrade_id) {
                    ResearchInfo r;
                    r.found = true;
                    return r;
                }
        }
    }
    return {};
}

PeonBuildMode Catalog::worker_build_mode(const std::string& unit_id) const {
    PeonBuildMode m;
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        if (ab.empty()) continue;
        const Entry* e = find("CAbil", ab);
        if (!e || e->tag != "CAbilBuild") continue;
        bool any_product = false;
        for (const core::XmlNode& n : resolved("CAbil", ab))
            if (n.name == "InfoArray") { any_product = true; break; }
        if (!any_product) continue;
        m.found = true;
        for (const core::XmlNode& n : resolved("CAbil", ab)) {
            if (n.name != "FlagArray") continue;
            const std::string idx = n.attr_or("index", "");
            const std::string val = n.attr_or("value", "1");
            const bool on = !(val.empty() || val == "0" || val == "false");
            if (idx == "PeonKillFinish") m.consumed = on;
            else if (idx == "PeonMaintained") m.maintained = on;
            else if (idx == "RangeIncludesBuilding") m.range_includes_building = on;
        }
        break;
    }
    return m;
}

double Catalog::warp_progress_rate(const std::string& unit_id, int power_level) const {
    const std::string beh = warpable_power_behavior(unit_id);
    if (beh.empty()) return 1.0;
    double rate = 1.0;
    int best = -1;
    for (const XmlNode& st : resolved("CBehavior", beh)) {
        if (st.name != "PowerStageArray") continue;
        const int min_level = std::atoi(st.attr_or("MinPowerLevel", "0").c_str());
        if (min_level > power_level || min_level < best) continue;
        double r = 1.0;
        for (const XmlNode& m : st.children) {
            if (m.name != "Modification") continue;
            for (const XmlNode& f : m.children)
                if (f.name == "RateMultiplierArray" && f.attr_or("index", "") == "Progress")
                    if (const std::string* v = f.attr("value"))
                        if (const double d = std::strtod(v->c_str(), nullptr); d > 0) r = d;
        }
        best = min_level;
        rate = r;
    }
    return rate;
}

bool Catalog::requires_power(const std::string& unit_id) const {
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (e && e->tag == "CBehaviorPowerUser" && power_field_link(power_link(beh))) return true;
    }
    return false;
}

std::optional<double> Catalog::refund_fraction(const std::string& abil_id, const std::string& resource) const {
    std::optional<double> v;
    auto scan = [&](const auto& nodes) {
        for (const core::XmlNode& rf : nodes) {
            if (rf.name != "RefundFraction") continue;
            for (const core::XmlNode& r : rf.children)
                if (r.name == "Resource" && r.attr_or("index", "") == resource)
                    if (const std::string* s = r.attr("value")) v = std::fabs(std::strtod(s->c_str(), nullptr));
        }
    };
    scan(resolved("CAbil", abil_id));
    if (!v)
        if (const Entry* e = find("CAbil", abil_id))
            if (const auto* d = tag_default_nodes(e->tag)) scan(*d);
    return v;
}

std::string Catalog::build_ability_of(const std::string& structure) const {
    std::vector<std::string> ab = ids("CAbil");
    std::sort(ab.begin(), ab.end());
    for (const std::string& a : ab) {
        const Entry* e = find("CAbil", a);
        if (!e || e->tag != "CAbilBuild") continue;
        for (const core::XmlNode& n : resolved("CAbil", a))
            if (n.name == "InfoArray" && n.attr_or("Unit", "") == structure) return a;
    }
    return {};
}

}
