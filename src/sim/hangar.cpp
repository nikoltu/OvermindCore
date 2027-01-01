#include "omc/sim/script_access.hpp"
#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

namespace omc::sim {

namespace {

bool carrier_scan_old() {
    static const bool old = std::getenv("OMC_CARRIER_SCAN_OLD") != nullptr;
    return old;
}

bool carrier_keep_old() {
    static const bool old = std::getenv("OMC_CARRIER_KEEP_OLD") != nullptr;
    return old || carrier_scan_old();
}

template <class V>
auto* find_carrier(V& carriers, uint32_t id) {
    for (auto& c : carriers)
        if (c.carrier == id) return &c;
    return static_cast<decltype(&carriers[0])>(nullptr);
}

bool hangar_limit_old() {
    static const bool old = std::getenv("OMC_HANGAR_LIMIT_OLD") != nullptr;
    return old;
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

void World::hangar_fill(uint32_t carrier, int32_t count) {
    static const bool kAdds = std::getenv("OMC_MAGAZINE_ARM_OLD") == nullptr;
    if (Carrier* c = find_carrier(production_.carriers, carrier)) {
        ScriptAccess::limit_hangar(*this, *c);
        c->count = std::max(std::min(kAdds ? c->count + count : std::max(c->count, count), c->count_max), hangar_limit_old() ? 0 : c->count);
    }
}

bool World::hangar_auto_build(uint32_t carrier) const {
    const Carrier* c = find_carrier(production_.carriers, carrier);
    return c && c->queue_size > 0 && c->auto_build;
}

bool World::set_hangar_auto_build(uint32_t carrier, bool on, bool by_script) {
    Carrier* c = find_carrier(production_.carriers, carrier);
    if (!c || c->queue_size <= 0) return false;
    static const bool kRefill = std::getenv("OMC_HANGAR_REFILL_ONLY") != nullptr;
    static const bool kTurns = std::getenv("OMC_HANGAR_SWITCH_TURNS") != nullptr;
    if (by_script && kTurns) on = !c->auto_build;
    c->switched_tick = by_script ? tick() : -1;
    c->switched_from = c->auto_build;
    c->refill_only = by_script && on && kRefill;
    c->auto_build = on;
    return true;
}

void ScriptAccess::drop_hangar_switch(World& world, std::uint32_t carrier) {
    static const bool kLost = std::getenv("OMC_HANGAR_SWITCH_LOST") != nullptr;
    if (!kLost || world.production_.carriers.empty()) return;
    Carrier* c = find_carrier(world.production_.carriers, carrier);
    if (c && c->switched_tick == world.tick()) c->auto_build = c->switched_from;
}

void ScriptAccess::set_hangar_limits(World& world, const std::string& catalog_id, const std::vector<std::pair<std::string, int>>& upgrades) {
    const auto arm = world.production_.interceptor_arm_reg.find(catalog_id);
    if (arm == world.production_.interceptor_arm_reg.end()) return;
    for (const auto& [id, most] : upgrades) {
        arm->second.limit_ups.push_back(id);
        arm->second.limit_counts.push_back(most);
    }
}

void ScriptAccess::limit_hangar(World& world, Carrier& c) {
    if (hangar_limit_old()) return;
    const Unit& host = world.units_[c.carrier];
    const auto found = world.production_.interceptor_arm_reg.find(host.catalog_id);
    if (found == world.production_.interceptor_arm_reg.end() || found->second.limit_ups.empty()) return;
    const InterceptorArm& arm = found->second;
    c.count_max = arm.count_max;
    const std::vector<std::string>& have = world.researched(host.player);
    for (auto id = have.rbegin(); id != have.rend(); ++id) {
        const auto at = std::find(arm.limit_ups.begin(), arm.limit_ups.end(), *id);
        if (at == arm.limit_ups.end()) continue;
        c.count_max = arm.limit_counts[std::size_t(at - arm.limit_ups.begin())];
        break;
    }
    while (c.queued > 0 && c.count + c.queued > c.count_max && world.hangar_cancel_slot(c.carrier, c.queued - 1)) {
    }
}

void ScriptAccess::own_wing(World& world, const Carrier& c) {
    static const bool kOld = std::getenv("OMC_HANGAR_WING_OWNER_OLD") != nullptr;
    if (kOld) return;
    const int32_t owner = world.units_[c.carrier].player;
    for (const uint32_t id : c.wing)
        if (id < world.units_.size() && world.units_[id].alive && world.units_[id].loaded && world.units_[id].player != owner) change_owner(world, world.units_[id], owner, true);
}

uint32_t ScriptAccess::wing_target(const World& world, const Carrier& c) {
    const Unit& host = world.units_[c.carrier];
    for (const uint32_t id : c.wing) {
        if (id >= world.units_.size() || !world.units_[id].alive || world.units_[id].loaded) continue;
        const std::vector<Order>& orders = world.units_[id].orders;
        if (orders.empty() || orders.front().type != OrderType::Attack || orders.front().target >= world.units_.size()) continue;
        const Unit& prey = world.units_[orders.front().target];
        const Fixed dx = prey.x - host.x, dy = prey.y - host.y;
        if (!prey.alive || world.are_allied(prey.player, host.player) || world.hidden_from(host.player, prey)) continue;
        if (c.leash.raw() <= 0 || dx * dx + dy * dy <= sq(c.leash)) return prey.id;
    }
    return kNoTarget;
}

void ScriptAccess::recall_wing(World& world, const Carrier& c) {
    static const bool kOld = std::getenv("OMC_HANGAR_RECALL_OLD") != nullptr;
    const Unit& host = world.units_[c.carrier];
    for (const uint32_t id : c.wing) {
        if (id >= world.units_.size()) continue;
        Unit& craft = world.units_[id];
        if (!craft.alive || (!kOld && craft.loaded)) continue;
        const Fixed dx = host.x - craft.x, dy = host.y - craft.y, reach = host.radius + craft.radius;
        craft.target = kNoTarget;
        if (kOld || host.loaded || dx * dx + dy * dy <= reach * reach) {
            craft.loaded = true;
            craft.orders.clear();
        } else if (craft.orders.empty() || craft.orders.front().type != OrderType::Move || craft.orders.front().tx != host.x || craft.orders.front().ty != host.y) {
            craft.orders.clear();
            craft.orders.push_back(Order{OrderType::Move, host.x, host.y, kNoTarget});
        }
    }
}

bool World::hangar_enqueue(uint32_t carrier) {
    Carrier* c = find_carrier(production_.carriers, carrier);
    if (!c || c->queue_size <= 0 || carrier >= units_.size() || !units_[carrier].alive) return false;
    ScriptAccess::limit_hangar(*this, *c);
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
    if (c.auto_build && c.queued == 0 && c.count < (c.refill_only ? std::min(c.count_start, c.count_max) : c.count_max)) hangar_enqueue(c.carrier);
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
        ScriptAccess::limit_hangar(*this, c);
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
        ScriptAccess::own_wing(*this, c);
        const Unit host = units_[c.carrier];

        uint32_t target = kNoTarget;
        static const bool kOrderedOld = std::getenv("OMC_HANGAR_ORDERED_ONLY_OLD") != nullptr;
        const bool ordered = !host.orders.empty() && host.orders.front().type == OrderType::Attack;
        const bool passing = !host.orders.empty() && host.orders.front().type == OrderType::Move;
        if (ordered || (!kOrderedOld && !passing)) {
            const uint32_t tgt = ordered ? host.orders.front().target : host.target;
            if (tgt < units_.size() && units_[tgt].alive && (ordered || !are_allied(units_[tgt].player, host.player))) {
                const Fixed dx = units_[tgt].x - host.x, dy = units_[tgt].y - host.y;
                if (c.leash.raw() <= 0 || dx * dx + dy * dy <= sq(c.leash)) target = tgt;
            }
        }
        if (target == kNoTarget && !ordered && !passing && !carrier_keep_old()) target = ScriptAccess::wing_target(*this, c);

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
                events_.tap_created(c.carrier, c.wing.back(), TapCreated::By::Unknown);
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
            ScriptAccess::recall_wing(*this, c);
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
        events_.tap_created(c.carrier, c.wing.back(), TapCreated::By::Unknown);
    }
    if (target == kNoTarget) {
        ScriptAccess::recall_wing(*this, c);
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
        events_.tap_created(c.carrier, c.wing.back(), TapCreated::By::Unknown);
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
                              int32_t count_max, Fixed leash, Fixed build_time, Fixed launch_range, Fixed launch_scan) {
    InterceptorArm a;
    a.proto_idx = proto_idx;
    a.count = count;
    a.count_max = count_max;
    a.leash = leash;
    a.build_time = build_time;
    a.launch_range = launch_range;
    a.launch_scan = launch_scan;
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

void ScriptAccess::give_launchers(World& world, Unit& u) {
    if (!world.effect_state_.attack_spawn_reg.empty() && u.attack_spawn_proto < 0) {
        auto it = world.effect_state_.attack_spawn_reg.find(u.catalog_id);
        if (it != world.effect_state_.attack_spawn_reg.end()) {
            u.attack_spawn_proto = it->second.first;
            u.attack_spawn_count = it->second.second;
        }
    }
    if (!world.production_.interceptor_arm_reg.empty()) {
        auto it = world.production_.interceptor_arm_reg.find(u.catalog_id);
        if (it != world.production_.interceptor_arm_reg.end()) {
            const InterceptorArm& a = it->second;
            Carrier c;
            c.carrier = u.id;
            c.count = a.count;
            c.count_start = a.count;
            c.count_max = a.count_max;
            c.leash = a.leash;
            c.build_time = a.build_time;
            c.build_timer = a.build_time;
            c.proto_idx = a.proto_idx;
            c.queue_size = a.queue_size;
            c.minerals = a.minerals;
            c.gas = a.gas;
            c.auto_build = a.auto_build && a.auto_build_on;
            c.show_status = a.show_status;
            c.launch_periods = a.launch_periods;
            c.launch_periods_up = a.launch_periods_up;
            c.launch_up = a.launch_up;
            c.launch_count = a.launch_count;
            static const bool kLaunchRangeOld = std::getenv("OMC_CARRIER_RANGE_OLD") != nullptr;
            if (!kLaunchRangeOld && u.wpn_range.raw() <= 0 && a.launch_range.raw() > 0) u.wpn_range = a.launch_range;
            if (!carrier_scan_old() && u.acquire_range.raw() <= 0)
                u.acquire_range = a.launch_scan.raw() > 0 ? std::max(a.launch_scan, a.launch_range + Fixed::from_ratio(1, 2)) : std::max(u.sight - Fixed::from_ratio(7, 2), a.launch_range);
            c.ext_angles = a.ext_angles;
            world.production_.carriers.push_back(std::move(c));
        }
    }
}

void ScriptAccess::give_placed_launchers(World& world) {
    static const bool kOld = std::getenv("OMC_PLACED_LAUNCHERS_OLD") != nullptr;
    if (kOld) return;
    for (Unit& u : world.units_)
        if (u.alive && !find_carrier(world.production_.carriers, u.id)) give_launchers(world, u);
}

}
