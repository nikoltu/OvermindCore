#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

namespace omc::sim {

const UnitCharge* World::unit_charge(std::uint32_t ability) const {
    for (const UnitCharge& c : rules_.unit_charges)
        if (c.ability == ability) return &c;
    return nullptr;
}

std::string World::unit_charge_link(const UnitCharge& charge, uint32_t unit) {
    return charge.per_unit ? charge.spec.link + "#" + std::to_string(unit) : charge.spec.link;
}

int32_t World::unit_charge_count(uint32_t unit, std::uint32_t ability) const {
    const UnitCharge* c = unit_charge(ability);
    if (!c || unit >= units_.size()) return 0;
    return charge_pool_count(units_[unit].player, unit_charge_link(*c, unit), c->spec.start, c->spec.max, c->spec.start_ticks,
                             c->spec.use_ticks);
}

void World::give_unit_charge(uint32_t unit, std::uint32_t ability, int32_t n) {
    const UnitCharge* c = unit_charge(ability);
    if (!c || unit >= units_.size()) return;
    const int32_t player = units_[unit].player;
    const std::string link = unit_charge_link(*c, unit);
    ChargePool* p = &open_charge_pool(player, link, c->spec.start, c->spec.max, c->spec.start_ticks, c->spec.use_ticks);
    advance_charge_pool(*p, tick_);
    p->count = std::clamp(p->count + n, 0, p->max);
    if (p->count >= p->max) p->next_tick = -1;
    else if (p->next_tick < 0 && p->use_ticks > 0) p->next_tick = tick_ + p->use_ticks;
}

Fixed World::restock_left(uint32_t unit, std::uint32_t ability) const {
    for (const Restock& r : production_.restocks)
        if (r.unit == unit && r.ability == ability && r.total.raw() > 0) return r.timer / r.total;
    return Fixed();
}

bool World::begin_restock(uint32_t unit, std::uint32_t ability, const TrainRow& row, Fixed time, bool automatic) {
    if (unit >= units_.size() || row.effect == kNoEffect) return false;
    const Unit& u = units_[unit];
    if (!u.alive || u.constructing || u.player < 0) return false;
    for (const Restock& r : production_.restocks)
        if (r.unit == unit) return false;
    EffectContext ctx;
    ctx.source = ctx.target = unit;
    ctx.origin = u.player;
    ctx.sx = ctx.tx = u.x;
    ctx.sy = ctx.ty = u.y;
    if (!effect_would_pass(row.effect, ctx, 0)) return false;
    Player& p = player(u.player);
    CmdError why = CmdError::None;
    if (!train_row_ready(u.player, row)) why = CmdError::Cooldown;
    else if (p.minerals < row.minerals) why = CmdError::NotEnoughMinerals;
    else if (p.gas < row.gas) why = CmdError::NotEnoughVespene;
    if (why != CmdError::None) {
        if (!automatic) refuse(u.player, why);
        return false;
    }
    p.minerals -= row.minerals;
    p.gas -= row.gas;
    spend_train_row(u.player, row);
    production_.restocks.push_back(Restock{unit, ability, time, time, row.effect, row.minerals, row.gas,
                                          row.charge_max > 0 ? row.charge : std::string(), row.charge_use});
    return true;
}

void World::step_restocks(Fixed dt) {
    if (rules_.restock && tick_ % kScanPeriod == 0)
        for (uint32_t id = 0; id < uint32_t(units_.size()); ++id)
            if (units_[id].alive && units_[id].player >= 0) rules_.restock(id, std::string(), true);
    for (std::size_t i = 0; i < production_.restocks.size();) {
        Restock& r = production_.restocks[i];
        const bool gone = !units_[r.unit].alive;
        if (!gone) r.timer = r.timer - dt;
        if (!gone && r.timer.raw() > 0) {
            ++i;
            continue;
        }
        const Restock done = r;
        production_.restocks.erase(production_.restocks.begin() + std::ptrdiff_t(i));
        const Unit& u = units_[done.unit];
        if (gone) {
            if (!rules_.research_dies_with_host) continue;
            player(u.player).minerals += done.minerals;
            player(u.player).gas += done.gas;
            static const bool kChargeOld = std::getenv("OMC_RESTOCK_CHARGE_OLD") != nullptr;
            ChargePool* p = kChargeOld || done.charge.empty() ? nullptr : find_charge_pool_mut(u.player, done.charge);
            if (p) {
                advance_charge_pool(*p, tick_);
                p->count = std::min(p->count + done.charge_use, p->max);
                if (p->count >= p->max) p->next_tick = -1;
            }
            continue;
        }
        EffectContext ctx;
        ctx.source = ctx.target = done.unit;
        ctx.origin = u.player;
        ctx.sx = ctx.tx = u.x;
        ctx.sy = ctx.ty = u.y;
        execute_effect(done.effect, ctx);
    }
}

}
