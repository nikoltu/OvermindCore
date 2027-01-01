#include "omc/sim/world.hpp"

#include <cstdlib>

#include "omc/sim/custom_resource.hpp"
#include "omc/sim/script_access.hpp"
#include "omc/sim/weapon.hpp"

namespace omc::sim {

namespace {

bool out_of_sight(const Unit& node) {
    static const bool kOld = std::getenv("OMC_HIDDEN_NODE_OLD") != nullptr;
    return node.hidden && !kOld;
}

bool used_up(const Unit& node) {
    static const bool kOld = std::getenv("OMC_GATHER_REMOVED_OLD") != nullptr;
    return node.resource_left <= 0 || (!kOld && !node.alive && !node.is_gas);
}

}

void World::return_dead_carry() {
    for (Unit& u : units_) {
        if (u.alive || u.carrying <= 0) continue;
        if (u.carry_kind != 0) {
            u.carrying = 0;
            u.carry_kind = 0;
            continue;
        }
        if (u.carry_source < units_.size()) {
            Unit& node = units_[u.carry_source];
            if (node.alive) node.resource_left += u.carrying;
        }
        u.carrying = 0;
    }
}

struct World::Harvest {
    World& world;
    Unit& u;
    const Fixed dt;

    void drop_order() {
        if (!u.orders.empty() && u.orders.front().type == OrderType::Gather) u.orders.erase(u.orders.begin());
    }

    void stage(std::int32_t command, std::int32_t at, std::uint32_t target) const {
        ScriptAccess::tap_stage(world, {u.id, kNoAbility, target, command, at});
    }

    void follow_kind() {
        const Unit* m = u.gather_target < world.units_.size() ? &world.units_[u.gather_target] : nullptr;
        if (m && m->alive && m->resource_left > 0) u.gathers_kind = m->resource_kind;
        if (u.mine_cd.raw() > 0 && u.extract_from != (m && m->resource_kind != 0 ? u.gather_target : kNoTarget)) {
            u.mine_cd = Fixed();
            if (u.extract_from != kNoTarget && !harvest_cancel_old()) stage(kGatherCommand, kStageCancel, u.extract_from);
            u.extract_from = kNoTarget;
        }
    }

    void extract(Unit& m) {
        u.extract_from = kNoTarget;
        const int32_t amt = m.resource_left < m.yield_amount ? m.resource_left : m.yield_amount;
        if (!m.alive || amt <= 0) return;
        m.resource_left -= amt;
        if (m.resource_left <= 0) m.alive = false;
        u.carrying = amt;
        u.carry_source = m.id;
        u.return_delay = m.return_delay;
        ScriptAccess::take_custom_load(world, u, m);
        stage(kReturnCommand, kStageWaitToReturn, kNoTarget);
    }

    void mine() {
        u.mine_cd = u.mine_cd - dt;
        if (u.mine_cd.raw() <= 0) {
            u.mine_cd = Fixed();
            u.in_gas_structure = false;
            if (u.gather_target < world.units_.size()) {
                Unit& m = world.units_[u.gather_target];
                if (m.resource_kind != 0) return extract(m);
                int32_t amt = (u.carry_override && u.carry_amount > 0)
                                  ? u.carry_amount
                                  : (m.yield_amount > 0 ? m.yield_amount
                                                        : (u.carry_amount > 0 ? u.carry_amount : 5));
                if (m.is_gas && !u.carry_override) amt += world.worker_research(u).gas_bonus;
                if (used_up(m)) return;
                if (m.resource_left < amt) amt = m.resource_left;
                u.carrying = amt;
                u.carry_source = u.gather_target;
                if (!u.carry_override && m.return_delay.raw() > 0) u.return_delay = m.return_delay;
                m.resource_left -= amt;
                if (m.resource_left <= 0 && world.events_.resource_empty_log.size() < 256)
                    world.events_.resource_empty_log.push_back(
                        ResourceEmptyEvent{u.player, m.id, m.x, m.y, m.is_gas});
                if (m.resource_left <= 0 && !m.is_gas) m.alive = false;
                if (amt > 0) stage(kReturnCommand, kStageWaitToReturn, kNoTarget);
            }
        }
    }

