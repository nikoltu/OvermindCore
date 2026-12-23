#include "omc/sim/world.hpp"

#include <cstdlib>

namespace omc::sim {

bool innate_switched_off(const BehaviorInstance& b) {
    static const bool kOld = std::getenv("OMC_INNATE_DISABLED_OLD") != nullptr;
    return b.innate_full && b.disabled && !kOld;
}

bool innate_stats_old() {
    static const bool kOld = std::getenv("OMC_INNATE_STATS_OLD") != nullptr;
    return kOld;
}

void World::hold_innate_stats(BehaviorInstance& b) {
    if (b.innate_food.raw() == 0) b.innate_food = b.food;
    if (b.innate_life.raw() == 0) b.innate_life = b.life_max;
    b.food = b.life_max = Fixed();
}

void World::sync_innate_stats(Unit& u) {
    for (BehaviorInstance& b : u.behaviors) {
        if (b.innate_food.raw() == 0 && b.innate_life.raw() == 0) continue;
        const bool on = behavior_live(b);
        const Fixed food = on ? b.innate_food : Fixed(), life = on ? b.innate_life : Fixed();
        u.supply_provides = u.supply_provides + food - b.food;
        u.hp_max = u.hp_max + life - b.life_max;
        if (u.hp > u.hp_max) u.hp = u.hp_max;
        b.food = food;
        b.life_max = life;
    }
}

Fixed World::held_life(const Unit& u, bool innate_only) {
    Fixed s;
    if (innate_stats_old()) return s;
    for (const BehaviorInstance& b : u.behaviors)
        if (b.innate || !innate_only) s = s + b.life_max;
    return s;
}

void World::refresh_innate_disabled(Unit& u) const {
    static const bool kOld = std::getenv("OMC_INNATE_CONSTRUCT_OLD") != nullptr;
    if (kOld) return;
    for (BehaviorInstance& b : u.behaviors)
        if (b.innate_full && (b.off_constructing || !b.dis_roots.empty())) b.disabled = !innate_enabled(u, b);
    sync_innate_stats(u);
}

void World::refresh_morph_behaviors(Unit& u) const {
    static const bool kOld = std::getenv("OMC_MORPH_BEHAVIOR_STATE_OLD") != nullptr;
    if (kOld) return;
    for (BehaviorInstance& b : u.behaviors) {
        if (b.innate && !b.innate_full) continue;
        if (!b.dis_roots.empty() || (b.innate_full && b.off_constructing)) b.disabled = !innate_enabled(u, b);
    }
    sync_innate_stats(u);
}

static bool innate_attack_speed_old() {
    static const bool kOld = std::getenv("OMC_INNATE_ATK_SPEED_OLD") != nullptr;
    return kOld;
}

void World::hold_innate_attack_speed(BehaviorInstance& b) {
    if (innate_attack_speed_old()) return;
    b.innate_atk_speed = b.atk_speed_mult;
    b.atk_speed_mult = Fixed::from_int(1);
}

Fixed World::innate_attack_speed(const Unit& u) {
    const Fixed one = Fixed::from_int(1);
    Fixed m = one;
    if (innate_attack_speed_old()) return m;
    for (const BehaviorInstance& b : u.behaviors)
        if (b.innate && b.innate_atk_speed.raw() > 0 && b.innate_atk_speed.raw() != one.raw() && behavior_live(b))
            m = m * b.innate_atk_speed;
    return m;
}

}
