#include "omc/rules/upgrade_levels.hpp"

#include <algorithm>

#include "omc/data/catalog.hpp"
#include "omc/data/upgrades.hpp"
#include "omc/rules/ability.hpp"

namespace omc::app {

namespace {

using sim::Fixed;
using sim::Unit;

struct Change {
    const Unit& had;
    const Unit& left;
    Unit& u;

    void move(Fixed Unit::*f) const { shift(had.*f, left.*f, u.*f); }

    static void shift(Fixed had, Fixed left, Fixed& now) { now = now == had ? left : now + (left - had); }
    static void shift(std::int32_t had, std::int32_t left, std::int32_t& now) { now += left - had; }

    static void area(const Unit::WeaponArea& had, const Unit::WeaponArea& left, Unit::WeaponArea& now) {
        shift(had.splash_inner, left.splash_inner, now.splash_inner);
        shift(had.splash_mid, left.splash_mid, now.splash_mid);
        shift(had.splash_outer, left.splash_outer, now.splash_outer);
        shift(had.splash_line_count, left.splash_line_count, now.splash_line_count);
        shift(had.splash_line_first, left.splash_line_first, now.splash_line_first);
        shift(had.splash_line_step, left.splash_line_step, now.splash_line_step);
        shift(had.splash_line_radius, left.splash_line_radius, now.splash_line_radius);
        if (had.splash_line_from_source != left.splash_line_from_source) now.splash_line_from_source = left.splash_line_from_source;
        for (int k = 0; k < 2; ++k) shift(had.arc_radius[k], left.arc_radius[k], now.arc_radius[k]);
    }

    static void stowed(const Unit::BurrowWeapon& had, const Unit::BurrowWeapon& left, Unit::BurrowWeapon& now) {
        if (had.id != left.id || had.id != now.id) return;
        shift(had.damage, left.damage, now.damage);
        shift(had.period, left.period, now.period);
        shift(had.range, left.range, now.range);
        shift(had.acquire, left.acquire, now.acquire);
        shift(had.bonus_amount, left.bonus_amount, now.bonus_amount);
        if (had.bonus_attr != left.bonus_attr) now.bonus_attr = left.bonus_attr;
        area(had.area, left.area, now.area);
    }

    void body() const {
        for (Fixed Unit::*f : {&Unit::armor, &Unit::armor_level, &Unit::shield_armor, &Unit::speed, &Unit::accel, &Unit::speed_mult_creep,
                               &Unit::burrow_speed, &Unit::life_regen, &Unit::life_regen_delay, &Unit::shield_regen_rate, &Unit::shield_regen_delay,
                               &Unit::energy_regen, &Unit::sight, &Unit::unload_period, &Unit::cloak_drain, &Unit::acquire_range})
            move(f);
        if (had.cloak_free != left.cloak_free) u.cloak_free = left.cloak_free;
        if (had.can_burrow_move != left.can_burrow_move) u.can_burrow_move = left.can_burrow_move;
        shift(had.cargo_space, left.cargo_space, u.cargo_space);
        shift(had.cargo_count, left.cargo_count, u.cargo_count);
    }

    void vitals() const {
        const Fixed life = left.hp_max - had.hp_max, shields = left.shields_max - had.shields_max;
        if (life.raw() != 0) {
            const bool living = u.hp.raw() > 0;
            u.hp_max = u.hp_max + life;
            u.hp = u.hp + life;
            if (living && u.hp.raw() <= 0) u.hp = std::min(u.hp_max, Fixed::from_int(1));
        }
        if (shields.raw() != 0) {
            u.shields_max = u.shields_max + shields;
            u.shields = std::max(Fixed(), u.shields + shields);
        }
        u.energy_max = u.energy_max + (left.energy_max - had.energy_max);
        u.energy = std::min(u.energy_max, std::max(Fixed(), u.energy + (left.energy - had.energy)));
    }

    void weapons() const {
        if (had.wpn_id == left.wpn_id && had.wpn_id == u.wpn_id) {
            for (Fixed Unit::*f : {&Unit::wpn_damage, &Unit::wpn_range, &Unit::wpn_min_range, &Unit::wpn_period, &Unit::wpn_bonus_amount}) move(f);
            if (had.wpn_bonus_attr != left.wpn_bonus_attr) u.wpn_bonus_attr = left.wpn_bonus_attr;
            Unit::WeaponArea now = u.first_area();
            area(had.first_area(), left.first_area(), now);
            u.set_first_area(now);
        }
        if (had.wpn2_id == left.wpn2_id && had.wpn2_id == u.wpn2_id) {
            for (Fixed Unit::*f : {&Unit::wpn2_damage, &Unit::wpn2_range, &Unit::wpn2_min_range, &Unit::wpn2_period, &Unit::wpn2_bonus_amount}) move(f);
            if (had.wpn2_bonus_attr != left.wpn2_bonus_attr) u.wpn2_bonus_attr = left.wpn2_bonus_attr;
            area(had.wpn2_area, left.wpn2_area, u.wpn2_area);
        }
    }
};

}

void change_upgrades_of(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::vector<std::string>& had,
                        const std::vector<std::string>& left, sim::Unit& u) {
    if (u.catalog_id.empty() || !cat.find("CUnit", u.catalog_id)) return;
    const Unit before = make_unit_upgraded(cat, up, u.catalog_id, u.player, had), after = make_unit_upgraded(cat, up, u.catalog_id, u.player, left);
    const bool swapped = u.burrowed_wpn_on;
    if (swapped) u.swap_burrow_weapon();
    const Change c{before, after, u};
    c.body();
    c.vitals();
    c.weapons();
    if (swapped) u.swap_burrow_weapon();
    Change::stowed(before.burrowed_wpn, after.burrowed_wpn, u.burrowed_wpn);
    Change::stowed(before.toggle_wpn, after.toggle_wpn, u.toggle_wpn);
}

}
