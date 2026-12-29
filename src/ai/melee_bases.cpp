#include "omc/ai/melee_ai.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

#include "omc/ai/defense.hpp"
#include "omc/ai/economy.hpp"
#include "omc/sim/world.hpp"

namespace omc::ai {

using sim::Fixed;
using sim::Unit;

static bool mined_out_old() {
    static const bool kOld = std::getenv("OMC_AI_MINED_OUT_OLD") != nullptr;
    return kOld;
}

int MeleeAI::mining_room(const sim::World& w) const {
    const std::vector<uint32_t> halls = own_halls(w, false);
    const Fixed r2 = Fixed::from_int(10) * Fixed::from_int(10);
    int room = -w.pending_of_type(player_, cfg_.worker_unit.proto.catalog_id);
    for (const Unit& m : w.units()) {
        if (m.alive && m.player == player_ && m.is_worker && !m.gathers_gas) --room;
        if (!m.alive || m.player >= 0 || m.resource_left <= 0 || m.is_gas) continue;
        for (uint32_t h : halls) {
            const Fixed dx = m.x - w.units()[h].x, dy = m.y - w.units()[h].y;
            if (dx * dx + dy * dy > r2) continue;
            room += (m.miners_max > 0 ? m.miners_max : 2) + 1;
            break;
        }
    }
    return room;
}

int MeleeAI::spent_bases(const sim::World& w) const {
    if (mined_out_old()) return 0;
    const Fixed r = cfg_.expansion_occupied_radius;
    int n = 0;
    bool main_on_site = false;
    for (const auto& site : cfg_.expansion_sites) {
        bool held = false;
        for (const Unit& d : w.units()) {
            if (!d.alive || d.player != player_ || !d.drop_off_ground || d.speed.raw() != 0 || d.is_gas) continue;
            const Fixed dx = d.x - site.first, dy = d.y - site.second;
            if (dx * dx + dy * dy > r * r) continue;
            held = true;
            if (d.id == base_.depot) main_on_site = true;
        }
        if (held && patches_near(w, site.first, site.second, Fixed::from_int(10)) == 0) ++n;
    }
    if (!main_on_site && base_.depot < w.units().size() &&
        patches_near(w, w.units()[base_.depot].x, w.units()[base_.depot].y, Fixed::from_int(10)) == 0)
        ++n;
    return n;
}

int MeleeAI::next_site(const sim::World& w) const {
    std::vector<std::pair<Fixed, Fixed>> taken;
    for (const Unit& u : w.units())
        if (u.alive && u.speed.raw() == 0 && u.supply_provides.raw() > 0) taken.push_back({u.x, u.y});
    if (!mined_out_old())
        for (const auto& site : cfg_.expansion_sites)
            if (patches_near(w, site.first, site.second, Fixed::from_int(10)) == 0) taken.push_back(site);
    const Unit& depot = w.units()[base_.depot];
    return nearest_expansion(cfg_.expansion_sites, taken, depot.x, depot.y, cfg_.expansion_occupied_radius);
}

bool MeleeAI::supply_allows_hall(const sim::World& w) const {
    const int live = bases(w) - spent_bases(w);
    const int gate = live <= 1 ? 0 : live == 2 ? 40 : 80;
    return w.supply_used(player_).floor() >= gate;
}

bool MeleeAI::hall_due(const sim::World& w) const {
    if (mined_out_old() || !multi_expand_ || !cfg_.has_expansion || expansion_pending_ || stock_active()) return false;
    if (base_.depot >= w.units().size() || !w.units()[base_.depot].alive) return false;
    if (mining_room(w) >= 0 || !supply_allows_hall(w)) return false;
    if (bases(w) - spent_bases(w) >= 4 || next_site(w) < 0) return false;
    uint32_t enemy = sim::kNoTarget;
    return threatened_base(w, player_, cfg_.defense_radius, enemy) == sim::kNoTarget;
}

bool MeleeAI::train_worker_spread(sim::World& w) {
    if (!mined_out_old() && !stock_active() && mining_room(w) <= 0) return false;
    std::vector<std::pair<int, uint32_t>> order;
    for (uint32_t h : own_halls(w, false)) {
        if (pending_per_trainer_ && w.queue_count(h) >= 2) continue;
        const Unit& hu = w.units()[h];
        const int patches = patches_near(w, hu.x, hu.y, Fixed::from_int(10));
        if (patches <= 0) continue;
        int assigned = 0;
        for (const Unit& u : w.units())
            if (u.alive && u.player == player_ && u.is_worker && !u.gathers_gas && u.home_depot == h) ++assigned;
        order.push_back({assigned - 2 * patches, h});
    }
    std::sort(order.begin(), order.end());
    for (const auto& o : order) {
        const Unit& hu = w.units()[o.second];
        Unit wp = cfg_.worker_unit.proto;
        wp.home_depot = o.second;
        wp.gather_target = nearest_mineral(w, hu.x, hu.y);
        if (w.queue_train(o.second, wp, cfg_.worker_unit.minerals, cfg_.worker_unit.gas, cfg_.worker_unit.build_time)) {
            last_worker_train_tick_ = w.tick();
            return true;
        }
    }
    return false;
}

void MeleeAI::run_expansion(sim::World& w) {
    if (!cfg_.has_expansion) return;
    const std::size_t U = w.units().size();

    if (expansion_pending_ && base_.expansion == sim::kNoTarget) {
        const Fixed tol = Fixed::from_int(3);
        for (const Unit& u : w.units()) {
            if (!u.alive || u.player != player_ || u.speed.raw() != 0) continue;
            if (u.id == base_.depot || u.id == base_.producer) continue;
            const Fixed dx = u.x - expand_x_, dy = u.y - expand_y_;
            if (dx * dx + dy * dy <= tol * tol) {
                base_.expansion = u.id;
                base_.expansion_mineral = nearest_mineral(w, u.x, u.y);
                expansion_pending_ = false;
                cfg_.worker_target += cfg_.expansion_worker_bonus;
                break;
            }
        }
        if (expansion_pending_ && hall_builder_ && !expand_builder_walking(w)) {
            bool rising = false;
            for (const Unit& u : w.units()) {
                if (!u.alive || u.player != player_ || u.speed.raw() != 0 || !u.drop_off_ground) continue;
                const Fixed dx = u.x - expand_x_, dy = u.y - expand_y_;
                if (dx * dx + dy * dy <= tol * tol) rising = true;
            }
            if (!rising) expansion_pending_ = false;
        }
    }

    if (base_.expansion != sim::kNoTarget || expansion_pending_) return;
    if (base_.depot >= U || !w.unit(base_.depot).alive) return;
    const Unit& depot = w.unit(base_.depot);

    const int patches =
        patches_near(w, depot.x, depot.y, cfg_.expansion_occupied_radius + Fixed::from_int(4));
    if (!should_expand(worker_count(w), patches, w.player(player_).minerals,
                       cfg_.expansion_unit.minerals))
        return;

    std::vector<std::pair<Fixed, Fixed>> bases;
    for (const Unit& u : w.units())
        if (u.alive && u.speed.raw() == 0 && u.supply_provides.raw() > 0)
            bases.push_back({u.x, u.y});

    const int idx = nearest_expansion(cfg_.expansion_sites, bases, depot.x, depot.y,
                                      cfg_.expansion_occupied_radius);
    if (idx < 0) return;
    const auto& site = cfg_.expansion_sites[std::size_t(idx)];
    Fixed hx = site.first, hy = site.second;
    if (hall_builder_ ? found_hall_at(w, hx, hy)
                      : w.queue_train_at(base_.depot, cfg_.expansion_unit.proto, cfg_.expansion_unit.minerals,
                                         cfg_.expansion_unit.gas, cfg_.expansion_unit.build_time, site.first,
                                         site.second)) {
        expansion_pending_ = true;
        expand_x_ = hx;
        expand_y_ = hy;
    }
}

bool MeleeAI::expand_builder_walking(const sim::World& w) const {
    return expand_builder_ < w.units().size() && w.units()[expand_builder_].alive &&
           w.units()[expand_builder_].player == player_ && w.worker_committed(expand_builder_) &&
           w.units()[expand_builder_].construct_target == sim::kNoTarget;
}

bool MeleeAI::found_hall_at(sim::World& w, Fixed& sx, Fixed& sy) {
    const std::size_t U = w.units().size();
    Unit proto = cfg_.expansion_unit.proto;
    proto.player = player_;
    HallSpot* spot = nullptr;
    for (HallSpot& h : hall_spots_)
        if (h.site_x == sx && h.site_y == sy) spot = &h;
    if (!spot) {
        hall_spots_.push_back({sx, sy, sx, sy});
        spot = &hall_spots_.back();
        if (!w.resource_halo_ok(proto, sx, sy)) {
            const sim::NavGrid& nav = w.nav();
            bool found = false;
            Fixed best_d2;
            for (int dy = -5; dy <= 5; ++dy)
                for (int dx = -5; dx <= 5; ++dx) {
                    if (dx * dx + dy * dy > 25) continue;
                    const Fixed x = sx + Fixed::from_int(dx), y = sy + Fixed::from_int(dy);
                    if (!w.resource_halo_ok(proto, x, y)) continue;
                    bool open = true;
                    for (int oy = -2; oy <= 2 && open && nav.configured(); ++oy)
                        for (int ox = -2; ox <= 2; ++ox)
                            if (nav.is_blocked(x + Fixed::from_int(ox), y + Fixed::from_int(oy))) { open = false; break; }
                    if (!open) continue;
                    const Fixed d2 = Fixed::from_int(dx * dx + dy * dy);
                    if (found && d2 >= best_d2) continue;
                    found = true;
                    best_d2 = d2;
                    spot->x = x;
                    spot->y = y;
                }
        }
    }
    sx = spot->x;
    sy = spot->y;
    uint32_t builder = sim::kNoTarget;
    Fixed best_d2;
    for (uint32_t id = 0; id < U; ++id) {
        const Unit& u = w.unit(id);
        if (!u.alive || u.player != player_ || !u.is_worker || u.loaded || u.in_gas_structure || id == scout_) continue;
        if (w.worker_committed(id) || u.gathers_gas) continue;
        const Fixed dx = u.x - sx, dy = u.y - sy, d2 = dx * dx + dy * dy;
        if (builder == sim::kNoTarget || d2 < best_d2) { builder = id; best_d2 = d2; }
    }
    if (builder == sim::kNoTarget) return false;
    if (!w.issue_worker_build(builder, sx, sy, proto, cfg_.expansion_unit.minerals, cfg_.expansion_unit.gas,
                              cfg_.expansion_unit.build_time, Fixed::from_int(2), w.unit(builder).build_verb)) {
        if (std::getenv("OMC_AI_TRACE"))
            std::fprintf(stderr, "[ai] p%d tick %d %s at site (%.1f,%.1f): refused (%s)\n", int(player_), int(w.tick()),
                         proto.catalog_id.c_str(), sx.to_double(), sy.to_double(), sim::cmd_error_key(w.last_error()));
        return false;
    }
    site_builds_.push_back({proto.catalog_id, builder});
    expand_builder_ = builder;
    return true;
}

void MeleeAI::run_multi_expand(sim::World& w) {
    if (!cfg_.has_expansion) return;
    const std::size_t U = w.units().size();
    const std::string& hid = cfg_.expansion_unit.proto.catalog_id;
    if (expansion_pending_) {
        const Fixed tol = Fixed::from_int(3);
        uint32_t found = sim::kNoTarget;
        for (const Unit& u : w.units()) {
            if (!u.alive || u.player != player_ || u.speed.raw() != 0 || !u.drop_off_ground) continue;
            const Fixed dx = u.x - expand_x_, dy = u.y - expand_y_;
            if (dx * dx + dy * dy <= tol * tol) { found = u.id; break; }
        }
        if (found != sim::kNoTarget) {
            expansion_pending_ = false;
            const int patches = patches_near(w, expand_x_, expand_y_, Fixed::from_int(10));
            cfg_.worker_target = std::min(70, cfg_.worker_target + 2 * patches + 2 * cfg_.gas_peons_per_geyser);
            if (base_.expansion == sim::kNoTarget) {
                base_.expansion = found;
                base_.expansion_mineral = nearest_mineral(w, expand_x_, expand_y_);
            }
        } else if (hall_builder_ ? !expand_builder_walking(w) : w.pending_of_type(player_, hid) == 0) {
            expansion_pending_ = false;
        }
        if (expansion_pending_) return;
    }
    if (base_.depot >= U || !w.unit(base_.depot).alive) return;
    const int nb = bases(w);
    const int bank = w.player(player_).minerals, cost = cfg_.expansion_unit.minerals;
    const BuildItem* gas = stock_item(StockKind::Gas, false);
    const int used = int(w.supply_used(player_).to_double());
    if (gas && stock_gas_ && !stock_active() && nb >= 2 && used >= 30 && bank >= gas->minerals + 150 &&
        w.player(player_).gas < 300) {
        int gas_have = 0, mining_halls = 0;
        bool walking = false;
        for (const Unit& u : w.units())
            if (u.alive && u.player == player_ && u.is_gas && u.speed.raw() == 0) ++gas_have;
        for (const SiteBuild& s : site_builds_)
            if (s.id == gas->proto.catalog_id) walking = true;
        for (uint32_t h : own_halls(w, false))
            if (patches_near(w, w.unit(h).x, w.unit(h).y, Fixed::from_int(10)) > 0) ++mining_halls;
        if (!walking && gas_have < 2 * mining_halls) place_structure(w, *gas);
    }
    if (nb - spent_bases(w) >= 4 || bank < cost) return;
    int ideal = 0;
    for (uint32_t h : own_halls(w, false)) ideal += 2 * patches_near(w, w.unit(h).x, w.unit(h).y, Fixed::from_int(10));
    const bool saturated = ideal <= 0 || worker_count(w) * 10 >= ideal * 8;
    const bool floating = bank >= cost + 400;
    if (!saturated && !floating) return;
    if (!supply_allows_hall(w) && bank < cost + 800) return;
    const int idx = next_site(w);
    if (idx < 0) return;
    const auto& site = cfg_.expansion_sites[std::size_t(idx)];
    if (hall_builder_) {
        Fixed hx = site.first, hy = site.second;
        if (found_hall_at(w, hx, hy)) {
            expansion_pending_ = true;
            expand_x_ = hx;
            expand_y_ = hy;
        }
        return;
    }
    std::vector<uint32_t> from{base_.depot};
    for (uint32_t h : own_halls(w, false))
        if (h != base_.depot) from.push_back(h);
    for (uint32_t f : from)
        if (w.queue_train_at(f, cfg_.expansion_unit.proto, cfg_.expansion_unit.minerals, cfg_.expansion_unit.gas,
                             cfg_.expansion_unit.build_time, site.first, site.second)) {
            expansion_pending_ = true;
            expand_x_ = site.first;
            expand_y_ = site.second;
            return;
        }
}

}
