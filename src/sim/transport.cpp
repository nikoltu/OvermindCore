#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

namespace omc::sim {

int World::cargo_used(uint32_t transport) const {
    int n = 0;
    for (const Unit& u : units_)
        if (u.alive && u.loaded && holds(transport, u)) n += u.cargo_size;
    return n;
}

bool World::holds(uint32_t transport, const Unit& u) const {
    if (u.transport_id == transport) return true;
    if (transport >= units_.size() || u.transport_id >= units_.size()) return false;
    const Unit& t = units_[transport];
    const Unit& c = units_[u.transport_id];
    return t.player_hold && c.player_hold && c.alive && t.alive && t.player == c.player;
}

bool World::can_board(uint32_t transport, uint32_t unit) const {
    if (transport >= units_.size() || unit >= units_.size() || transport == unit) return false;
    const Unit& t = units_[transport];
    const Unit& u = units_[unit];
    if (!t.alive || !u.alive || t.cargo_space <= 0 || u.loaded || u.cargo_size <= 0) return false;
    if (t.max_cargo_size > 0 && u.cargo_size > t.max_cargo_size) return false;
    if (boarding_suppressed(u)) return false;
    if (t.load_require_race >= 0 && u.race_index != t.load_require_race) return false;
    if (!t.load_require_types.empty()) {
        bool ok = false;
        for (const std::string& id : t.load_require_types)
            if (id == u.catalog_id) { ok = true; break; }
        if (!ok) return false;
    }
    for (const std::string& id : t.load_exclude_types)
        if (id == u.catalog_id) return false;
    for (std::uint32_t beh : t.load_block_behaviors)
        for (const BehaviorInstance& b : u.behaviors)
            if (b.src == beh && (b.permanent || b.timer.raw() > 0)) return false;
    return cargo_used(transport) + u.cargo_size <= t.cargo_space;
}

bool World::load_unit(uint32_t transport, uint32_t unit) {
    if (!can_board(transport, unit)) return false;
    Unit& u = units_[unit];
    u.loaded = true;
    u.transport_id = transport;
    return true;
}

int World::unload_all_at(uint32_t transport, Fixed atx, Fixed aty) {
    if (transport >= units_.size() || !units_[transport].alive) return 0;
    if (transport_disabled(units_[transport])) return 0;
    static const int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1};
    static const int DY[8] = {0, 1, 1, 1, 0, -1, -1, -1};
    int n = 0;
    for (Unit& u : units_) {
        if (!u.alive || !u.loaded || !holds(transport, u)) continue;
        u.loaded = false;
        u.transport_id = kNoTarget;
        u.x = atx + Fixed::from_int(DX[n & 7]);
        u.y = aty + Fixed::from_int(DY[n & 7]);
        grid_touch(u);
        ++n;
    }
    return n;
}

std::vector<uint32_t> World::passengers(uint32_t transport) const {
    std::vector<uint32_t> out;
    if (transport >= units_.size() || !units_[transport].alive) return out;
    for (const Unit& u : units_)
        if (u.alive && u.loaded && holds(transport, u)) out.push_back(u.id);
    return out;
}

uint32_t World::unload_one(uint32_t transport, int slot) {
    if (transport < units_.size() && transport_disabled(units_[transport])) return kNoTarget;
    const std::vector<uint32_t> hold = passengers(transport);
    if (slot < 0 || std::size_t(slot) >= hold.size()) return kNoTarget;
    static const int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1};
    static const int DY[8] = {0, 1, 1, 1, 0, -1, -1, -1};
    Unit& p = units_[hold[std::size_t(slot)]];
    p.loaded = false;
    p.transport_id = kNoTarget;
    p.x = units_[transport].x + Fixed::from_int(DX[slot & 7]);
    p.y = units_[transport].y + Fixed::from_int(DY[slot & 7]);
    return p.id;
}

uint32_t World::unload_next(uint32_t transport, int ring) {
    if (transport >= units_.size() || !units_[transport].alive) return kNoTarget;
    static const int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1};
    static const int DY[8] = {0, 1, 1, 1, 0, -1, -1, -1};
    for (Unit& u : units_) {
        if (!u.alive || !u.loaded || !holds(transport, u)) continue;
        u.loaded = false;
        u.transport_id = kNoTarget;
        const bool under = ring == 0;
        u.x = units_[transport].x + (under ? Fixed() : Fixed::from_int(DX[ring & 7]));
        u.y = units_[transport].y + (under ? Fixed() : Fixed::from_int(DY[ring & 7]));
        grid_touch(u);
        return u.id;
    }
    return kNoTarget;
}

int World::unload_all(uint32_t transport) {
    if (transport >= units_.size()) return 0;
    if (units_[transport].alive && units_[transport].speed.raw() <= 0 &&
        !transport_disabled(units_[transport])) {
        int n = 0;
        for (Unit& u : units_) {
            if (!u.alive || !u.loaded || !holds(transport, u)) continue;
            u.loaded = false;
            u.transport_id = kNoTarget;
            train_exit_point(units_[transport], u.radius, u.x, u.y);
            ++n;
        }
        return n;
    }
    return unload_all_at(transport, units_[transport].x, units_[transport].y);
}

}
