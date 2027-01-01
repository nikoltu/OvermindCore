#include "omc/sim/ability_system.hpp"

#include <cstdint>

#include "omc/sim/behavior_senses.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/script_access.hpp"
#include "omc/sim/world.hpp"

namespace omc::sim {

static Fixed energy_price(const World& world, const Unit& u, const AbilitySpec& s) {
    return behavior_scaled(u, &BehaviorExtras::energy_cost, RuleAccess::cast_energy(world, u, s.effect, s.energy_cost));
}

Fixed AbilitySystem::cooldown_left(const World& world, std::uint32_t caster, int32_t ability) const {
    return ability < 0 || std::size_t(ability) >= specs_.size() ? Fixed() : ScriptAccess::shared_cooldown(world, caster, specs_[ability].effect);
}

bool AbilitySystem::ready(const World& world, std::uint32_t caster, int32_t ability) const {
    if (ability < 0 || std::size_t(ability) >= specs_.size()) return false;
    return ScriptAccess::shared_cooldown(world, caster, specs_[ability].effect).raw() <= 0;
}

bool AbilitySystem::energy_short(const World& world, std::uint32_t caster, int32_t ability) const {
    if (ability < 0 || std::size_t(ability) >= specs_.size() || caster >= world.units().size()) return false;
    const AbilitySpec& s = specs_[ability];
    return s.energy_cost.raw() > 0 && world.units()[caster].energy < energy_price(world, world.units()[caster], s);
}

static bool gates_pass(const World& world, const AbilitySpec& s, std::uint32_t caster, std::uint32_t target) {
    for (const VitalGate& g : s.vital_gates) {
        const std::uint32_t who = g.on_caster ? caster : target;
        if (who < world.units().size() && !vital_gate_passes(g, world.units()[who])) return false;
    }
    return true;
}

bool AbilitySystem::castable(const World& world, std::uint32_t caster, int32_t ability, std::uint32_t target) const {
    if (ability < 0 || std::size_t(ability) >= specs_.size()) return false;
    if (caster >= world.units().size() || !ready(world, caster, ability)) return false;
    const AbilitySpec& s = specs_[ability];
    if (target < world.units().size()) {
        const Unit& t = world.units()[target];
        if ((t.attributes & s.req_attr_mask) != s.req_attr_mask || (t.attributes & s.exc_attr_mask)) return false;
        if (s.require_energy && t.energy.raw() <= 0) return false;
        if (s.require_energy_pool && t.energy_max.raw() <= 0) return false;
    }
    if (!gates_pass(world, s, caster, target)) return false;
    const Unit& c = world.units()[caster];
    if (s.life_cost.raw() > 0 && c.hp <= s.life_cost) return false;
    return s.energy_cost.raw() <= 0 || c.energy >= energy_price(world, c, s);
}

bool AbilitySystem::try_cast(World& world, std::uint32_t caster, int32_t ability, std::uint32_t target, bool queued,
                             const CastCost* extra, bool by_script) {
    if (ability < 0 || std::size_t(ability) >= specs_.size()) return false;
    if (caster >= world.units().size()) return false;
    if (!ready(world, caster, ability)) return false;
    const AbilitySpec& s = specs_[ability];
    if (target < world.units().size()) {
        const Unit& t = world.units()[target];
        if ((t.attributes & s.req_attr_mask) != s.req_attr_mask) return false;
        if (t.attributes & s.exc_attr_mask) return false;
        if (s.require_energy && t.energy.raw() <= 0) return false;
        if (s.require_energy_pool && t.energy_max.raw() <= 0) return false;
    }
    if (!gates_pass(world, s, caster, target)) return false;
    if (!cost_at_order()) {
        const Unit& c = world.units()[caster];
        if (s.life_cost.raw() > 0 && c.hp <= s.life_cost) return false;
        const Fixed energy = energy_price(world, c, s);
        if (energy.raw() > 0 && c.energy < energy) return false;
        CastCost pay = deferred_cost(s, extra);
        pay.energy = energy;
        return world.cast(caster, s.effect, target, queued, &pay, by_script);
    }
    if (s.life_cost.raw() > 0 && !world.spend_life(caster, s.life_cost)) return false;
    if (s.energy_cost.raw() > 0 && !world.spend_energy(caster, energy_price(world, world.units()[caster], s))) return false;
    world.cast(caster, s.effect, target, queued, nullptr, by_script);
    world.arm_ability_cooldown(caster, s.effect, s.cooldown);
    return true;
}

bool AbilitySystem::try_cast_point(World& world, std::uint32_t caster, int32_t ability, Fixed tx, Fixed ty, bool queued,
                                   const CastCost* extra, bool by_script) {
    if (ability < 0 || std::size_t(ability) >= specs_.size()) return false;
    if (caster >= world.units().size()) return false;
    if (!ready(world, caster, ability)) return false;
    const AbilitySpec& s = specs_[ability];
    if (!cost_at_order()) {
        static const bool kFreeOld = std::getenv("OMC_POINT_CAST_COST_OLD") != nullptr;
        if (!kFreeOld && (!gates_pass(world, s, caster, kNoTarget) || (s.life_cost.raw() > 0 && world.units()[caster].hp <= s.life_cost))) return false;
        const Fixed energy = energy_price(world, world.units()[caster], s);
        if (energy.raw() > 0 && world.units()[caster].energy < energy) return false;
        CastCost pay = deferred_cost(s, extra);
        pay.energy = energy;
        if (kFreeOld) pay.life = Fixed();
        return world.cast(caster, s.effect, tx, ty, queued, &pay, by_script);
    }
    if (s.energy_cost.raw() > 0 && !world.spend_energy(caster, energy_price(world, world.units()[caster], s))) return false;
    world.cast(caster, s.effect, tx, ty, queued, nullptr, by_script);
    world.arm_ability_cooldown(caster, s.effect, s.cooldown);
    return true;
}

}
