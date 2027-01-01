#include "omc/rules/behavior_switch.hpp"

#include <map>
#include <memory>
#include <string>

#include "omc/core/env_once.hpp"
#include "omc/data/catalog.hpp"
#include "omc/rules/ability.hpp"
#include "omc/sim/rule_access.hpp"

namespace omc::app {

bool behavior_switch_old() { return OMC_ENV_ONCE("OMC_BEHAVIOR_SWITCH_OLD"); }

void enable_behavior_switches(sim::World& world, const data::Catalog& cat) {
    if (behavior_switch_old()) return;
    sim::BehaviorSwitches table;
    bool by_class = false;
    const std::vector<std::string> ids = cat.ids("CBehavior");
    for (const std::string& id : ids) {
        sim::BehaviorSwitch rule;
        for (const core::XmlNode& m : cat.resolved("CBehavior", id)) {
            if (m.name != "Modification") continue;
            for (const core::XmlNode& f : m.children) {
                const std::string value = f.attr_or("value", "");
                if (value.empty() || f.attr_or("removed", "0") == "1") continue;
                if (f.name == "BehaviorLinkDisableArray" && value != "SpawnLarva") rule.link_off.push_back(behavior_id_hash(value));
                if (f.name == "BehaviorLinkEnableArray") rule.link_on.push_back(behavior_id_hash(value));
                if (f.name == "BehaviorClassDisableArray" && value != "0")
                    rule.class_off.push_back(behavior_id_hash(f.attr_or("index", "")));
            }
        }
        by_class = by_class || !rule.class_off.empty();
        if (!rule.link_off.empty() || !rule.link_on.empty() || !rule.class_off.empty())
            table.rules.emplace(behavior_id_hash(id), std::move(rule));
    }
    if (by_class)
        for (const std::string& id : ids)
            if (const data::Catalog::Entry* e = cat.find("CBehavior", id))
                table.classes.emplace(behavior_id_hash(id), behavior_id_hash(e->tag));
    sim::RuleAccess::set_behavior_switches(world, std::move(table));
}

void enable_cargo_behaviors(sim::World& world, const data::Catalog& cat) {
    if (OMC_ENV_ONCE("OMC_CARGO_BEHAVIOR_OLD")) return;
    const auto known = std::make_shared<std::map<std::string, sim::EffectRef>>();
    sim::RuleAccess::set_cargo_behavior(world, [known, &world, &cat](const std::string& type) {
        const auto [it, fresh] = known->try_emplace(type, sim::kNoEffect);
        if (!fresh) return it->second;
        for (const std::string& ability : cat.array_links("CUnit", type, "AbilArray")) {
            const data::Catalog::Entry* e = ability.empty() ? nullptr : cat.find("CAbil", ability);
            if (!e || e->tag != "CAbilTransport") continue;
            const std::string given = cat.scalar("CAbil", ability, "LoadCargoBehavior").value_or("");
            if (given.empty()) continue;
            it->second = behavior_effect(cat, world, given);
            break;
        }
        return it->second;
    });
}

}