    std::uint32_t nearest_node(bool ordered_gas, bool near_old) const {
        const Fixed ref_x = near_old ? world.units_[u.gather_target].x : Fixed();
        const Fixed ref_y = near_old ? world.units_[u.gather_target].y : Fixed();
        const Fixed rr = u.acquire_radius;
        uint32_t best = kNoTarget;
        Fixed bd;
        for (const Unit& o : world.units_) {
            if (used_up(o) || out_of_sight(o)) continue;
            if (o.is_gas != u.gathers_gas || o.resource_kind != u.gathers_kind) continue;
            if (ordered_gas && !world.gas_node_harvestable(o, u.player)) continue;
            if (near_old) {
                const Fixed rx = o.x - ref_x, ry = o.y - ref_y;
                if (rx * rx + ry * ry > rr * rr) continue;
            }
            Fixed d = dist2(u, o);
            if (best == kNoTarget || d < bd) {
                best = o.id;
                bd = d;
            }
        }
        return best;
    }

    bool have_node() {
        const bool ordered_gas = world.rules_.gas_harvest_ordered && u.gathers_gas;
        if (ordered_gas && u.carrying <= 0 && u.gather_target != kNoTarget &&
            (u.gather_target >= world.units_.size() || !world.gas_node_harvestable(world.units_[u.gather_target], u.player))) {
            u.gather_target = kNoTarget;
            u.in_gas_structure = false;
            drop_order();
            return false;
        }
        if ((!ordered_gas || u.gather_target == kNoTarget) &&
            (u.gather_target == kNoTarget || u.gather_target >= world.units_.size() ||
             used_up(world.units_[u.gather_target]))) {
            static const bool kGatherIdleOld = std::getenv("OMC_GATHER_IDLE_OLD") != nullptr;
            const bool near_old = !kGatherIdleOld && u.acquire_radius.raw() > 0 && u.gather_target < world.units_.size();
            const uint32_t best = u.gathers_kind != 0 && !near_old ? kNoTarget : nearest_node(ordered_gas, near_old);
            if (best != kNoTarget || !near_old) u.gather_target = best;
            if (best == kNoTarget && u.carrying <= 0 && !kGatherIdleOld) {
                u.in_gas_structure = false;
                u.gather_target = kNoTarget;
                u.gathers_kind = 0;
                drop_order();
                return false;
            }
        }
        return true;
    }

    std::uint32_t nearest_dropoff() const {
        if (world.scratch_.dropoffs_tick != world.tick_ || world.scratch_.dropoffs_n != world.units_.size()) {
            world.scratch_.dropoffs.clear();
            for (const Unit& d : world.units_)
                if ((d.drop_off_ground || d.drop_off_air) && !d.catalog_id.empty()) world.scratch_.dropoffs.push_back(d.id);
            world.scratch_.dropoffs_tick = world.tick_;
            world.scratch_.dropoffs_n = world.units_.size();
        }
        std::uint32_t best = kNoTarget;
        Fixed bd;
        for (const std::uint32_t di : world.scratch_.dropoffs) {
            const Unit& d = world.units_[di];
            if (!d.alive || d.player != u.player || d.id == u.id || d.catalog_id.empty() || d.constructing ||
                d.speed.raw() != 0 || d.resource_left > 0 || d.is_worker)
                continue;
            if (!(d.flying ? d.drop_off_air : d.drop_off_ground)) continue;
            if (d.land_early) continue;
            const Fixed ddx = d.x - u.x, ddy = d.y - u.y;
            const Fixed dd = ddx * ddx + ddy * ddy;
            if (best == kNoTarget || dd < bd) { best = d.id; bd = dd; }
        }
        return best;
    }

    void deliver() {
        if (u.carry_kind != 0) ScriptAccess::drop_custom_load(world, u);
        else earn();
        u.carrying = 0;
        world.last_progress_tick_ = world.tick_;
        u.return_cd = u.return_delay;
        stage(kReturnCommand, kStageDropOff, u.home_depot);
    }

    void earn() {
        Player& p = world.player(u.player);
        (u.gathers_gas ? p.gas : p.minerals) += u.carrying;
        (u.gathers_gas ? p.gas_collected : p.minerals_collected) += u.carrying;
        if (world.stat_sink_) world.stat_sink_->on_income(u.player, u.gathers_gas ? 0 : u.carrying, u.gathers_gas ? u.carrying : 0);
    }

