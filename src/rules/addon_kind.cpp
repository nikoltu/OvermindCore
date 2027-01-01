#include "omc/rules/addon_kind.hpp"

#include <cstdlib>

#include "omc/data/catalog.hpp"
#include "omc/sim/addon_forms.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

std::int32_t addon_kind(const data::Catalog& cat, const std::string& unit_id) {
    if (unit_id.empty()) return sim::World::kAddonNone;
    std::int32_t kind = sim::World::kAddonNone;
    for (const std::string& a : cat.array_links("CUnit", unit_id, "TechAliasArray")) {
        const std::int32_t part = a == "Alias_TechLab" ? sim::World::kAddonTechLab : a == "Alias_Reactor" ? sim::World::kAddonReactor : sim::World::kAddonNone;
        if (sim::addon_forms_old() && part) return part;
        kind |= part;
    }
    return kind;
}

void join_created_addon(const data::Catalog& cat, sim::World& world, std::uint32_t created) {
    static const bool old = std::getenv("OMC_SCRIPT_ADDON_OLD") != nullptr;
    if (old || created >= world.units().size()) return;
    if ((world.units()[created].attributes & sim::kAttrStructure) == 0) return;
    world.adopt_placed_addons([&cat](const std::string& id) { return addon_kind(cat, id); });
}

}
