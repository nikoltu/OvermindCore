#pragma once

#include "omc/sim/world_state.hpp"

namespace omc::data {
class Catalog;
class UpgradeCatalog;
}

namespace omc::sim {
class World;
}

namespace omc::app {

sim::WorkerResearchOf worker_research_of(const data::Catalog& cat, const data::UpgradeCatalog& up, const sim::World& world);

}
