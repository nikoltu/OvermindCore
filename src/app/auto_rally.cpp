#include "omc/app/auto_rally.hpp"
#include "omc/data/catalog.hpp"

#include <optional>

namespace omc::app {

namespace {
constexpr int kMaxDepth = 8;

bool orders_rally(const data::Catalog& cat, const std::string& eff, int depth) {
    if (eff.empty() || depth > kMaxDepth) return false;
    const std::string sub = cat.effect_subclass(eff);
    if (sub == "Set") {
        for (const std::string& c : cat.effect_set_children(eff))
            if (orders_rally(cat, c, depth + 1)) return true;
        return false;
    }
    if (sub != "IssueOrder") return false;
    const std::string abil = cat.scalar("CEffect", eff, "Abil").value_or("");
    const data::Catalog::Entry* e = abil.empty() ? nullptr : cat.find("CAbil", abil);
    return e && e->tag == "CAbilRally";
}

std::optional<bool> sorts_farthest(const data::Catalog& cat, const std::string& eff) {
    std::string only;
    for (const core::XmlNode& a : cat.resolved("CEffect", eff)) {
        if (a.name != "TargetSorts") continue;
        for (const core::XmlNode& s : a.children) {
            if (s.name != "SortArray") continue;
            const std::string id = s.attr_or("value", "");
            if (id.empty() || (!only.empty() && only != id)) return std::nullopt;
            only = id;
        }
    }
    if (only.empty()) return false;
    const data::Catalog::Entry* e = cat.find("CTargetSort", only);
    if (!e || e->tag != "CTargetSortDistance") return std::nullopt;
    return cat.scalar("CTargetSort", only, "Descending").value_or("0") != "0";
}

bool find_search(const data::Catalog& cat, const std::string& eff, int depth, AutoRallyRule& out) {
    if (eff.empty() || depth > kMaxDepth) return false;
    const std::string sub = cat.effect_subclass(eff);
    if (sub == "Set") {
        for (const std::string& c : cat.effect_set_children(eff))
            if (find_search(cat, c, depth + 1, out)) return true;
        return false;
    }
    if (sub != "EnumArea") return false;
    const auto area = cat.effect_enum_area(eff);
    if (!area || area->radius <= 0.0 || !orders_rally(cat, area->child, 0)) return false;
    const int count = area->max_count > 0 ? area->max_count : int(cat.scalar_num("CEffect", eff, "MaxCount").value_or(0));
    const std::optional<bool> farthest = sorts_farthest(cat, eff);
    if (count != 1 || !farthest) return false;
    out.found = true;
    out.search = eff;
    out.radius = sim::Fixed::from_double(area->radius);
    out.farthest = *farthest;
    return true;
}
}

AutoRallyRule auto_rally_rule(const data::Catalog& cat, const std::string& unit_id) {
    AutoRallyRule rule;
    std::string create;
    for (const core::XmlNode& n : cat.resolved("CUnit", unit_id))
        if (n.name == "EffectArray" && n.attr_or("index", "") == "Create")
            if (const std::string* v = n.attr("value"); v && !v->empty()) create = *v;
    find_search(cat, create, 0, rule);
    return rule;
}

}
