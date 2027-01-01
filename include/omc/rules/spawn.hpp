#pragma once

#include <cstdlib>
#include <string>
#include <vector>

#include "omc/data/behavior_records.hpp"
#include "omc/data/upgrades.hpp"
#include "omc/sim/types.hpp"
#include "omc/sim/world_state.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::app {

inline std::vector<std::pair<sim::Fixed, sim::Fixed>> spawn_slots_of(const data::SpawnBehavior& sb) {
    std::vector<std::pair<sim::Fixed, sim::Fixed>> slots;
    slots.reserve(sb.offsets.size());
    for (const auto& [ox, oy] : sb.offsets) slots.emplace_back(sim::Fixed::from_double(ox), sim::Fixed::from_double(oy));
    return slots;
}

void fold_live_attribute_bonus(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& weapon_id,
                               const std::vector<std::string>& researched, uint32_t& bits, sim::Fixed& amount);
void weapon_attribute_bonus(const data::Catalog& cat, const std::string& weapon_id,
                            std::uint32_t& bits, sim::Fixed& amount,
                            const data::UpgradeCatalog* up = nullptr,
                            const std::vector<std::string>* researched = nullptr);

void order_splash_rings(std::vector<std::pair<double, double>>& rings);

sim::BuildVerb worker_build_verb(const data::Catalog& cat, const std::string& worker_unit_id);

sim::Unit make_unit(const data::Catalog& cat, const std::string& unit_id,
                    int player, sim::Fixed x = sim::Fixed(),
                    sim::Fixed y = sim::Fixed());

bool arm_enabled_weapon(const data::Catalog& cat, sim::Unit& u, const std::string& weapon,
                        const sim::UnitRefold& refold = {});
bool apply_wander_behavior(const data::Catalog& cat, sim::Unit& u, const std::string& beh);

inline constexpr float kPlacedStructureFacing = 3.9253f;
inline constexpr float kUnauthoredFacing = 4.712389f;

inline bool loose_facing_old() {
    static const bool v = std::getenv("OMC_SCRIPT_CREATE_FACING_OLD") != nullptr;
    return v;
}

inline float placed_facing(bool structure, bool resource, float rotation,
                           float structure_facing = kPlacedStructureFacing) {
    if (structure || resource) return structure_facing;
    const float kTwoPi = 6.2831853f, kHalfPi = 1.5707963f;
    float f = rotation - kHalfPi;
    while (f < 0.0f) f += kTwoPi;
    while (f >= kTwoPi) f -= kTwoPi;
    return f;
}

bool stowed_area_old();
void widen_weapon_area(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& weapon,
                       const std::vector<std::string>& held, sim::Unit::WeaponArea& area);

}