    void bring_home() {
        const std::uint32_t best = nearest_dropoff();
        if (best != kNoTarget) u.home_depot = best;
        else if (world.rules_.cargo_idle_without_dropoff &&
                 (u.home_depot >= world.units_.size() || !world.units_[u.home_depot].alive || world.units_[u.home_depot].player != u.player ||
                  world.units_[u.home_depot].constructing ||
                  !(world.units_[u.home_depot].flying ? world.units_[u.home_depot].drop_off_air : world.units_[u.home_depot].drop_off_ground))) {
            drop_order();
            u.path.clear();
            return;
        }
        if (u.home_depot >= world.units_.size() || !world.units_[u.home_depot].alive) return;
        Unit& d = world.units_[u.home_depot];
        if (!(d.flying ? d.drop_off_air : d.drop_off_ground) || d.land_early) return;
        Fixed reach = u.radius + d.radius + Fixed::from_ratio(1, 4);
        const bool at_dropoff = d.footprint_offsets.empty() ? within_reach(world.nav_, u, d, reach)
                                                            : dist2(u, d) <= reach * reach || (world.rules_.return_dock_footprint && touches_body(world.nav_, u, d));
        if (at_dropoff) {
            deliver();
        } else {
            const Fixed left = isqrt(dist2(u, d)) - reach;
            world.move_unit_toward(u, d.x, d.y, world.move_step(u, dt, harvest_brake(true) && left.raw() > 0 ? left : Fixed::from_raw(-1)));
        }
    }

    struct Dock {
        bool docked = false;
        bool gas_fp = false;
        Fixed fp_gap = Fixed::from_raw(-1);
    };

    void dock_at_gas(const Unit& m, Dock& at) const {
        at.gas_fp = true;
        const bool grid = world.nav_.configured();
        int ocx = m.x.floor(), ocy = m.y.floor();
        if (grid) world.nav_.to_cell(m.x, m.y, ocx, ocy);
        const Fixed half = grid ? Fixed::from_raw(world.nav_.cell_size().raw() / 2) : Fixed::from_ratio(1, 2);
        Fixed best2;
        bool any = false;
        for (const auto& [ox, oy] : m.footprint_offsets) {
            Fixed cx = Fixed::from_int(ocx + int(ox)) + half, cy = Fixed::from_int(ocy + int(oy)) + half;
            if (grid) world.nav_.cell_center(ocx + int(ox), ocy + int(oy), cx, cy);
            Fixed ex = u.x > cx ? u.x - cx : cx - u.x;
            Fixed ey = u.y > cy ? u.y - cy : cy - u.y;
            ex = ex > half ? ex - half : Fixed();
            ey = ey > half ? ey - half : Fixed();
            const Fixed e2 = ex * ex + ey * ey;
            if (!any || e2 < best2) { best2 = e2; any = true; }
        }
        at.docked = any && best2 <= u.radius * u.radius;
        if (any) at.fp_gap = isqrt(best2) - u.radius;
    }

    Dock dock_at(const Unit& m, Fixed reach) const {
        Dock at;
        at.docked = m.footprint_offsets.empty() ? within_reach(world.nav_, u, m, reach) : dist2(u, m) <= reach * reach;
        if (world.rules_.gas_worker_inside && m.is_gas && !m.footprint_offsets.empty()) dock_at_gas(m, at);
        if (!at.gas_fp && world.rules_.gather_dock_footprint && !m.footprint_offsets.empty() && world.nav_.configured()) {
            at.docked = touches_body(world.nav_, u, m);
        }
        return at;
    }

    bool taken() const {
        for (const Unit& w : world.units_)
            if (w.alive && w.id != u.id && w.in_gas_structure && w.gather_target == u.gather_target)
                return true;
        return false;
    }

    bool worked_on() const {
        int active = 0;
        for (const Unit& w : world.units_)
            if (w.alive && w.id != u.id && !w.saturation_exempt &&
                w.gather_target == u.gather_target && w.mine_cd.raw() > 0 &&
                (!world.rules_.gather_bounce || (!w.orders.empty() && w.orders.front().type == OrderType::Gather)))
                ++active;
        return active >= 1;
    }

    int assigned_to(const Unit& o) const {
        int n = 0;
        for (const Unit& w : world.units_)
            if (w.alive && w.id != u.id && !w.saturation_exempt && w.gather_target == o.id &&
                !w.orders.empty() && w.orders.front().type == OrderType::Gather)
                ++n;
        return n;
    }

