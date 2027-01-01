#pragma once

#include <cstdint>
#include <vector>

#include "omc/sim/types.hpp"

namespace omc::sim {

class World;

inline constexpr std::uint8_t kNoWeaponSlot = 0xFF;

struct TapDamage {
    std::uint32_t attacker = kNoTarget, target = 0;
    std::int32_t player = -1;
    std::uint32_t effect = 0;
    Fixed amount, attempted;
    std::uint8_t kind = 0, slot = kNoWeaponSlot;
    bool fatal = false;
};

struct DamageSource {
    std::uint32_t effect = 0;
    std::uint8_t slot = kNoWeaponSlot;
};

template <class T>
class ValueScope {
public:
    ValueScope(T& now, T next) : now_(now), saved_(now) { now = next; }
    ~ValueScope() { now_ = saved_; }
    ValueScope(const ValueScope&) = delete;
    ValueScope& operator=(const ValueScope&) = delete;

private:
    T& now_;
    T saved_;
};

using DamageSourceScope = ValueScope<DamageSource>;

bool damage_events_old();

struct DamageTap {
    static bool by_player_alone(const World& world, std::uint32_t target, std::uint32_t attacker, std::int32_t player);
    static void note(World& world, std::uint32_t target, std::uint32_t attacker, Fixed vitals_before, Fixed attempted, std::uint8_t kind);
    static void note(World& world, std::uint32_t target, std::uint32_t attacker, std::int32_t player, Fixed vitals_before, Fixed attempted,
                     std::uint8_t kind);
    static std::vector<TapDamage> take(World& world);
};

}
