#include "omc/sim/world.hpp"

#include <cstdlib>

namespace omc::sim {

namespace {

template <class V>
auto* find_carrier(V& carriers, uint32_t id) {
    for (auto& c : carriers)
        if (c.carrier == id) return &c;
    return static_cast<decltype(&carriers[0])>(nullptr);
}

}

int32_t World::hangar_queued(uint32_t carrier) const {
    if (production_.carriers.empty()) return 0;
    const Carrier* c = find_carrier(production_.carriers, carrier);
    return c && c->queue_size > 0 ? c->queued : 0;
}

int32_t World::hangar_stock(uint32_t carrier) const {
    const Carrier* c = find_carrier(production_.carriers, carrier);
    return c ? c->count : 0;
}

bool World::hangar_auto_build(uint32_t carrier) const {
    const Carrier* c = find_carrier(production_.carriers, carrier);
    return c && c->queue_size > 0 && c->auto_build;
}

bool World::set_hangar_auto_build(uint32_t carrier, bool on) {
    Carrier* c = find_carrier(production_.carriers, carrier);
    if (!c || c->queue_size <= 0) return false;
    c->auto_build = on;
    return true;
}

bool World::hangar_enqueue(uint32_t carrier) {
    Carrier* c = find_carrier(production_.carriers, carrier);
    if (!c || c->queue_size <= 0 || carrier >= units_.size() || !units_[carrier].alive) return false;
    if (c->queued >= c->queue_size || c->count + c->queued >= c->count_max) return false;
    Player& pp = player(units_[carrier].player);
    if (pp.minerals < c->minerals || pp.gas < c->gas) return false;
    pp.minerals -= c->minerals;
    pp.gas -= c->gas;
    if (c->queued == 0) c->build_timer = c->build_time;
    ++c->queued;
    return true;
}

bool World::hangar_cancel_slot(uint32_t carrier, int slot) {
    Carrier* c = find_carrier(production_.carriers, carrier);
    if (!c || c->queue_size <= 0 || slot < 0 || slot >= c->queued || carrier >= units_.size()) return false;
    Player& pp = player(units_[carrier].player);
    pp.minerals += c->minerals;
    pp.gas += c->gas;
    if (slot == 0 || c->queued == 1) c->build_timer = c->build_time;
    --c->queued;
    return true;
}

void World::hangar_view(uint32_t carrier, std::vector<QueueSlotView>& out) const {
    if (production_.carriers.empty()) return;
    const Carrier* c = find_carrier(production_.carriers, carrier);
    if (!c || c->queue_size <= 0 || !c->show_status || c->queued <= 0) return;
    if (c->proto_idx < 0 || c->proto_idx >= int32_t(spawn_protos_.size())) return;
    for (int32_t i = 0; i < c->queued; ++i) {
        QueueSlotView v;
        v.catalog_id = spawn_protos_[c->proto_idx].catalog_id;
        if (i == 0 && c->build_time.raw() > 0) {
            const double f = 1.0 - c->build_timer.to_double() / c->build_time.to_double();
            v.progress = float(f < 0.0 ? 0.0 : (f > 1.0 ? 1.0 : f));
        }
        out.push_back(std::move(v));
    }
}

void World::step_hangar(Carrier& c, Fixed dt) {
    int32_t lost = 0;
    for (std::size_t i = 0; i < c.wing.size();) {
        const uint32_t id = c.wing[i];
        if (id >= units_.size() || !units_[id].alive) {
            c.wing.erase(c.wing.begin() + std::ptrdiff_t(i));
            ++lost;
        } else {
            ++i;
        }
    }
    c.count = c.count > lost ? c.count - lost : 0;
    if (c.auto_build && c.queued == 0 && c.count < c.count_max) hangar_enqueue(c.carrier);
    if (c.queued <= 0 || c.build_time.raw() <= 0) return;
    c.build_timer = c.build_timer - dt;
    if (c.build_timer.raw() > 0) return;
    ++c.count;
    --c.queued;
    c.build_timer = c.build_time;
}

void World::step_interceptors(Fixed dt) {
    if (production_.carriers.empty()) return;
    const std::size_t carrier_n = production_.carriers.size();
    for (std::size_t ci = 0; ci < carrier_n; ++ci) {
        Carrier& c = production_.carriers[ci];
        if (c.carrier >= units_.size()) continue;
        if (!units_[c.carrier].alive) {
            for (uint32_t id : c.wing)
                if (id < units_.size()) units_[id].alive = false;
            continue;
        }
        if (c.queue_size > 0) {
            step_hangar(c, dt);
        } else if (c.count < c.count_max && c.build_time.raw() > 0) {
            c.build_timer = c.build_timer - dt;
            if (c.build_timer.raw() <= 0) {
                ++c.count;
                c.build_timer = c.build_time;
            }
        }
        if (!c.ext_angles.empty()) {
            step_escorts(c);
            continue;
        }
        const Unit host = units_[c.carrier];

        uint32_t target = kNoTarget;
        if (!host.orders.empty() && host.orders.front().type == OrderType::Attack) {
            const uint32_t tgt = host.orders.front().target;
            if (tgt < units_.size() && units_[tgt].alive) {
                const Fixed dx = units_[tgt].x - host.x, dy = units_[tgt].y - host.y;
                if (c.leash.raw() <= 0 || dx * dx + dy * dy <= sq(c.leash)) target = tgt;
            }
        }

        static const bool kLaunchOld = std::getenv("OMC_CARRIER_LAUNCH_OLD") != nullptr;
        if (!kLaunchOld && !c.launch_periods.empty()) {
            step_staggered_launch(c, host, target, dt);
            continue;
        }
        if (target != kNoTarget) {
            while (int32_t(c.wing.size()) < c.count && c.proto_idx >= 0 &&
                   c.proto_idx < int32_t(spawn_protos_.size())) {
                Unit ic = spawn_protos_[c.proto_idx];
                ic.player = host.player;
                ic.x = host.x;
                ic.y = host.y;
                ic.loaded = true;
                ic.alive = true;
                ic.orders.clear();
                ic.target = kNoTarget;
                c.wing.push_back(add_unit(ic));
            }
            for (uint32_t id : c.wing) {
                if (id >= units_.size()) continue;
                Unit& ic = units_[id];
                if (!ic.alive) continue;
                if (ic.loaded) {
                    ic.loaded = false;
                    ic.x = host.x;
                    ic.y = host.y;
                    grid_touch(ic);
                }
                ic.orders.clear();
                ic.orders.push_back(Order{OrderType::Attack, Fixed(), Fixed(), target});
                ic.ever_ordered = true;
            }
        } else {
            for (uint32_t id : c.wing) {
                if (id >= units_.size()) continue;
                Unit& ic = units_[id];
                if (!ic.alive) continue;
                ic.loaded = true;
                ic.orders.clear();
                ic.target = kNoTarget;
            }
        }
    }
}

void World::step_staggered_launch(Carrier& c, const Unit& host, uint32_t target, Fixed dt) {
    while (int32_t(c.wing.size()) < c.count && c.proto_idx >= 0 && c.proto_idx < int32_t(spawn_protos_.size())) {
        Unit ic = spawn_protos_[c.proto_idx];
        ic.player = host.player;
        ic.x = host.x;
        ic.y = host.y;
        ic.loaded = true;
        ic.alive = true;
        ic.orders.clear();
        ic.target = kNoTarget;
        c.wing.push_back(add_unit(ic));
    }
    if (target == kNoTarget) {
        for (uint32_t id : c.wing) {
            if (id >= units_.size()) continue;
            Unit& ic = units_[id];
            if (!ic.alive) continue;
            ic.loaded = true;
            ic.orders.clear();
            ic.target = kNoTarget;
        }
        c.launch_idx = 0;
        c.launch_timer = Fixed();
        return;
    }
    uint32_t next = kNoTarget;
    for (uint32_t id : c.wing)
        if (id < units_.size() && units_[id].alive && units_[id].loaded) { next = id; break; }
    for (uint32_t id : c.wing) {
        if (id >= units_.size()) continue;
        Unit& ic = units_[id];
        if (!ic.alive || ic.loaded) continue;
        if (ic.orders.empty() || ic.orders.front().type != OrderType::Attack || ic.orders.front().target != target) {
            ic.orders.clear();
            ic.orders.push_back(Order{OrderType::Attack, Fixed(), Fixed(), target});
            ic.ever_ordered = true;
        }
    }
    if (next == kNoTarget) {
        c.launch_idx = 0;
        c.launch_timer = Fixed();
        return;
    }
    const std::vector<Fixed>& periods =
        !c.launch_up.empty() && !c.launch_periods_up.empty() && has_upgrade(host.player, c.launch_up)
            ? c.launch_periods_up : c.launch_periods;
    if (c.launch_timer.raw() <= 0) {
        const std::size_t i = std::size_t(c.launch_idx) < periods.size() ? std::size_t(c.launch_idx) : periods.size() - 1;
        c.launch_timer = periods[i];
    }
    c.launch_timer = c.launch_timer - dt;
    if (c.launch_timer.raw() > 0) return;
    c.launch_timer = Fixed();
    Unit& ic = units_[next];
    ic.loaded = false;
    ic.x = host.x;
    ic.y = host.y;
    grid_touch(ic);
    ic.orders.clear();
    ic.orders.push_back(Order{OrderType::Attack, Fixed(), Fixed(), target});
    ic.ever_ordered = true;
    ++c.launch_idx;
    if (c.launch_count > 0 && c.launch_idx >= c.launch_count) c.launch_idx = 0;
}

void World::step_escorts(Carrier& c) {
    for (std::size_t i = 0; i < c.wing.size();) {
        const uint32_t id = c.wing[i];
        if (id < units_.size() && units_[id].alive) {
            ++i;
            continue;
        }
        c.wing.erase(c.wing.begin() + std::ptrdiff_t(i));
        if (c.count > 0) --c.count;
    }
    const Unit host = units_[c.carrier];
    while (int32_t(c.wing.size()) < c.count && c.proto_idx >= 0 && c.proto_idx < int32_t(spawn_protos_.size())) {
        Unit ic = spawn_protos_[c.proto_idx];
        ic.player = host.player;
        ic.x = host.x;
        ic.y = host.y;
        ic.facing = host.facing;
        ic.loaded = false;
        ic.alive = true;
        ic.orders.clear();
        ic.target = kNoTarget;
        c.wing.push_back(add_unit(ic));
    }
    uint32_t target = kNoTarget;
    uint32_t tgt = host.target;
    if (!host.orders.empty() && host.orders.front().type == OrderType::Attack && host.orders.front().target != kNoTarget)
        tgt = host.orders.front().target;
    if (tgt < units_.size() && units_[tgt].alive && !are_allied(units_[tgt].player, host.player)) {
        const Fixed dx = units_[tgt].x - host.x, dy = units_[tgt].y - host.y;
        if (c.leash.raw() <= 0 || dx * dx + dy * dy <= sq(c.leash)) target = tgt;
    }
    for (std::size_t k = 0; k < c.wing.size(); ++k) {
        Unit& ic = units_[c.wing[k]];
        Fixed cs, sn;
        fixed_sincos(host.facing + c.ext_angles[k % c.ext_angles.size()], cs, sn);
        const Fixed hover = host.radius + ic.radius;
        carry_missile_to(c.wing[k], host.x + hover * cs, host.y + hover * sn);
        if (target != kNoTarget) {
            if (ic.orders.empty() || ic.orders.front().target != target) {
                ic.orders.clear();
                ic.orders.push_back(Order{OrderType::Attack, Fixed(), Fixed(), target});
                ic.ever_ordered = true;
            }
        } else {
            ic.facing = host.facing;
            ic.orders.clear();
            ic.target = kNoTarget;
        }
    }
}

void World::register_interceptor_arm(std::string catalog_id, int32_t proto_idx, int32_t count,
                              int32_t count_max, Fixed leash, Fixed build_time, Fixed launch_range) {
    InterceptorArm a;
    a.proto_idx = proto_idx;
    a.count = count;
    a.count_max = count_max;
    a.leash = leash;
    a.build_time = build_time;
    a.launch_range = launch_range;
    production_.interceptor_arm_reg[std::move(catalog_id)] = a;
}

void World::register_interceptor_launch(const std::string& catalog_id, std::vector<Fixed> periods, int32_t count,
                                 std::string up_id, std::vector<Fixed> up_periods) {
    auto it = production_.interceptor_arm_reg.find(catalog_id);
    if (it == production_.interceptor_arm_reg.end()) return;
    it->second.launch_periods = std::move(periods);
    it->second.launch_count = count;
    it->second.launch_up = std::move(up_id);
    it->second.launch_periods_up = std::move(up_periods);
}

void World::register_interceptor_hangar(const std::string& catalog_id, int32_t queue_size, int32_t minerals,
                                 int32_t gas, bool auto_build, bool auto_build_on, bool show_status) {
    auto it = production_.interceptor_arm_reg.find(catalog_id);
    if (it == production_.interceptor_arm_reg.end()) return;
    it->second.queue_size = queue_size;
    it->second.minerals = minerals;
    it->second.gas = gas;
    it->second.auto_build = auto_build;
    it->second.auto_build_on = auto_build_on;
    it->second.show_status = show_status;
}

int World::interceptors_deployed(uint32_t carrier) const {
    for (const Carrier& c : production_.carriers)
        if (c.carrier == carrier) {
            int n = 0;
            for (uint32_t id : c.wing)
                if (id < units_.size() && units_[id].alive && !units_[id].loaded) ++n;
            return n;
        }
    return 0;
}

}
