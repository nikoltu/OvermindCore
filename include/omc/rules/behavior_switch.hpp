#pragma once

namespace omc::data {
class Catalog;
}

namespace omc::sim {
class World;
}

namespace omc::app {

bool behavior_switch_old();
void enable_behavior_switches(sim::World& world, const data::Catalog& cat);
void enable_cargo_behaviors(sim::World& world, const data::Catalog& cat);

}
