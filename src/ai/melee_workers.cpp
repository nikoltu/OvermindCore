#include "omc/ai/melee_ai.hpp"

#include <algorithm>
#include <cstdlib>
#include <vector>

#include "omc/sim/world.hpp"

namespace omc::ai {

using sim::Fixed;
using sim::Order;
using sim::OrderType;
using sim::Unit;

uint32_t MeleeAI::mineral_for_worker(const sim::World& w, uint32_t& hall) const {
    int best_def = -1000000;
    uint32_t best = sim::kNoTarget;
    for (uint32_t h : own_halls(w, false)) {
        const Unit& hu = w.units()[h];
        const int patches = patches_near(w, hu.x, hu.y, Fixed::from_int(10));
        if (patches <= 0) continue;
        int assigned = 0;
        for (const Unit& u : w.units())
            if (u.alive && u.player == player_ && u.is_worker && !u.gathers_gas && u.home_depot == h) ++assigned;
        const int def = 2 * patches - assigned;
        if (def > best_def) { best_def = def; best = h; }
    }
    if (best == sim::kNoTarget) return sim::kNoTarget;
    hall = best;
    return nearest_mineral(w, w.units()[best].x, w.units()[best].y);
}

int MeleeAI::worker_count(const sim::World& w) const {
    int n = 0;
    for (const Unit& u : w.units())
        if (u.alive && u.player == player_ && u.is_worker) ++n;
    return n;
}

void MeleeAI::run_workers(sim::World& w) {
    const std::size_t U = w.units().size();
    auto live_node = [&](uint32_t nid) {
        return nid < U && w.units()[nid].alive && w.units()[nid].resource_left > 0;
    };
    if (gather_needs_dropoff_ && !own_dropoff(w)) return;
    for (uint32_t id = 0; id < U; ++id) {
        Unit& u = w.unit(id);
        if (!u.alive || u.player != player_ || !u.is_worker) continue;
        if (id == scout_) continue;
        if (w.worker_committed(id)) continue;
        if (u.orders.empty()) {
            if (gas_orphans_mine_ && u.gathers_gas && u.carrying <= 0 &&
                (u.gather_target >= U || !w.units()[u.gather_target].alive || w.units()[u.gather_target].player != player_ ||
                 w.units()[u.gather_target].resource_left <= 0))
                u.gathers_gas = false;
            if (!live_node(u.gather_target)) {
                uint32_t hall = base_.depot;
                const uint32_t m = multi_expand_ && !u.gathers_gas ? mineral_for_worker(w, hall) : sim::kNoTarget;
                if (m != sim::kNoTarget) {
                    u.home_depot = hall;
                    u.gather_target = m;
                } else {
                    u.home_depot = base_.depot;
                    static const bool kDeadFieldOld = std::getenv("OMC_AI_GATHER_DEAD_OLD") != nullptr;
                    u.gather_target = (kDeadFieldOld || live_node(base_.mineral)) ? base_.mineral : sim::kNoTarget;
                }
            }
            w.issue(id, Order{OrderType::Gather, Fixed(), Fixed(), sim::kNoTarget});
        }
    }
}

void MeleeAI::run_worker_transfer(sim::World& w) {
    if (!worker_transfer_ || !multi_expand_) return;
    if (w.tick() - last_transfer_tick_ < 2 * sim::World::kTicksPerSecond) return;
    last_transfer_tick_ = w.tick();
    const std::vector<uint32_t> halls = own_halls(w, false);
    if (halls.size() < 2) return;
    static const bool kHallSurplusOld = std::getenv("OMC_AI_TRANSFER_HALL_SURPLUS_OLD") != nullptr;
    const Fixed r2 = Fixed::from_int(10) * Fixed::from_int(10);
    const std::size_t H = halls.size();
    std::vector<int> ideal(H, 0), patches(H, 0), assigned(H, 0);
    for (std::size_t i = 0; i < H; ++i) {
        const Unit& hu = w.units()[halls[i]];
        for (const Unit& m : w.units()) {
            if (!m.alive || m.player >= 0 || m.resource_left <= 0 || m.is_gas) continue;
            const Fixed dx = m.x - hu.x, dy = m.y - hu.y;
            if (dx * dx + dy * dy > r2) continue;
            ++patches[i];
            ideal[i] += m.miners_max > 0 ? m.miners_max : 2;
        }
    }
    std::vector<std::vector<uint32_t>> crew(H);
    for (const Unit& u : w.units()) {
        if (!u.alive || u.player != player_ || !u.is_worker || u.gathers_gas || u.id == scout_) continue;
        if (w.worker_committed(u.id) || evicting(u)) continue;
        if (u.orders.empty() || u.orders.front().type != OrderType::Gather) continue;
        for (std::size_t i = 0; i < H; ++i)
            if (u.home_depot == halls[i]) { crew[i].push_back(u.id); break; }
    }
    for (std::size_t i = 0; i < H; ++i) assigned[i] = int(crew[i].size());
    for (int tier = 0; tier < 2; ++tier) {
        auto cap = [&](std::size_t i) { return tier == 0 ? ideal[i] : ideal[i] + patches[i]; };
        for (std::size_t s = 0; s < H; ++s) {
            std::vector<uint32_t>& c = crew[s];
            std::stable_sort(c.begin(), c.end(), [&](uint32_t a, uint32_t b) {
                return (w.units()[a].carrying > 0) < (w.units()[b].carrying > 0);
            });
            while (assigned[s] > ideal[s] && !c.empty()) {
                std::size_t best = H;
                int best_room = 0;
                for (std::size_t d = 0; d < H; ++d) {
                    if (d == s || patches[d] <= 0) continue;
                    const int room = cap(d) - assigned[d];
                    if (tier == 1 && kHallSurplusOld && assigned[s] - ideal[s] <= assigned[d] - ideal[d] + 1) continue;
                    if (tier == 1 && !kHallSurplusOld && patches[s] > 0 &&
                        (assigned[s] - ideal[s]) * patches[d] <= (assigned[d] + 1 - ideal[d]) * patches[s])
                        continue;
                    if (room > best_room) { best_room = room; best = d; }
                }
                if (best == H) break;
                const uint32_t id = c.front();
                c.erase(c.begin());
                Unit& u = w.unit(id);
                const Unit& dh = w.units()[halls[best]];
                const uint32_t m = nearest_mineral(w, dh.x, dh.y);
                if (m == sim::kNoTarget) break;
                u.home_depot = halls[best];
                u.gather_target = m;
                w.issue(id, Order{OrderType::Gather, Fixed(), Fixed(), sim::kNoTarget});
                --assigned[s];
                ++assigned[best];
                ++workers_transferred_;
            }
        }
    }
}

int MeleeAI::patches_near(const sim::World& w, Fixed x, Fixed y, Fixed radius) const {
    const Fixed r2 = radius * radius;
    int n = 0;
    for (const Unit& u : w.units()) {
        if (!u.alive || u.player >= 0 || u.resource_left <= 0 || (multi_expand_ && u.is_gas)) continue;
        const Fixed dx = u.x - x, dy = u.y - y;
        if (dx * dx + dy * dy <= r2) ++n;
    }
    return n;
}

uint32_t MeleeAI::nearest_mineral(const sim::World& w, Fixed x, Fixed y) const {
    uint32_t best = sim::kNoTarget;
    Fixed best_d2;
    for (const Unit& u : w.units()) {
        if (!u.alive || u.player >= 0 || u.resource_left <= 0 || (multi_expand_ && u.is_gas)) continue;
        const Fixed dx = u.x - x, dy = u.y - y, d2 = dx * dx + dy * dy;
        if (best == sim::kNoTarget || d2 < best_d2) {
            best = u.id;
            best_d2 = d2;
        }
    }
    return best;
}

void MeleeAI::run_gas(sim::World& w) {
    if (!cfg_.worker_builds || cfg_.gas_peons_per_geyser <= 0) return;
    const std::size_t U = w.units().size();
    for (uint32_t g = 0; g < U; ++g) {
        const Unit& gs = w.unit(g);
        if (!gs.alive || gs.player != player_ || !gs.is_gas || gs.constructing || gs.resource_left <= 0) continue;
        int crew = 0;
        for (const Unit& u : w.units())
            if (u.alive && u.player == player_ && u.is_worker && u.gathers_gas && u.gather_target == g) ++crew;
        for (uint32_t id = 0; id < U && crew < cfg_.gas_peons_per_geyser; ++id) {
            Unit& u = w.unit(id);
            if (!u.alive || u.player != player_ || !u.is_worker || u.gathers_gas || u.loaded) continue;
            if (id == scout_ || w.worker_committed(id) || evicting(u)) continue;
            u.gathers_gas = true;
            u.home_depot = base_.depot;
            u.gather_target = g;
            w.issue(id, Order{OrderType::Gather, Fixed(), Fixed(), sim::kNoTarget});
            ++crew;
        }
    }
}

bool MeleeAI::has_gas_source(const sim::World& w) const {
    for (const Unit& u : w.units())
        if (u.alive && u.player == player_ && u.is_gas && u.speed.raw() == 0) return true;
    for (const SiteBuild& sb : site_builds_)
        if (sb.id == "Refinery" || sb.id == "Assimilator" || sb.id == "Extractor") return true;
    return false;
}

bool MeleeAI::free_geyser_near_hall(const sim::World& w) const {
    if (base_.depot >= w.units().size() || !w.units()[base_.depot].alive) return false;
    const Unit& h = w.units()[base_.depot];
    for (const Unit& g : w.units()) {
        if (!g.alive || !g.is_gas || g.resource_left <= 0 || g.player >= 0) continue;
        const Fixed dx = g.x - h.x, dy = g.y - h.y;
        if (dx * dx + dy * dy <= Fixed::from_int(14 * 14)) return true;
    }
    return false;
}

}
