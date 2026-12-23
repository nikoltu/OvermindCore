#include <cstdlib>
#include <utility>
#include <vector>

#include "omc/sim/world.hpp"

namespace omc::sim {

bool World::queue_behind_land_old() {
    static const bool kOld = std::getenv("OMC_QUEUE_BEHIND_LAND_OLD") != nullptr;
    return kOld;
}

bool World::land_rise_old() {
    static const bool kOld = std::getenv("OMC_LAND_RISE_OLD") != nullptr;
    return kOld;
}

bool World::land_stop_old() {
    static const bool kOld = std::getenv("OMC_LAND_STOP_OLD") != nullptr;
    return kOld;
}

bool World::rise_orders_old() {
    static const bool kOld = std::getenv("OMC_RISE_ORDERS_OLD") != nullptr;
    return kOld;
}

bool World::rising(uint32_t id) const {
    if (rise_orders_old() || id >= units_.size()) return false;
    const Unit& u = units_[id];
    return u.alive && u.flying && !u.land_pending && u.lift_lock.raw() > 0;
}

bool World::order_held(uint32_t id) const {
    if (queue_behind_land_old() || id >= units_.size()) return false;
    const Unit& u = units_[id];
    if (!u.alive) return false;
    if (u.orders_held || u.land_wait || (u.relocate_addon != 0 && !rise_orders_old())) return true;
    if (!u.land_pending) return false;
    if (u.land_timer.raw() >= 0 || u.orders.empty()) return true;
    const Order& o = u.orders.front();
    return o.type == OrderType::Move && o.tx == u.land_x && o.ty == u.land_y;
}

bool World::orders_parked(uint32_t id) const {
    if (id >= units_.size() || is_building_now(id)) return false;
    if (rising(id) && !units_[id].after_build.empty()) return true;
    if (queue_behind_land_old()) return false;
    return order_held(id) || !units_[id].after_build.empty();
}

void World::hold_orders(uint32_t id, bool on) {
    if (id < units_.size()) units_[id].orders_held = on;
}

void World::refund_land_addon(Unit& u) {
    if (u.land_addon != 0) {
        player(u.player).minerals += u.land_addon_minerals;
        player(u.player).gas += u.land_addon_gas;
    }
    u.land_addon = 0;
}

void World::cancel_glide(Unit& u) {
    if (land_stop_old() || !u.land_pending || !u.flying || u.land_timer.raw() >= 0) return;
    u.land_pending = false;
    refund_land_addon(u);
}

void World::cancel_relocation(Unit& u) {
    if (u.relocate_addon == 0) return;
    player(u.player).minerals += u.relocate_minerals;
    player(u.player).gas += u.relocate_gas;
    u.relocate_addon = 0;
}

void World::drop_parked(Unit& u) {
    if (!queue_behind_land_old() || !rise_orders_old()) u.after_build.clear();
    if (!rise_orders_old()) cancel_relocation(u);
    u.orders_held = false;
    if (!u.land_wait) return;
    u.land_wait = false;
    refund_land_addon(u);
}

void World::prune_grounded(const Unit& u, std::vector<Order>& q) const {
    if (queue_behind_land_old() || u.flying) return;
    std::size_t n = 0;
    while (n < q.size()) {
        const OrderType t = q[n].type;
        const bool travels = t == OrderType::Move || t == OrderType::AttackMove || t == OrderType::Patrol;
        if (!(u.speed.raw() <= 0 && travels) && !(!u.commandable && is_movement_order(t))) break;
        ++n;
    }
    q.erase(q.begin(), q.begin() + std::ptrdiff_t(n));
}

void World::resume_orders(uint32_t id, std::vector<Order> rest) {
    if (id >= units_.size()) return;
    Unit& u = units_[id];
    const bool held = order_held(id) || rising(id);
    if (!held) prune_grounded(u, rest);
    std::vector<Order>& to = held ? u.after_build : u.orders;
    to.insert(to.end(), rest.begin(), rest.end());
}

bool World::can_wait_to_land(uint32_t id) const {
    if (land_rise_old() || id >= units_.size()) return false;
    const Unit& u = units_[id];
    return u.alive && u.flying && !u.land_pending && u.lift_lock.raw() > 0;
}

bool World::wait_to_land(uint32_t id, Fixed x, Fixed y) {
    if (!can_wait_to_land(id) || uncommandable(units_[id])) return false;
    Unit& u = units_[id];
    drop_parked(u);
    cancel_relocation(u);
    u.orders.clear();
    u.land_addon = 0;
    u.land_wait = true;
    u.land_x = x;
    u.land_y = y;
    u.ever_ordered = true;
    return true;
}

void World::step_land_wait(Unit& u) {
    if (u.alive && u.lift_lock.raw() > 0) return;
    u.land_wait = false;
    if (!can_land(u.id, u.land_x, u.land_y)) {
        refund_land_addon(u);
        return;
    }
    std::vector<Order> parked;
    parked.swap(u.after_build);
    issue(u.id, Order{OrderType::Move, u.land_x, u.land_y});
    u.after_build.swap(parked);
    u.land_pending = true;
    u.land_timer = Fixed::from_int(-1);
}

}
