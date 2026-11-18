#pragma once
#include <algorithm>
#include <cstdlib>
#include <map>
#include <optional>
#include <string>

#include "omc/data/actor_model.hpp"
#include "omc/data/catalog.hpp"
#include "omc/sim/creep.hpp"

namespace omc::app {

struct CreepHeightClass {
    float start = 0.0f;
    float solid = 0.0f;
    float fade = 0.0f;
};

struct CreepEngulfSpec {
    std::string model;
    std::map<std::string, CreepHeightClass> classes;
    std::map<std::string, float> rates;
    bool valid() const { return !model.empty() && !classes.empty(); }
};

struct CreepEngulfUnit {
    bool engulfable = false;
    CreepHeightClass height;
    float grow = 0.0f;
    float shrink = 0.0f;
};

inline float creep_engulf_num(const core::XmlNode& n, const char* field) {
    std::string v = n.attr_or(field, "");
    for (const core::XmlNode& c : n.children)
        if (c.name == field) v = c.attr_or("value", v);
    return v.empty() ? 0.0f : float(std::atof(v.c_str()));
}

inline std::string creep_engulf_str(const core::XmlNode& n, const char* field) {
    std::string v = n.attr_or(field, "");
    for (const core::XmlNode& c : n.children)
        if (c.name == field) v = c.attr_or("value", v);
    return v;
}

inline CreepEngulfSpec creep_engulf_spec(const data::Catalog& cat) {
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

inline CreepEngulfUnit creep_engulf_unit(const data::Catalog& cat, const CreepEngulfSpec& spec, const std::string& unit_id) {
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

inline bool creep_engulf_covered(const sim::CreepGrid& g, sim::Fixed wx, sim::Fixed wy, sim::Fixed r) {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    g.to_cell(wx - r, wy - r, x0, y0);
    g.to_cell(wx + r, wy + r, x1, y1);
    const sim::Fixed half = g.cell_size() / sim::Fixed::from_int(2);
    int total = 0, covered = 0;
    for (int cy = y0; cy <= y1; ++cy)
        for (int cx = x0; cx <= x1; ++cx) {
            const sim::Fixed mx = g.origin_x() + g.cell_size() * sim::Fixed::from_int(cx) + half;
            const sim::Fixed my = g.origin_y() + g.cell_size() * sim::Fixed::from_int(cy) + half;
            const sim::Fixed dx = mx - wx, dy = my - wy;
            if (dx * dx + dy * dy > r * r) continue;
            ++total;
            if (g.is_creep_cell(cx, cy)) ++covered;
        }
    if (total == 0) return g.is_creep(wx, wy);
    return covered * 2 >= total;
}

inline float creep_engulf_step(float level, float full, bool on_creep, float grow, float shrink, float dt_s) {
    if (full <= 0.0f) return 0.0f;
    const float rate = on_creep ? grow : shrink;
    if (rate <= 0.0f) return on_creep ? full : 0.0f;
    const float next = on_creep ? level + rate * dt_s : level - rate * dt_s;
    return std::clamp(next, 0.0f, full);
}

inline float creep_engulf_solid_top(const CreepHeightClass& h, float base_z, float level) {
    return base_z + h.start + h.solid - (h.solid + h.fade - level);
}

}
