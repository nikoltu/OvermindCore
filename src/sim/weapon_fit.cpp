#include "omc/sim/rule_access.hpp"

#include <algorithm>

namespace omc::sim {

void RuleAccess::set_weapon_fit(World& w, WeaponFit fit, std::unordered_map<std::string, std::vector<std::uint32_t>> switches) {
    w.rules_.weapon_fit = std::move(fit);
    w.rules_.weapon_switches = std::move(switches);
}

bool RuleAccess::weapon_switches_active(const World& w, const Unit& u, std::uint32_t& active) {
    if (!w.rules_.weapon_fit || u.catalog_id.empty() || u.id >= w.units_.size() || &w.units_[u.id] != &u) return false;
    const auto list = w.rules_.weapon_switches.find(u.catalog_id);
    if (list == w.rules_.weapon_switches.end() ||
        w.effect_state_.innate_behaviors.find(u.catalog_id) == w.effect_state_.innate_behaviors.end())
        return false;
    active = 0;
    for (std::size_t i = 0; i < list->second.size() && i < 32; ++i)
        for (const BehaviorInstance& b : u.behaviors) {
            if (b.src != list->second[i] || b.stripped || (!b.permanent && b.timer.raw() <= 0)) continue;
            bool owner_asked = false;
            for (const std::uint16_t r : b.dis_roots) owner_asked = owner_asked || b.dis_ops[r].owner_need >= 0;
            if ((!b.checks_lost || owner_asked) && w.innate_enabled(u, b)) active |= 1u << i;
        }
    return true;
}

void RuleAccess::fit_switched_weapons(World& w, Unit& u) {
    std::uint32_t active = 0;
    if (!u.alive || !weapon_switches_active(w, u, active) || active == (u.wpn_switched & ~kWeaponsWritten)) return;
    const std::vector<std::string>& done = w.researched(u.player);
    const std::size_t folded = upgrades_below(w, u.player, u.upgrades_folded);
    const std::vector<std::string> applied(done.begin(), done.begin() + std::ptrdiff_t(folded));
    if (!w.rules_.weapon_fit(applied, u, active)) return;
    w.assign_weapon_side_fx(u);
    if (w.rules_.weapon_executor && u.wpn_effect == kNoEffect && (u.wpn_damage.raw() > 0 || u.wpn2_damage.raw() > 0))
        u.wpn_effect = w.ensure_weapon_effect();
}

}
