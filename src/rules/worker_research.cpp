#include "omc/rules/worker_research.hpp"

#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "omc/core/xml.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/upgrades.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

namespace {

double gas_bonus_of(const data::Catalog& cat, const std::string& abil) {
    double v = 0.0;
    for (const core::XmlNode& n : cat.resolved("CAbil", abil))
        if (n.name == "ResourceAmountBonus" && n.attr_or("index", "") == "Vespene")
            v = std::strtod(n.attr_or("value", "0").c_str(), nullptr);
    return v;
}

sim::WorkerResearch read_research(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& unit,
                                  const std::vector<std::string>& done) {
    sim::WorkerResearch r;
    for (const std::string& abil : cat.array_links("CUnit", unit, "AbilArray")) {
        const data::Catalog::Entry* e = abil.empty() ? nullptr : cat.find("CAbil", abil);
        if (!e) continue;
        const auto field = [&](const char* name, double base) {
            return data::fold_upgrade_field(up, done, "Abil", abil, name, cat.scalar_num("CAbil", abil, name).value_or(base));
        };
        if (e->tag == "CAbilBuildInProgress") {
            const int crew = int(std::lround(field("MaxBuilders", 1.0)));
            if (crew > 1 && field("PowerBuildCostFactor", 0.0) == 0.0) {
                r.crew = crew;
                r.crew_rate = sim::Fixed::from_double(field("PowerBuildBonusRate", 0.0));
            }
        } else if (e->tag == "CAbilRepair") {
            std::string eff = cat.scalar("CAbil", abil, "Effect").value_or("");
            if (!cat.find("CEffect", eff)) eff = abil;
            const double base = cat.scalar_num("CEffect", eff, "TimeFactor").value_or(1.0);
            const double now = data::fold_upgrade_field(up, done, "Effect", eff, "TimeFactor", base);
            if (base > 0.0 && now > 0.0 && now != base) r.repair_time = sim::Fixed::from_double(now / base);
        } else if (e->tag == "CAbilHarvest") {
            const double base = gas_bonus_of(cat, abil);
            r.gas_bonus = int32_t(std::lround(
                data::fold_upgrade_whole_field(up, done, "Abil", abil, "ResourceAmountBonus[Vespene]", base) - base));
        }
    }
    return r;
}

struct Held {
    std::vector<std::string> done;
    sim::WorkerResearch research;
};

}

sim::WorkerResearchOf worker_research_of(const data::Catalog& cat, const data::UpgradeCatalog& up, const sim::World& world) {
    auto cache = std::make_shared<data::DataCache<std::vector<Held>>>();
    return [&cat, &up, &world, cache](const sim::Unit& u) {
        if (u.catalog_id.empty()) return sim::WorkerResearch{};
        const std::vector<std::string>& done = world.researched(u.player);
        std::vector<Held>& held = cache->of(cat)[u.catalog_id];
        for (const Held& h : held)
            if (h.done == done) return h.research;
        if (held.size() >= 16) held.clear();
        held.push_back({done, read_research(cat, up, u.catalog_id, done)});
        return held.back().research;
    };
}

}
