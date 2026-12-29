#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/rules/ability.hpp"
#include "omc/data/actor_catalog.hpp"
#include "omc/render/actor.hpp"

namespace omc::sim {
class World;
}

namespace omc::app {

int power_validator_passes(const data::Catalog& cat, const sim::World& w, std::uint32_t unit, const std::string& vid,
                           DeathValidatorCache& cache);

std::vector<data::ActorRule> answer_death_filters(const data::Catalog& cat, const std::vector<data::ActorRule>& rules,
                                                  const sim::World& w, std::uint32_t unit,
                                                  const render::ActorInstance* actor, DeathValidatorCache& cache);

}
