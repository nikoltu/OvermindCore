#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "omc/core/fixed.hpp"
#include "omc/sim/types.hpp"

namespace omc::app {
struct MatchBytes;
}

namespace omc::sim {

class World;

struct AbilitySpec {
    int32_t effect = -1;
    Fixed energy_cost;
    Fixed cooldown;
    std::uint32_t req_attr_mask = 0;
    std::uint32_t exc_attr_mask = 0;
    bool require_energy = false;
    bool require_energy_pool = false;
    std::vector<VitalGate> vital_gates{};
    Fixed life_cost{};
};

class AbilitySystem {
    friend struct app::MatchBytes;
public:
    int32_t add(AbilitySpec spec) {
        specs_.push_back(spec);
        return int32_t(specs_.size()) - 1;
    }
    std::size_t count() const { return specs_.size(); }
    int32_t effect_of(int32_t ability) const {
        return ability >= 0 && std::size_t(ability) < specs_.size() ? specs_[std::size_t(ability)].effect : -1;
    }

    Fixed cooldown_left(const World& world, std::uint32_t caster, int32_t ability) const;
    bool ready(const World& world, std::uint32_t caster, int32_t ability) const;
    bool energy_short(const World& world, std::uint32_t caster, int32_t ability) const;

    static bool cost_at_order() {
        static const bool v = std::getenv("OMC_CAST_COST_AT_ORDER_OLD") != nullptr;
        return v;
    }
    const AbilitySpec* spec(int32_t ability) const {
        return ability >= 0 && std::size_t(ability) < specs_.size() ? &specs_[std::size_t(ability)] : nullptr;
    }

    bool castable(const World& world, std::uint32_t caster, int32_t ability, std::uint32_t target) const;

    bool try_cast(World& world, std::uint32_t caster, int32_t ability, std::uint32_t target, bool queued = false,
                  const CastCost* extra = nullptr, bool by_script = false);

    bool try_cast_point(World& world, std::uint32_t caster, int32_t ability, Fixed tx, Fixed ty, bool queued = false,
                        const CastCost* extra = nullptr, bool by_script = false);

private:
    static CastCost deferred_cost(const AbilitySpec& s, const CastCost* extra) {
        CastCost pay = extra ? *extra : CastCost{};
        pay.energy = s.energy_cost;
        pay.life = s.life_cost;
        if (!extra) pay.cooldown = s.cooldown;
        return pay;
    }

    std::vector<AbilitySpec> specs_;
};

}