    int approaching(const Unit& o) const {
        int n = 0;
        for (const Unit& w : world.units_)
            if (w.alive && w.id != u.id && !w.saturation_exempt && w.gather_target == o.id && w.carrying <= 0 &&
                !w.orders.empty() && w.orders.front().type == OrderType::Gather)
                ++n;
        return n;
    }

    static int assign_cap(const Unit& o) { return o.is_gas ? o.miners_max : o.miners_max + 1; }

    std::uint32_t free_patch_near(const Unit& m) const {
        const Fixed rr = u.acquire_radius;
        std::uint32_t best = kNoTarget;
        Fixed best_d2;
        for (const Unit& o : world.units_) {
            if (!o.alive || o.resource_left <= 0 || out_of_sight(o) || o.id == m.id || !same_resource(o, m)) continue;
            const Fixed dx = o.x - m.x, dy = o.y - m.y;
            if (dx * dx + dy * dy > rr * rr) continue;
            int assigned = 0;
            bool busy = false;
            for (const Unit& w : world.units_) {
                if (!w.alive || w.id == u.id || w.saturation_exempt || w.gather_target != o.id) continue;
                if (w.orders.empty() || w.orders.front().type != OrderType::Gather) continue;
                ++assigned;
                if (w.mine_cd.raw() > 0) { busy = true; break; }
                if (w.carrying <= 0) {
                    const Fixed reach = w.radius + o.radius + Fixed::from_int(1);
                    const Fixed wx = w.x - o.x, wy = w.y - o.y;
                    if (wx * wx + wy * wy <= reach * reach) { busy = true; break; }
                }
            }
            if (busy) continue;
            if (o.miners_max > 0 && assigned >= o.miners_max + 1) continue;
            const Fixed ux = o.x - u.x, uy = o.y - u.y, d2 = ux * ux + uy * uy;
            if (best == kNoTarget || d2 < best_d2) { best = o.id; best_d2 = d2; }
        }
        return best;
    }

    std::uint32_t least_approached(const Unit& m) const {
        std::uint32_t best = kNoTarget;
        int best_n = approaching(m) - 1;
        Fixed best_d2;
        const Fixed rr = u.acquire_radius;
        for (const Unit& o : world.units_) {
            if (!o.alive || o.resource_left <= 0 || out_of_sight(o) || o.id == u.gather_target || !same_resource(o, m)) continue;
            const Fixed dx = o.x - m.x, dy = o.y - m.y;
            const Fixed d2 = dx * dx + dy * dy;
            if (d2 > rr * rr) continue;
            const int n = approaching(o);
            if (n < best_n || (n == best_n && best != kNoTarget && d2 < best_d2)) {
                best = o.id;
                best_n = n;
                best_d2 = d2;
            }
        }
        return best;
    }

    std::uint32_t least_assigned(const Unit& m) const {
        std::uint32_t best = kNoTarget;
        Fixed best_d2;
        const Fixed rr = u.acquire_radius;
        const bool under_max_here = assigned_to(m) < assign_cap(m);
        for (int pass = 0; pass < 2 && best == kNoTarget; ++pass) {
            if (pass == 1 && under_max_here) break;
            for (const Unit& o : world.units_) {
                if (!o.alive || o.resource_left <= 0 || out_of_sight(o) || o.id == u.gather_target) continue;
                if (!same_resource(o, m)) continue;
                if (world.rules_.gas_harvest_ordered && o.is_gas) continue;
                const Fixed dx = o.x - m.x, dy = o.y - m.y;
                const Fixed d2 = dx * dx + dy * dy;
                if (d2 > rr * rr) continue;
                if (o.miners_max > 0) {
                    const int assigned = assigned_to(o);
                    if (assigned >= (pass == 0 ? o.miners_max : assign_cap(o))) continue;
                }
                if (best == kNoTarget || d2 < best_d2) { best = o.id; best_d2 = d2; }
            }
        }
        return best;
    }

    void choose_other(const Unit& m) {
        if (world.rules_.gather_bounce && u.acquire_radius.raw() > 0 && !m.is_gas) {
            const std::uint32_t free_node = free_patch_near(m);
            if (free_node != kNoTarget) {
                u.gather_target = free_node;
                return;
            }
        }
        std::uint32_t best = kNoTarget;
        if (world.rules_.gather_even && u.acquire_radius.raw() > 0 && !m.is_gas) best = least_approached(m);
        else if (u.acquire_radius.raw() > 0) best = least_assigned(m);
        if (best != kNoTarget) u.gather_target = best;
    }

