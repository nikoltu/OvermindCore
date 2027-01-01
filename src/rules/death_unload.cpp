#include "omc/rules/death_unload.hpp"

#include <cstdlib>
#include <map>
#include <memory>
#include <string>

#include "omc/data/catalog.hpp"
#include "omc/rules/train_row.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

void enable_death_unload(sim::World& world, const data::Catalog& cat) {
    if (std::getenv("OMC_DEATH_UNLOAD_OLD")) return;
    const auto known = std::make_shared<std::map<std::string, sim::DeathUnload>>();
    world.set_death_unload([known, &world, &cat](const std::string& type) {
        const auto [it, fresh] = known->try_emplace(type);
        if (!fresh) return it->second;
        for (const std::string& ability : cat.array_links("CUnit", type, "AbilArray")) {
            const data::Catalog::Entry* e = ability.empty() ? nullptr : cat.find("CAbil", ability);
            if (!e || e->tag != "CAbilTransport") continue;
            const std::string effect = cat.scalar("CAbil", ability, "DeathUnloadEffect").value_or("");
            if (effect.empty()) continue;
            it->second.authored = true;
            it->second.effect = install_effect(cat, world, effect, true);
            break;
        }
        return it->second;
    });
}

}
