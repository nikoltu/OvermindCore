#pragma once

namespace omc::data {
class Catalog;
}
namespace omc::sim {
class World;
}

namespace omc::app {

void enable_death_unload(sim::World& world, const data::Catalog& cat);

}
