#include "omc/ai/melee_ai.hpp"

#include <cstdlib>
#include <utility>
#include <vector>

#include "omc/sim/world.hpp"

namespace omc::ai {

using sim::Fixed;
using sim::OrderType;
using sim::Unit;

MeleeAI::MeleeAI(int player, MeleeConfig cfg)
    : player_(player), cfg_(std::move(cfg)) {}

void MeleeAI::set_base(MeleeBase base) { base_ = std::move(base); }

bool MeleeAI::is_worker(uint32_t id) const {
    for (uint32_t w : base_.workers)
        if (w == id) return true;
    return false;
}

bool MeleeAI::is_structure(uint32_t id) const {
    if (id == base_.producer || id == base_.depot) return true;
    for (uint32_t s : base_.structures)
        if (s == id) return true;
    return false;
}

static bool summoned_unit(const Unit& u) {
    for (const sim::BehaviorInstance& b : u.behaviors)
        if (b.summoned && (b.permanent || b.timer.raw() > 0)) return true;
    return false;
}

bool MeleeAI::is_army(const Unit& u) const {
    static const bool kSummonedOld = std::getenv("OMC_SUMMONED_AI_OLD") != nullptr;
    static const bool kSupplyOld = std::getenv("OMC_AI_ARMY_SUPPLY_OLD") != nullptr;
    return u.alive && u.player == player_ && u.speed.raw() > 0 && !u.is_worker &&
           !is_worker(u.id) && !is_structure(u.id) && !is_inject_queen(u.id) &&
           (kSummonedOld || !summoned_unit(u)) &&
           (kSupplyOld || (u.supply_provides.raw() <= 0 && u.spawn_parent == sim::kNoTarget));
}

bool MeleeAI::is_inject_queen(uint32_t id) const {
    for (const auto& q : queen_hall_)
        if (q.first == id) return true;
    return false;
}

bool MeleeAI::evicting(const Unit& u) const {
    return respect_evict_ && !u.orders.empty() && u.orders.front().type == OrderType::Move && u.orders.front().evict;
}

bool MeleeAI::own_dropoff(const sim::World& w) const {
    for (const Unit& d : w.units())
        if (d.alive && d.player == player_ && d.drop_off_ground && !d.constructing && d.speed.raw() == 0 && !d.is_worker &&
            d.resource_left <= 0)
            return true;
    return false;
}

std::vector<uint32_t> MeleeAI::own_halls(const sim::World& w, bool spawners_only) const {
    std::vector<uint32_t> out;
    for (const Unit& d : w.units())
        if (d.alive && d.player == player_ && d.drop_off_ground && !d.constructing && d.speed.raw() == 0 && !d.is_worker &&
            !d.is_gas && d.resource_left <= 0 && (!spawners_only || d.spawner_proto >= 0))
            out.push_back(d.id);
    return out;
}

int MeleeAI::bases(const sim::World& w) const {
    int n = 1;
    const Fixed r = cfg_.expansion_occupied_radius;
    for (const auto& site : cfg_.expansion_sites)
        for (const Unit& d : w.units()) {
            if (!d.alive || d.player != player_ || !d.drop_off_ground || d.speed.raw() != 0 || d.is_gas) continue;
            const Fixed dx = d.x - site.first, dy = d.y - site.second;
            if (dx * dx + dy * dy <= r * r) { ++n; break; }
        }
    return n;
}

int MeleeAI::army_size(const sim::World& w) const {
    int n = 0;
    for (const Unit& u : w.units())
        if (is_army(u)) ++n;
    return n;
}

bool MeleeAI::afford(const sim::World& w, const BuildItem& it) const {
    const sim::Player& p = w.player(player_);
    const int n = it.count > 1 ? it.count : 1;
    return p.minerals >= it.minerals * n && p.gas >= it.gas * n;
}

bool MeleeAI::supply_ok(const sim::World& w, const BuildItem& it) const {
    const int n = it.count > 1 ? it.count : 1;
    const sim::Fixed need = it.proto.supply_uses * sim::Fixed::from_int(n);
    if (need.raw() <= 0) return true;
    return (w.supply_used(player_) + need) <= w.supply_max(player_);
}

void MeleeAI::update(sim::World& w) {
    if (multi_expand_ && (base_.depot >= w.units().size() || !w.unit(base_.depot).alive)) {
        const std::vector<uint32_t> halls = own_halls(w, false);
        if (!halls.empty()) {
            base_.depot = halls.front();
            base_.mineral = nearest_mineral(w, w.unit(base_.depot).x, w.unit(base_.depot).y);
        }
    }
    run_scout(w);
    prune_site_builds(w);
    run_workers(w);
    run_worker_transfer(w);
    run_gas(w);
    run_stock(w);
    if (w.player(player_).minerals >= cfg_.expansion_unit.minerals && hall_due(w)) run_multi_expand(w);
    run_production(w);
    if (multi_expand_) run_multi_expand(w);
    else run_expansion(w);
    if (larva_macro_) run_larva_macro(w);
    run_army(w);
}


}
