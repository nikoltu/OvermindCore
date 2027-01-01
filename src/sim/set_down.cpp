#include "omc/sim/set_down.hpp"

#include <cstdlib>
#include <utility>
#include <vector>

#include "omc/sim/world.hpp"

namespace omc::sim {

namespace {

bool rally_old() {
    static const bool old = std::getenv("OMC_UNLOAD_RALLY_OLD") != nullptr;
    return old;
}

}

void SetDown::place(const World& world, uint32_t transport, Unit& u, Fixed dx, Fixed dy) {
    static const bool exit_old = std::getenv("OMC_UNLOAD_EXIT_OLD") != nullptr;
    const Unit& t = world.units_[transport];
    if (!exit_old && t.speed.raw() <= 0) {
        world.train_exit_point(t, u.radius, u.x, u.y);
        return;
    }
    u.x = t.x + dx;
    u.y = t.y + dy;
}

uint32_t SetDown::field_at(const World& world, Fixed x, Fixed y) {
    uint32_t node = kNoTarget;
    Fixed best;
    for (const Unit& o : world.units_) {
        if (o.resource_left <= 0) continue;
        const Fixed dx = o.x - x, dy = o.y - y, d = dx * dx + dy * dy;
        const Fixed near = o.radius + Fixed::from_int(2);
        if (d <= near * near && (node == kNoTarget || d < best)) {
            node = o.id;
            best = d;
        }
    }
    return node;
}

void SetDown::send_on(World& world, uint32_t transport, uint32_t unit) {
    if (rally_old() || transport >= world.units_.size() || unit >= world.units_.size()) return;
    const Unit& t = world.units_[transport];
    const Unit& u = world.units_[unit];
    static const bool rows_old = std::getenv("OMC_UNLOAD_RALLY_ROW_OLD") != nullptr;
    if (t.speed.raw() > 0 || u.speed.raw() <= 0) return;
    const bool parted = t.dual_rally && !rows_old, workers = parted && u.is_worker;
    if (workers ? !t.has_worker_rally : !t.has_rally || (parted && u.rally_exempt)) return;
    std::vector<Order> path = workers ? t.worker_rally_path : t.rally_path;
    if (path.empty()) path.push_back(Order{OrderType::Move, workers ? t.worker_rally_x : t.rally_x, workers ? t.worker_rally_y : t.rally_y});
    if (!rows_old && u.is_worker && path.size() == 1)
        if (const uint32_t node = field_at(world, path.front().tx, path.front().ty); node != kNoTarget) {
            world.units_[unit].gather_target = node;
            path.front() = Order{OrderType::Gather, Fixed(), Fixed(), node};
            const bool in_step = std::exchange(world.in_step_, true);
            world.issue(unit, path.front(), false);
            world.in_step_ = in_step;
            return;
        }
    walk(world, transport, unit, path, 0);
}

void SetDown::trained(World& world, uint32_t hall, uint32_t unit) {
    static const bool old = std::getenv("OMC_TRAIN_RALLY_PATH_OLD") != nullptr;
    if (old || rally_old() || hall >= world.units_.size() || unit >= world.units_.size()) return;
    const Unit& h = world.units_[hall];
    const Unit& u = world.units_[unit];
    if (u.speed.raw() <= 0 || u.gather_target != kNoTarget) return;
    if (h.dual_rally && u.is_worker && h.has_worker_rally) {
        const std::vector<Order> way = h.worker_rally_path;
        walk(world, hall, unit, way, 1);
        return;
    }
    if (!h.has_rally || h.rally_path.empty() || (h.dual_rally && (u.is_worker || u.rally_exempt))) return;
    const std::vector<Order> path = h.rally_path;
    const uint32_t first = path.front().target;
    walk(world, hall, unit, path, first < world.units_.size() && world.units_[first].alive ? 0 : 1);
}

void SetDown::walk(World& world, uint32_t holder, uint32_t unit, const std::vector<Order>& path, std::size_t from) {
    static const bool to_self = std::getenv("OMC_RALLY_TO_SELF_OLD") != nullptr;
    const bool in_step = std::exchange(world.in_step_, true);
    bool queued = from > 0;
    for (std::size_t k = from; k < path.size(); ++k) {
        const Order& leg = path[k];
        if (leg.target == holder && !to_self) continue;
        const bool follows = leg.target < world.units_.size() && world.units_[leg.target].alive && leg.target != unit;
        const Order o = follows ? world.smart_order(unit, leg.target, leg.tx, leg.ty) : Order{OrderType::Move, leg.tx, leg.ty};
        queued = world.issue(unit, o, queued) || queued;
    }
    world.in_step_ = in_step;
}

uint32_t SetDown::rally_ore(const World& world, uint32_t id, Fixed x, Fixed y) {
    if (id >= world.units_.size() || !world.units_[id].dual_rally) return kNoTarget;
    for (const Unit& o : world.units_) {
        if (!o.alive || o.resource_left <= 0) continue;
        const Fixed dx = o.x - x, dy = o.y - y;
        if (dx * dx + dy * dy <= o.radius * o.radius) return o.id;
    }
    return kNoTarget;
}

bool SetDown::rally_queue_old() {
    static const bool old = std::getenv("OMC_RALLY_QUEUE_OLD") != nullptr;
    return old;
}

std::vector<SetDown::Leg> SetDown::rally_legs(const Unit& u) {
    std::vector<Leg> legs;
    const auto add = [&](const std::vector<Order>& path) {
        Leg leg{u.x, u.y, u.x, u.y};
        for (const Order& o : path) {
            leg = Leg{leg.x1, leg.y1, o.tx, o.ty};
            legs.push_back(leg);
        }
    };
    if (u.has_rally && (u.rally_path.size() < 2 || rally_queue_old())) add({Order{OrderType::Move, u.rally_x, u.rally_y}});
    else if (u.has_rally) add(u.rally_path);
    if (u.has_worker_rally && u.worker_rally_path.size() > 1) add(u.worker_rally_path);
    return legs;
}

RallyRows SetDown::rows(const Unit& u) {
    return {u.dual_rally, u.has_rally, u.has_worker_rally, u.rally_abil_tag, u.rally_x, u.rally_y, u.worker_rally_x, u.worker_rally_y, u.rally_path, u.worker_rally_path};
}

void SetDown::keep_rows(const RallyRows& was, Unit& u) {
    static const bool old = std::getenv("OMC_MORPH_RALLY_OLD") != nullptr;
    if (old || (was.ability != 0) != (u.rally_abil_tag != 0)) return;
    u.has_rally = was.main;
    u.rally_x = was.x;
    u.rally_y = was.y;
    u.rally_path = was.path;
    const bool one_for_all = u.dual_rally && !was.parted && was.main;
    u.has_worker_rally = u.dual_rally && (was.workers || one_for_all);
    u.worker_rally_x = one_for_all ? was.x : was.worker_x;
    u.worker_rally_y = one_for_all ? was.y : was.worker_y;
    u.worker_rally_path = one_for_all ? was.path : was.worker_path;
}

void SetDown::rally(World& world, uint32_t id, uint32_t target, Fixed x, Fixed y, bool queued, int32_t row) {
    if (id >= world.units_.size()) return;
    Unit& u = world.units_[id];
    Order leg{OrderType::Move, x, y, target};
    const uint32_t ore = rally_ore(world, id, x, y);
    const bool workers = !rally_queue_old() && u.dual_rally && (ore != kNoTarget || row == kWorkerRallyRow);
    if (rally_old() || !queued || !(workers ? u.has_worker_rally : u.has_rally)) {
        world.set_rally(id, x, y, row);
        if (rally_old() || workers || !u.has_rally || u.rally_x != x || u.rally_y != y) return;
        world.units_[id].rally_path = {leg};
        return;
    }
    if (!rally_queue_old()) {
        if (world.rally_disabled(id)) return;
        Command c;
        c.kind = CommandKind::RallySet;
        c.x = x;
        c.y = y;
        c.addon_kind = row;
        if (world.reporting()) world.order_sink_->on_queued_command(world.tick_, id, c);
    }
    if (workers) {
        if (u.worker_rally_path.empty()) u.worker_rally_path.push_back(Order{OrderType::Move, u.worker_rally_x, u.worker_rally_y});
        if (ore != kNoTarget) leg = Order{OrderType::Move, world.units_[ore].x, world.units_[ore].y, ore};
        u.worker_rally_path.push_back(leg);
        return;
    }
    if (u.rally_path.empty()) u.rally_path.push_back(Order{OrderType::Move, u.rally_x, u.rally_y});
    u.rally_path.push_back(leg);
}

}
