#include "omc/app/build_effects.hpp"

#include "omc/rules/ability.hpp"
#include "omc/core/env_once.hpp"
#include "omc/data/catalog.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

namespace {
constexpr int kMaxDepth = 8;

bool acts_on_builder(const data::Catalog& cat, const std::string& eff) {
    std::string value;
    for (const core::XmlNode& n : cat.resolved("CEffect", eff)) {
        if (n.name != "WhichUnit") continue;
        if (const std::string* fx = n.attr("Effect"); fx && !fx->empty()) return false;
        value = n.attr_or("Value", n.attr_or("value", ""));
    }
    return value.empty() || value == "Caster" || value == "CasterUnit" || value == "Source" || value == "SourceUnit";
}

void collect(const data::Catalog& cat, const std::string& eff, int depth, std::vector<BuildRemoval>& out) {
    if (eff.empty() || depth > kMaxDepth || !cat.array_links("CEffect", eff, "ValidatorArray").empty()) return;
    const std::string sub = cat.effect_subclass(eff);
    if (sub == "Set") {
        for (const std::string& c : cat.effect_set_children(eff)) collect(cat, c, depth + 1, out);
        return;
    }
    if (sub != "RemoveBehavior" || !acts_on_builder(cat, eff)) return;
    const std::string beh = cat.scalar("CEffect", eff, "BehaviorLink").value_or("");
    if (!beh.empty()) out.push_back({beh, std::int32_t(cat.scalar_num("CEffect", eff, "Count").value_or(0))});
}
}

std::string build_ability_for(const data::Catalog& cat, const std::string& builder, const std::string& structure) {
    if (builder.empty() || structure.empty()) return {};
    for (const std::string& a : cat.array_links("CUnit", builder, "AbilArray")) {
        const data::Catalog::Entry* e = a.empty() ? nullptr : cat.find("CAbil", a);
        if (!e || e->tag != "CAbilBuild") continue;
        for (const core::XmlNode& n : cat.resolved("CAbil", a))
            if (n.name == "InfoArray" && n.attr_or("Unit", "") == structure) return a;
    }
    return {};
}

std::vector<BuildRemoval> build_ability_removals(const data::Catalog& cat, const std::string& abil) {
    std::vector<BuildRemoval> out;
    if (abil.empty()) return out;
    for (const std::string& eff : cat.array_links("CAbil", abil, "EffectArray")) collect(cat, eff, 0, out);
    return out;
}

int run_build_removals(const data::Catalog& cat, sim::World& world, std::uint32_t caster, const std::string& structure) {
    if (OMC_ENV_ONCE("OMC_BUILD_REMOVALS_OLD") || caster >= world.units().size()) return 0;
    int removed = 0;
    for (const BuildRemoval& r : build_ability_removals(cat, build_ability_for(cat, world.units()[caster].catalog_id, structure)))
        removed += world.remove_linked_behavior(caster, behavior_id_hash(r.behavior), r.count);
    return removed;
}

}
