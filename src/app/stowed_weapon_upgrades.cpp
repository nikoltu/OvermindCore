#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

#include "omc/rules/ability.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app {

using sim::Fixed;

static void fold_weapon_block(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& weapon,
                              const std::vector<std::string>& researched, sim::Unit::BurrowWeapon& w,
                              const std::vector<std::string>* held) {
    const FoldSpan span = fold_span(researched, held);
    if (const auto eff = cat.weapon_damage_effect_id(weapon)) {
        const int hits = std::max(1, cat.weapon_hit_count(weapon).value_or(1));
        const double per_hit = w.damage.to_double() / hits;
        w.damage = Fixed::from_double(data::fold_upgrade_field(up, researched, "Effect", *eff, "Amount", per_hit) * hits);
    }
    std::uint32_t base_attr = 0, attr = 0;
    Fixed base_bonus, bonus;
    weapon_attribute_bonus(cat, weapon, base_attr, base_bonus, &up, &span.before);
    weapon_attribute_bonus(cat, weapon, attr, bonus, &up, &span.all);
    if (attr != base_attr) w.bonus_attr = attr;
    w.bonus_amount = w.bonus_amount + bonus - base_bonus;
    if (const auto eff = cat.weapon_damage_effect_id(weapon); eff && write_touches(up, researched, "Effect", *eff, "AttributeBonus")) {
        w.bonus_attr = attr;
        w.bonus_amount = bonus;
    }
    if (!stowed_area_old()) widen_weapon_area(cat, up, weapon, held ? *held : researched, w.area);
    w.range = Fixed::from_double(data::fold_upgrade_field(up, researched, "Weapon", weapon, "Range", w.range.to_double()));
    w.acquire = Fixed::from_double(
        data::fold_upgrade_field(up, researched, "Weapon", weapon, "MinScanRange", w.acquire.to_double()));
    const double seed = cat.scalar_num("CWeapon", weapon, "RateMultiplier").value_or(1.0);
    if (set_written_period(cat, up, span, researched, weapon, w.period)) return;
    const double slower = fold_period(cat, up, researched, held ? *held : researched, weapon);
    if (slower != 1.0) w.period = Fixed::from_double(w.period.to_double() * slower);
    if (seed <= 0.0) return;
    const auto rate_after = [&](const std::vector<std::string>& list) {
        double rate = seed;
        for (const std::string& id : list) {
            if (!up.contains(id)) continue;
            const data::UpgradeEffect* last = nullptr;
            for (const data::UpgradeEffect& e : up.resolve(id))
                if (e.catalog == "Weapon" && e.field == "RateMultiplier" && e.entry == weapon) last = &e;
            if (last) rate = last->apply(rate);
        }
        return rate;
    };
    const double was = rate_after(span.before), rate = rate_after(span.all);
    if (was > 0.0 && rate > 0.0 && rate != was && w.period.raw() > 0) w.period = w.period / Fixed::from_double(rate / was);
}

void fold_burrowed_weapon(const data::Catalog& cat, const data::UpgradeCatalog& up,
                          const std::vector<std::string>& researched, sim::Unit& u,
                          const std::vector<std::string>* held) {
    static const bool kOld = std::getenv("OMC_BURROW_WEAPON_UPGRADE_OLD") != nullptr;
    if (kOld || !u.has_burrowed_wpn || u.burrowed_wpn.id.empty()) return;
    if (u.burrowed_wpn_on) u.swap_burrow_weapon();
    fold_weapon_block(cat, up, u.burrowed_wpn.id, researched, u.burrowed_wpn, held);
    if (u.burrowed_wpn_on) u.swap_burrow_weapon();
}

void fold_toggled_weapon(const data::Catalog& cat, const data::UpgradeCatalog& up,
                         const std::vector<std::string>& researched, sim::Unit& u,
                          const std::vector<std::string>* held) {
    static const bool kOld = std::getenv("OMC_TOGGLE_WEAPON_UPGRADE_OLD") != nullptr;
    if (kOld || !u.has_toggle_wpn || u.wpn_id.empty()) return;
    if (u.toggle_wpn_on) u.swap_weapon_block(u.toggle_wpn);
    fold_weapon_block(cat, up, u.wpn_id, researched, u.toggle_wpn, held);
    if (u.toggle_wpn_on) u.swap_weapon_block(u.toggle_wpn);
}

}
