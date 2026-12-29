#include "omc/sim/script_access.hpp"

#include <algorithm>
#include <iterator>

namespace omc::sim {

Fixed ScriptAccess::ability_cooldown(const World& world, std::uint32_t caster, std::uint32_t tag) {
    Fixed out{};
    if (caster >= world.units_.size() || !tag) return out;
    for (std::size_t slot = 0; slot < world.abilities_.size(); ++slot) {
        if (world.abilities_[slot].abil_tag != tag) continue;
        const Fixed left = world.ability_cooldown_left(caster, int32_t(slot));
        if (left > out) out = left;
    }
    return out;
}

void ScriptAccess::set_ability_cooldown(World& world, std::uint32_t caster, std::uint32_t tag, Fixed left) {
    if (caster >= world.units_.size() || !tag) return;
    const auto tagged = [&world, tag](int32_t slot) {
        return slot >= 0 && std::size_t(slot) < world.abilities_.size() && world.abilities_[std::size_t(slot)].abil_tag == tag;
    };
    Unit& u = world.units_[caster];
    const bool none = left.raw() <= 0;
    bool set = false;
    for (auto it = u.ability_cd.begin(); it != u.ability_cd.end();) {
        if (!tagged(it->first)) {
            ++it;
            continue;
        }
        set = true;
        if (none) {
            it = u.ability_cd.erase(it);
        } else {
            it->second = left;
            ++it;
        }
    }
    if (none) {
        for (auto it = u.defer_cd.begin(); it != u.defer_cd.end();) it = tagged(it->slot) ? u.defer_cd.erase(it) : std::next(it);
        return;
    }
    for (std::size_t slot = 0; !set && slot < world.abilities_.size(); ++slot)
        if (world.abilities_[slot].abil_tag == tag) {
            world.arm_ability_cooldown(caster, int32_t(slot), left);
            set = true;
        }
}

void ScriptAccess::set_ability_enabled(World& world, std::uint32_t unit, std::uint32_t tag, std::uint32_t orders, bool on) {
    if (unit >= world.units_.size() || !tag) return;
    Unit& u = world.units_[unit];
    const auto it = std::lower_bound(u.abils_off.begin(), u.abils_off.end(), tag);
    const bool off = it != u.abils_off.end() && *it == tag;
    if (on) {
        if (off) u.abils_off.erase(it);
        u.orders_off &= ~orders;
        return;
    }
    if (!off) u.abils_off.insert(it, tag);
    u.orders_off |= orders;
}

std::string ScriptAccess::queued_type(const World& world, std::uint32_t producer, std::int32_t index) {
    int32_t n = 0;
    for (const auto& p : world.production_.pending)
        if (p.producer == producer && World::queue_entry(p) && n++ == index) return p.proto.catalog_id;
    return {};
}

}
