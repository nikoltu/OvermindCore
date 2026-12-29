#include "omc/app/creep_engulf.hpp"

#include <cstdlib>
#include <optional>
#include <string>

#include "omc/core/xml.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app {

float creep_engulf_num(const core::XmlNode& n, const char* field) {
    std::string v = n.attr_or(field, "");
    for (const core::XmlNode& c : n.children)
        if (c.name == field) v = c.attr_or("value", v);
    return v.empty() ? 0.0f : float(std::atof(v.c_str()));
}

std::string creep_engulf_str(const core::XmlNode& n, const char* field) {
    std::string v = n.attr_or(field, "");
    for (const core::XmlNode& c : n.children)
        if (c.name == field) v = c.attr_or("value", v);
    return v;
}

CreepEngulfSpec creep_engulf_spec(const data::Catalog& cat) {
    CreepEngulfSpec s;
    for (const core::XmlNode& n : cat.resolved("CActorGlobalConfig", "SYSTEM_ActorConfig")) {
        if (n.name == "CreepEngulfmentModel") {
            s.model = n.attr_or("value", s.model);
        } else if (n.name == "CreepHeightClasses") {
            const std::string name = creep_engulf_str(n, "Name");
            if (name.empty()) continue;
            CreepHeightClass& h = s.classes[name];
            h.start = creep_engulf_num(n, "StartOffset");
            h.solid = creep_engulf_num(n, "SolidHeight");
            h.fade = creep_engulf_num(n, "FadeHeight");
        } else if (n.name == "CreepRates") {
            const std::string name = creep_engulf_str(n, "Name");
            if (!name.empty()) s.rates[name] = creep_engulf_num(n, "Rate");
        }
    }
    return s;
}

CreepEngulfUnit creep_engulf_unit(const data::Catalog& cat, const CreepEngulfSpec& spec, const std::string& unit_id) {
    CreepEngulfUnit out;
    if (unit_id.empty() || !spec.valid()) return out;
    const std::string actor = data::unit_actor_id(cat, unit_id);
    if (!cat.find("CActorUnit", actor)) return out;
    bool alias = false;
    for (const core::XmlNode& n : cat.resolved("CActorUnit", actor)) {
        if (n.name != "Aliases" || n.attr_or("value", "") != "_CreepEngulfable") continue;
        const std::string rm = n.attr_or("removed", "");
        alias = rm.empty() || rm == "0";
    }
    if (!alias) return out;
    const std::optional<std::string> cls = cat.scalar("CActorUnit", actor, "CreepHeightClass");
    if (!cls || cls->empty()) return out;
    const auto h = spec.classes.find(*cls);
    if (h == spec.classes.end()) return out;
    out.height = h->second;
    const auto rate = [&](const char* field) {
        const std::optional<std::string> r = cat.scalar("CActorUnit", actor, field);
        if (!r || r->empty()) return 0.0f;
        const auto it = spec.rates.find(*r);
        return it == spec.rates.end() ? 0.0f : it->second;
    };
    out.grow = rate("CreepRateGrow");
    out.shrink = rate("CreepRateShrink");
    out.engulfable = out.height.solid + out.height.fade > 0.0f;
    return out;
}

}
