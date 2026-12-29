#pragma once
#include <cstdint>
#include <string>

#include "omc/sim/world.hpp"

namespace omc::sim {

struct ScriptAccess {
    static Fixed ability_cooldown(const World& world, std::uint32_t caster, std::uint32_t tag);
    static void set_ability_cooldown(World& world, std::uint32_t caster, std::uint32_t tag, Fixed left);
    static void set_ability_enabled(World& world, std::uint32_t unit, std::uint32_t tag, std::uint32_t orders, bool on);
    static std::string queued_type(const World& world, std::uint32_t producer, std::int32_t index);
};

}