    void start_mining(const Unit& m) {
        u.mine_cd = m.harvest_time.raw() > 0
                        ? m.harvest_time
                        : (u.mine_time.raw() > 0 ? u.mine_time
                                                 : Fixed::parse(m.is_gas ? "1.981" : "2.786"));
        if (u.mine_time_mult.raw() > 0) u.mine_cd = u.mine_cd * u.mine_time_mult;
        if (world.rules_.gas_worker_inside && m.is_gas && u.mine_cd.raw() > 0) u.in_gas_structure = true;
        if (m.resource_kind != 0) u.extract_from = m.id;
        stage(kGatherCommand, kStageHarvest, m.id);
    }

    void leave_stalled(const Unit& m) {
        u.gather_stall_ticks = 0;
        uint32_t best = kNoTarget;
        Fixed best_d2;
        const Fixed rr = u.acquire_radius;
        for (const Unit& o : world.units_) {
            if (!o.alive || o.resource_left <= 0 || out_of_sight(o) || o.id == u.gather_target || !same_resource(o, m)) continue;
            if (world.rules_.gas_harvest_ordered && o.is_gas) continue;
            const Fixed dx = o.x - u.x, dy = o.y - u.y, d2 = dx * dx + dy * dy;
            if (d2 > rr * rr) continue;
            if (best == kNoTarget || d2 < best_d2) { best = o.id; best_d2 = d2; }
        }
        if (best != kNoTarget) u.gather_target = best;
    }

    static bool harvest_brake(bool drop) {
        static const char* kEnv = std::getenv("OMC_HARVEST_BRAKE");
        static const std::string kBrake = kEnv ? std::string(kEnv) : std::string("drop");
        return kBrake == "both" || kBrake == (drop ? "drop" : "mine");
    }

    void walk_to(const Unit& m, const Dock& at, Fixed reach) {
        const Fixed bx = u.x, by = u.y;
        const Fixed left = at.gas_fp ? at.fp_gap : isqrt(dist2(u, m)) - reach;
        Fixed step = world.move_step(u, dt, harvest_brake(false) && left.raw() > 0 ? left : Fixed::from_raw(-1));
        if (at.gas_fp) {
            const Fixed cap = (at.fp_gap.raw() > 0 ? at.fp_gap : Fixed()) + Fixed::from_ratio(1, 64);
            if (step > cap) step = cap;
        }
        world.move_unit_toward(u, m.x, m.y, step);
        if (u.x == bx && u.y == by) {
            if (++u.gather_stall_ticks >= kTicksPerSecond && u.acquire_radius.raw() > 0) {
                leave_stalled(m);
            }
        } else {
            u.gather_stall_ticks = 0;
        }
    }

    void work_node(const Unit& m) {
        Fixed reach = u.radius + m.radius + Fixed::from_ratio(1, 4);
        const Dock at = dock_at(m, reach);
        if (!at.docked) return walk_to(m, at, reach);
        if (world.rules_.gas_harvest_ordered && m.is_gas && m.constructing) return;
        if (world.rules_.gas_worker_inside && m.is_gas && m.miners_max <= 0 && !u.saturation_exempt && taken()) return;
        if (m.miners_max > 0 && !u.saturation_exempt && worked_on()) return choose_other(m);
        start_mining(m);
    }
};

void World::step_gather(Unit& u, Fixed dt) {
    Harvest h{*this, u, dt};
    h.follow_kind();
    if (u.mine_cd.raw() > 0) return h.mine();
    if (u.return_cd.raw() > 0) {
        u.return_cd = u.return_cd - dt;
        return;
    }
    if (!h.have_node()) return;
    if (u.carrying > 0) h.bring_home();
    else if (u.gather_target < units_.size()) h.work_node(units_[u.gather_target]);
}

uint32_t World::nearest_mineral_node(Fixed x, Fixed y) const {
    uint32_t node = kNoTarget;
    Fixed best;
    for (uint32_t i = 0; i < units_.size(); ++i) {
        const Unit& n = units_[i];
        if (!n.alive || n.resource_left <= 0 || n.is_gas || n.resource_kind != 0 || out_of_sight(n)) continue;
        const Fixed dx = n.x - x, dy = n.y - y;
        const Fixed d2 = dx * dx + dy * dy;
        if (node == kNoTarget || d2 < best) { best = d2; node = i; }
    }
    return node;
}

}
