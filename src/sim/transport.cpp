#include "omc/sim/set_down.hpp"
#include "omc/sim/transport.hpp"
#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

namespace omc::sim {

static void settle(Unit& u) {
    static const bool old = std::getenv("OMC_UNLOAD_SPREAD_OLD") != nullptr;
    if (old || u.flying || u.speed.raw() <= 0) return;
    u.arrived = true;
    u.arrive_x = u.x;
    u.arrive_y = u.y;
}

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
    return cargo_used(transport) + u.cargo_size <= t.cargo_space && cargo_places(*this, transport) > 0;
}

bool in_board_reach(const Unit& t, const Unit& u) {
    if (t.board_ring.size() < 3) {
        const Fixed dx = t.x - u.x, dy = t.y - u.y, reach = u.radius + t.radius + t.load_range;
        return dx * dx + dy * dy <= reach * reach;
    }
    const Fixed px = u.x - t.x, py = u.y - t.y, reach = u.radius + t.load_range;
    bool inside = true;
    for (std::size_t i = 0; i < t.board_ring.size(); ++i) {
        const auto& [ax, ay] = t.board_ring[i];
        const auto& [bx, by] = t.board_ring[(i + 1) % t.board_ring.size()];
        const Fixed ex = bx - ax, ey = by - ay, qx = px - ax, qy = py - ay;
        const Fixed len2 = ex * ex + ey * ey;
        Fixed k = len2.raw() > 0 ? (qx * ex + qy * ey) / len2 : Fixed();
        k = std::clamp(k, Fixed(), Fixed::from_int(1));
        const Fixed gx = qx - ex * k, gy = qy - ey * k;
        if (gx * gx + gy * gy <= reach * reach) return true;
        const Fixed side = ex * qy - ey * qx, middle = ey * ax - ex * ay;
        if ((side.raw() < 0) != (middle.raw() < 0)) inside = false;
    }
    return inside;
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
        settle(u);
        grid_touch(u);
        ++n;
    }
    return n;
}

void World::put_down_survivors() {
    if (production_.wreck_survivors.empty()) return;
    std::vector<std::pair<uint32_t, uint32_t>> landed;
    landed.swap(production_.wreck_survivors);
    std::stable_sort(landed.begin(), landed.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    static const int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1};
    static const int DY[8] = {0, 1, 1, 1, 0, -1, -1, -1};
    int n = 0;
    for (std::size_t i = 0; i < landed.size(); ++i) {
        const auto [id, wreck] = landed[i];
        n = i > 0 && landed[i - 1].second == wreck ? n + 1 : 0;
        const DeathUnload unload = rules_.death_unload(units_[wreck].catalog_id);
        if (!unload.authored || !units_[id].alive) continue;
        Unit& u = units_[id];
        const Fixed ring = Fixed::from_int(n / 8 + 1);
        u.x = units_[wreck].x + ring * Fixed::from_int(DX[n & 7]);
        u.y = units_[wreck].y + ring * Fixed::from_int(DY[n & 7]);
        if (!u.flying) nearest_open_spot(u.x, u.y, u.radius, u.mover_avoids_nospawn);
        grid_touch(u);
        if (unload.effect == kNoEffect) continue;
        EffectContext ctx;
        ctx.source = wreck;
        ctx.target = id;
        ctx.origin = u.player;
        ctx.sx = units_[wreck].x;
        ctx.sy = units_[wreck].y;
        ctx.tx = u.x;
        ctx.ty = u.y;
        execute_effect(unload.effect, ctx);
    }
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
    SetDown::place(*this, transport, p, Fixed::from_int(DX[slot & 7]), Fixed::from_int(DY[slot & 7]));
    settle(p);
    SetDown::send_on(*this, transport, p.id);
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
        SetDown::place(*this, transport, u, under ? Fixed() : Fixed::from_int(DX[ring & 7]), under ? Fixed() : Fixed::from_int(DY[ring & 7]));
        settle(u);
        grid_touch(u);
        SetDown::send_on(*this, transport, u.id);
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
            settle(u);
            SetDown::send_on(*this, transport, u.id);
            ++n;
        }
        return n;
    }
    return unload_all_at(transport, units_[transport].x, units_[transport].y);
}

}
