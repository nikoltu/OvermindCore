#include "omc/ai/strength.hpp"

#include <algorithm>

#include "omc/sim/combat.hpp"
#include "omc/sim/world.hpp"

namespace omc::ai {

using sim::Fixed;
using sim::Unit;

namespace {

constexpr std::int64_t kCertain = 1000000;

const Fighter::Gun* gun_for(const Fighter& f, bool air) {
    const std::uint32_t plane = air ? 2u : 1u;
    const bool first = (f.guns[0].planes & plane) != 0, second = (f.guns[1].planes & plane) != 0;
    if (second && (!first || f.guns[1].range > f.guns[0].range)) return &f.guns[1];
    return first ? &f.guns[0] : nullptr;
}

std::int64_t vitality(const Fighter& f) {
    return std::max<std::int64_t>(1, (std::int64_t(f.life.raw()) + f.shields.raw()) >> 6);
}

std::int64_t damage_rate(const Fighter& a, const Fighter& t) {
    const Fighter::Gun* g = gun_for(a, t.flying);
    if (!g) return 0;
    if (a.speed.raw() <= 0) {
        const Fighter::Gun* back = gun_for(t, a.flying);
        if (back && back->range > g->range + Fixed::from_int(1)) return 0;
    }
    Fixed base = g->damage;
    if ((t.attributes & g->bonus_attr) != 0) base = base + g->bonus;
    const std::int64_t on_life = std::max(base - t.armor * g->armor_reduction, sim::min_damage()).raw();
    const std::int64_t on_shields = std::max(base - t.shield_armor * g->armor_reduction, sim::min_damage()).raw();
    const std::int64_t life = std::max(1, t.life.raw()), shields = std::max(0, t.shields.raw());
    const std::int64_t shot = (on_life * life + on_shields * shields) / (life + shields) * g->hits;
    return ((shot << Fixed::kShift) / g->period.raw()) >> 4;
}

struct Side {
    std::int64_t vitality = 0, rate = 0, range = 0, speed = 0;
};

Side measure(const std::vector<Fighter>& us, const std::vector<Fighter>& them) {
    Side s;
    std::int64_t guns = 0, all = 0;
    for (const Fighter& t : them) all += vitality(t);
    for (const Fighter& a : us) {
        if (!a.armed()) continue;
        s.vitality += vitality(a);
        std::int64_t sum = 0;
        for (const Fighter& t : them) sum += vitality(t) * damage_rate(a, t);
        s.rate += sum / std::max<std::int64_t>(1, all);
        s.range += a.range().raw();
        s.speed += a.speed.raw();
        ++guns;
    }
    if (guns > 0) {
        s.range /= guns;
        s.speed /= guns;
    }
    return s;
}

void open_fire_first(const Side& far, Side& near) {
    if (far.range <= near.range) return;
    const std::int64_t closing = std::max<std::int64_t>(1, far.speed + near.speed);
    const std::int64_t lost = far.rate * (far.range - near.range) / closing / 4;
    near.vitality -= std::min(lost, near.vitality * 3 / 4);
}

}

Fixed Fighter::range() const {
    Fixed r;
    for (const Gun& g : guns)
        if (g.planes != 0) r = std::max(r, g.range);
    return r;
}

Fighter fighter_of(const sim::World& w, const Unit& u) {
    Fighter f;
    f.life = u.hp;
    f.shields = u.shields;
    f.armor = u.armor;
    f.shield_armor = u.shield_armor;
    f.speed = u.speed;
    f.radius = u.radius;
    f.attributes = u.attributes;
    f.flying = u.flying;
    const Fixed extra = w.weapon_range_bonus(u), ranged = w.ranged_range_bonus(u);
    if (u.wpn_damage.raw() > 0 && u.wpn_period.raw() > 0)
        f.guns[0] = Fighter::Gun{u.wpn_damage, u.wpn_period, u.wpn_range + extra + (u.wpn_melee ? Fixed() : ranged), u.wpn_bonus_amount,
                                 u.wpn_armor_reduction, u.wpn_bonus_attr, u.wpn_target_filter & 3u, std::max(1, u.wpn_hits)};
    if (u.wpn2_damage.raw() > 0 && u.wpn2_period.raw() > 0)
        f.guns[1] = Fighter::Gun{u.wpn2_damage, u.wpn2_period, u.wpn2_range + extra + (u.wpn2_melee ? Fixed() : ranged), u.wpn2_bonus_amount,
                                 u.wpn2_armor_reduction, u.wpn2_bonus_attr, u.wpn2_target_filter & 3u, std::max(1, u.wpn2_hits)};
    return f;
}

std::int64_t odds_percent(const std::vector<Fighter>& ours, const std::vector<Fighter>& theirs) {
    Side a = measure(ours, theirs), b = measure(theirs, ours);
    if (a.rate <= 0) return 0;
    if (b.rate <= 0) return kCertain;
    const Side a0 = a;
    open_fire_first(b, a);
    open_fire_first(a0, b);
    const std::int64_t mine = a.rate * a.vitality, his = std::max<std::int64_t>(1, b.rate * b.vitality);
    if (mine / his >= kCertain / 100) return kCertain;
    return mine >= (std::int64_t(1) << 56) ? mine / std::max<std::int64_t>(1, his / 100) : mine * 100 / his;
}

}
