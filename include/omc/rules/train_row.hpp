#pragma once

#include <functional>
#include <string>
#include <vector>

#include "omc/sim/types.hpp"
#include "omc/sim/world_state.hpp"

namespace omc::data {
class Catalog;
class UpgradeCatalog;
}
namespace omc::sim {
class World;
}

namespace omc::app {

struct RowCosts {
    sim::TrainRow row;
    bool unit_charge = false, unit_cooldown = false;
    sim::TrainRow at(std::uint32_t unit) const;
};

int row_ticks(double seconds);
bool player_wide(const std::string& location);
RowCosts read_row_costs(const data::Catalog& cat, const std::string& ability, const std::string& command);
std::vector<std::string> train_effect_gaps(const data::Catalog& cat, const std::string& effect);
sim::EffectRef install_effect(const data::Catalog& cat, sim::World& world, const std::string& effect,
                              bool outer_is_source = false);
using UpgradesOf = std::function<const data::UpgradeCatalog*()>;
void enable_train_rows(sim::World& world, const data::Catalog& cat, UpgradesOf upgrades = {});

}
