#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/sim/addon_forms.hpp"
#include "omc/sim/behavior_senses.hpp"
#include "omc/sim/build.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/weapon.hpp"
#include "world_internal.hpp"

namespace omc::sim {

void World::release_after_build() {
    for (size_t k_u = 0, n_u = scan_count(); k_u < n_u; ++k_u) {
        Unit& u = units_[scan_id(k_u)];
        if (u.after_build.empty() || !u.alive || is_building_now(u.id)) continue;
        if (rising(u.id)) continue;
        if (!queue_behind_land_old() && (order_held(u.id) || u.lift_lock.raw() > 0 || is_morphing(u.id))) continue;
        std::vector<Order> q;
        q.swap(u.after_build);
        prune_grounded(u, q);
        for (const Order& o : q) issue(u.id, o, true);
    }
}

void World::step_landing(Fixed dt) {
    auto refund_addon = [this](Unit& u) {
        if (u.land_addon != 0) {
            player(u.player).minerals += u.land_addon_minerals;
            player(u.player).gas += u.land_addon_gas;
        }
        u.land_addon = 0;
    };
    for (Unit& u : units_) {
        if (u.land_wait) step_land_wait(u);
        if (!u.land_pending) continue;
        if (!u.alive || (!u.flying && !u.land_early)) {
            u.land_pending = false;
            u.land_early = false;
            refund_addon(u);
            continue;
        }
        if (u.land_timer.raw() < 0) {
            if (!u.orders.empty()) {
                const Order& o = u.orders.front();
                if (o.type != OrderType::Move || o.tx != u.land_x || o.ty != u.land_y) {
                    u.land_pending = false;
                    refund_addon(u);
                }
                continue;
            }
            const Fixed gx = u.land_x - u.x, gy = u.land_y - u.y;
            const Fixed d = isqrt(gx * gx + gy * gy);
            if (d.raw() > 0) {
                const Fixed st = (u.speed.raw() > 0 ? u.speed : u.speed_air) * dt;
                if (st.raw() <= 0 || st >= d) {
                    u.x = u.land_x;
                    u.y = u.land_y;
                } else {
                    u.x = u.x + gx * st / d;
                    u.y = u.y + gy * st / d;
                }
                grid_touch(u);
                continue;
            }
            u.land_timer = u.land_time;
            u.lift_lock = u.land_time;
            static const bool kLandFlagOld = std::getenv("OMC_LAND_FLAG_EARLY_OLD") != nullptr;
            if (!kLandFlagOld && land(u.id, u.land_x, u.land_y, false)) u.land_early = true;
        }
        u.land_timer = u.land_timer - dt;
        if (u.land_timer.raw() > 0) continue;
        u.land_pending = false;
        const bool early = u.land_early;
        u.land_early = false;
        if (early && u.alive) finish_land(u.id);
        const bool landed = early || land(u.id, u.land_x, u.land_y);
        if (landed && u.land_addon != 0 && build_addon(u.id, u.land_addon, u.land_addon_time)) {
            u.land_addon = 0;
            continue;
        }
        refund_addon(u);
    }
}

bool World::cancel_construction(uint32_t building, int32_t mineral_cost, int32_t gas_cost, Fixed refund) {
    if (building >= units_.size()) return false;
    Unit& u = units_[building];
    if (!u.alive || !u.constructing) return false;
    Player& pp = player(u.player);
    const int64_t one = Fixed::from_int(1).raw();
    const int64_t up = one - 1 - one / 8;
    pp.minerals += int32_t((int64_t(mineral_cost) * refund.raw() + up) / one);
    pp.gas += int32_t((int64_t(gas_cost) * refund.raw() + up) / one);
    const Fixed bx = u.x, by = u.y;
    const int32_t bplayer = u.player;
    u.alive = false;
    u.constructing = false;
    auto mf = production_.morph_founder.find(building);
    if (mf != production_.morph_founder.end()) {
        Unit drone = mf->second;
        production_.morph_founder.erase(mf);
        drone.player = bplayer;
        drone.x = bx;
        drone.y = by;
        drone.alive = true;
        drone.constructing = false;
        drone.hp = drone.hp_max;
        drone.shields = drone.shields_max;
        drone.cooldown = Fixed();
        drone.target = kNoTarget;
        drone.construct_target = kNoTarget;
        drone.orders.clear();
        add_unit(drone);
    }
    return true;
}

bool World::cancel_worker_build(uint32_t builder, int32_t mineral_cost, int32_t gas_cost) {
    for (size_t i = 0; i < production_.worker_builds.size(); ++i) {
        if (production_.worker_builds[i].builder != builder) continue;
        if (builder < units_.size()) {
            Player& pp = player(units_[builder].player);
            pp.minerals += mineral_cost;
            pp.gas += gas_cost;
            units_[builder].orders.clear();
        }
        production_.worker_builds.erase(production_.worker_builds.begin() + i);
        return true;
    }
    return false;
}

bool World::can_place_past_hidden(const TerrainMap& t, int fx, int fy, int fw, int fh, bool ignore_buildable) const {
    if (t.can_place(fx, fy, fw, fh, ignore_buildable)) return true;
    static const bool kHiddenFootprintOld = std::getenv("OMC_HIDDEN_FOOTPRINT_OLD") != nullptr;
    if (kHiddenFootprintOld || ignore_buildable || !t.in_bounds(fx, fy) || !t.in_bounds(fx + fw - 1, fy + fh - 1)) return false;
    std::vector<std::pair<int, int>> freed;
    for (const Unit& u : units_) {
        if (!u.hidden || !u.alive || !hidden_footprint_free(u)) continue;
        int ucx, ucy;
        t.to_cell(u.x, u.y, ucx, ucy);
        if (ucx < fx - 16 || ucx > fx + fw + 16 || ucy < fy - 16 || ucy > fy + fh + 16) continue;
        for (const std::pair<int16_t, int16_t>& o : u.footprint_offsets) freed.emplace_back(ucx + o.first, ucy + o.second);
    }
    if (freed.empty()) return false;
    const std::uint8_t base = t.level(fx, fy);
    for (int y = fy; y < fy + fh; ++y)
        for (int x = fx; x < fx + fw; ++x) {
            if (t.level(x, y) != base) return false;
            if (!t.is_buildable(x, y) && std::find(freed.begin(), freed.end(), std::make_pair(x, y)) == freed.end()) return false;
        }
    return true;
}

bool World::build_site_fits(uint32_t builder, Fixed x, Fixed y, const Unit& proto, CmdError& why) const {
    static const bool kSilentOld = std::getenv("OMC_BUILD_SITE_OLD") != nullptr;
    why = CmdError::None;
    if (builder >= units_.size() || !units_[builder].alive) return false;
    const int32_t bp = units_[builder].player;
    if (!unit_allowed(bp, proto.catalog_id)) {
        why = CmdError::TechRequirementsNotMet;
        return false;
    }
    if (!creep_placement_ok(proto, x, y)) {
        why = proto.requires_creep ? CmdError::CantBuildTooFarFromCreepSource : CmdError::CantBuildTooCloseToCreepSource;
        return false;
    }
    if (!resource_halo_ok(proto, x, y)) { why = CmdError::CantBuildTooCloseToResources; return false; }
    if (placement_.configured()) {
        int cx = 0, cy = 0;
        placement_.to_cell(x, y, cx, cy);
        int minx = 0, maxx = 0, miny = 0, maxy = 0;
        for (const std::pair<int16_t, int16_t>& o : proto.footprint_offsets) {
            if (o.first < minx) minx = o.first;
            if (o.first > maxx) maxx = o.first;
            if (o.second < miny) miny = o.second;
            if (o.second > maxy) maxy = o.second;
        }
        const int fx = cx + minx, fy = cy + miny;
        const int fw = maxx - minx + 1, fh = maxy - miny + 1;
        if (!can_place_past_hidden(placement_, fx, fy, fw, fh, proto.requires_vespene)) {
            if (!kSilentOld) why = CmdError::CantBuildLocationBlocked;
            return false;
        }
        if (!footprint_clear_of_blockers(*this, placement_, fx, fy, fw, fh, builder,
                                         proto.requires_vespene)) {
            why = CmdError::CantBuildLocationBlocked;
            return false;
        }
    }
    if (!placement_.configured() && site_blocked(proto, x, y, builder)) { why = CmdError::CantBuildLocationBlocked; return false; }
    if (site_reserved(proto, x, y, bp, builder)) { why = CmdError::CantBuildLocationBlocked; return false; }
    if (proto.needs_power && !powered_at(x, y, units_[builder].player)) {
        why = CmdError::CantBuildTooFarFromBuildPowerSource;
        return false;
    }
    if (proto.requires_vespene) {
        bool on_node = false;
        for (const Unit& n : units_) {
            if (!n.alive || !n.is_gas || n.resource_left <= 0) continue;
            const Fixed dx = n.x - x, dy = n.y - y;
            const Fixed rr = n.radius.raw() > 0 ? n.radius : Fixed::from_int(1);
            if (dx * dx + dy * dy <= rr * rr) {
                on_node = true;
                break;
            }
        }
        if (!on_node) {
            if (!kSilentOld) why = CmdError::CantBuildOnThat;
            return false;
        }
    }
    return true;
}

bool World::worker_build_fits(uint32_t builder, Fixed x, Fixed y, const Unit& proto) {
    CmdError why = CmdError::None;
    if (build_site_fits(builder, x, y, proto, why)) return true;
    if (why != CmdError::None) refuse(units_[builder].player, why);
    return false;
}

bool World::issue_worker_build(uint32_t builder, Fixed x, Fixed y, const Unit& proto,
                               int32_t mineral_cost, int32_t gas_cost, Fixed build_time,
                               Fixed arrive, BuildVerb verb) {
    if (!worker_build_fits(builder, x, y, proto)) return false;
    Player& pp = player(units_[builder].player);
    pp.minerals -= mineral_cost;
    pp.gas -= gas_cost;
    Order o;
    o.type = OrderType::Move;
    o.tx = x;
    o.ty = y;
    if (proto.requires_vespene && !rules_.gas_arrive_old) {
        const Fixed h = site_half_extent(proto);
        const Unit& bu = units_[builder];
        const Fixed ex = bu.x - x, ey = bu.y - y;
        const Fixed len = isqrt(ex * ex + ey * ey);
        if (h.raw() > 0 && len.raw() > 0) {
            const Fixed ux = ex / len, uy = ey / len;
            const Fixed mx = ux.raw() < 0 ? Fixed() - ux : ux, my = uy.raw() < 0 ? Fixed() - uy : uy;
            const Fixed edge = h / (mx > my ? mx : my);
            const Fixed stop = edge + bu.radius - kContactSlack;
            o.tx = x + ux * stop;
            o.ty = y + uy * stop;
            o.lone = true;
        }
    }
    std::vector<Order> before = units_[builder].orders;
    for (const WorkerBuild& wb : production_.worker_builds)
        if (wb.builder == builder && !wb.forgotten) before = wb.before;
    const bool was_internal = in_step_;
    in_step_ = true;
    issue(builder, o, false);
    in_step_ = was_internal;
    production_.worker_builds.push_back(WorkerBuild{builder, x, y, proto, build_time, arrive, verb, mineral_cost, gas_cost, std::move(before), false});
    if (reporting()) {
        Command cmd;
        cmd.kind = CommandKind::WorkerBuild;
        cmd.proto = proto;
        cmd.x = x;
        cmd.y = y;
        cmd.mineral_cost = mineral_cost;
        cmd.gas_cost = gas_cost;
        cmd.build_time = build_time;
        cmd.arrive = arrive;
        cmd.verb = verb;
        report_command(builder, cmd);
    }
    return true;
}

bool World::has_worker_build(uint32_t builder) const {
    return std::any_of(production_.worker_builds.begin(), production_.worker_builds.end(), [builder](const WorkerBuild& wb) { return wb.builder == builder; });
}

void World::forget_orders(uint32_t builder) {
    for (WorkerBuild& wb : production_.worker_builds)
        if (wb.builder == builder) {
            wb.before.clear();
            wb.forgotten = true;
        }
}

bool World::give_back_orders(const WorkerBuild& wb) {
    static const bool kOld = std::getenv("OMC_REFUSED_BUILD_ORDERS_OLD") != nullptr;
    if (kOld || wb.before.empty()) return false;
    Unit& u = units_[wb.builder];
    std::vector<Order> rest = std::move(u.orders);
    if (!rest.empty() && rest.front().type == OrderType::Move && rest.front().tx == wb.x && rest.front().ty == wb.y) rest.erase(rest.begin());
    u.orders = wb.before;
    u.orders.front().phase = 0;
    u.orders.front().phase_left = Fixed();
    u.orders.insert(u.orders.end(), rest.begin(), rest.end());
    return true;
}

void World::step_worker_builds() {
    if (rules_.builder_orphan_cancel)
        for (Unit& w : units_)
            if (w.construct_target != kNoTarget && (w.construct_target >= units_.size() || !units_[w.construct_target].alive))
                w.construct_target = kNoTarget;
    for (size_t i = 0; i < production_.worker_builds.size();) {
        WorkerBuild& wb = production_.worker_builds[i];
        if (wb.builder >= units_.size() || !units_[wb.builder].alive) {
            production_.worker_builds.erase(production_.worker_builds.begin() + i);
            continue;
        }
        const Unit& b = units_[wb.builder];
        const Fixed dx = wb.x - b.x, dy = wb.y - b.y;
        Fixed threshold = wb.arrive;
        if (!wb.proto.requires_vespene && !wb.proto.footprint_offsets.empty()) {
            static const bool kArriveOld = std::getenv("OMC_BUILD_ARRIVE_OLD") != nullptr;
            static constexpr Fixed kFoundBase = Fixed::from_ratio_round(57, 100);
            static constexpr Fixed kFoundSlope = Fixed::from_ratio_round(73, 100);
            const Fixed h = site_half_extent(wb.proto);
            if (!kArriveOld && b.build_range_to_centre && !(b.orders.empty() && h.raw() > 0)) threshold = arrival_near(b);
            else if (kArriveOld && h.raw() > 0) threshold = Fixed::from_double(0.57) + h * Fixed::from_double(0.73);
            else if (h.raw() > 0) threshold = kFoundBase + h * kFoundSlope;
        }
        bool near_site = dx * dx + dy * dy <= threshold * threshold;
        if (wb.proto.requires_vespene && !rules_.gas_arrive_old) {
            const Fixed h = site_half_extent(wb.proto);
            if (h.raw() > 0) {
                Fixed ax = (dx.raw() < 0 ? Fixed() - dx : dx) - h, ay = (dy.raw() < 0 ? Fixed() - dy : dy) - h;
                if (ax.raw() < 0) ax = Fixed();
                if (ay.raw() < 0) ay = Fixed();
                const Fixed reach = b.radius - kContactSlack + Fixed::from_ratio(1, 64);
                near_site = ax * ax + ay * ay <= reach * reach || (b.orders.empty() && near_site);
            }
        }
        if (!near_site) {
            if (rules_.builder_orphan_cancel && b.orders.empty() && b.speed.raw() > 0) {
                Player& rp = player(b.player);
                rp.minerals += wb.mineral_cost;
                rp.gas += wb.gas_cost;
                refuse(b.player, CmdError::CantBuildLocationBlocked);
                give_back_orders(wb);
                production_.worker_builds.erase(production_.worker_builds.begin() + i);
                continue;
            }
            ++i;
            continue;
        }
        if (!wb.proto.requires_vespene && site_blocked(wb.proto, wb.x, wb.y, wb.builder)) {
            Player& rp = player(units_[wb.builder].player);
            rp.minerals += wb.mineral_cost;
            rp.gas += wb.gas_cost;
            refuse(units_[wb.builder].player, CmdError::CantBuildLocationBlocked);
            if (!give_back_orders(wb)) {
                Unit& idle = units_[wb.builder];
                idle.orders.clear();
                if (idle.is_worker) issue(wb.builder, Order{OrderType::Gather, Fixed(), Fixed(), kNoTarget}, false);
            }
            production_.worker_builds.erase(production_.worker_builds.begin() + i);
            continue;
        }
        Unit u = wb.proto;
        u.x = wb.x;
        u.y = wb.y;
        u.speed = Fixed();
        u.power_managed = true;
        const uint32_t id = add_unit(u);
        Fixed start_hp = Fixed::from_raw(u.hp_max.raw() / 10);
        if (start_hp.raw() <= 0) start_hp = Fixed::from_int(1);
        Fixed bt = wb.build_time.raw() > 0 ? wb.build_time : Fixed::from_int(1);
        start_construction(id, bt, start_hp);
        evict_from_site(units_[id], wb.builder);
        if (wb.verb == BuildVerb::Warp) {
            units_[id].needs_builder = false;
            Unit& w = units_[wb.builder];
            w.construct_target = kNoTarget;
            w.orders.clear();
            if (w.speed.raw() > 0) {
                const Fixed out = site_half_extent(units_[id]) + Fixed::from_ratio(1, 4);
                Fixed bx = w.x - wb.x, by = w.y - wb.y;
                const Fixed bl = isqrt(bx * bx + by * by);
                Order back;
                back.type = OrderType::Move;
                if (bl.raw() > 0) {
                    back.tx = wb.x + bx * out / bl;
                    back.ty = wb.y + by * out / bl;
                } else {
                    back.tx = wb.x - out;
                    back.ty = wb.y;
                }
                issue(wb.builder, back, false, false);
            }
        } else if (wb.verb == BuildVerb::Morph) {
            units_[id].needs_builder = false;
            Unit& drone = units_[wb.builder];
            drone.construct_target = kNoTarget;
            drone.orders.clear();
            production_.morph_founder[id] = drone;
            drone.alive = false;
        } else {
            units_[id].needs_builder = true;
            units_[id].builder = wb.builder;
            units_[wb.builder].construct_target = id;
            units_[wb.builder].orders.clear();
        }
        production_.worker_builds.erase(production_.worker_builds.begin() + i);
    }
}

Fixed World::site_half_extent(const Unit& proto) const {
    if (proto.footprint_offsets.empty()) return proto.radius;
    int minx = 0, maxx = 0, miny = 0, maxy = 0;
    for (const std::pair<int16_t, int16_t>& o : proto.footprint_offsets) {
        if (o.first < minx) minx = o.first;
        if (o.first > maxx) maxx = o.first;
        if (o.second < miny) miny = o.second;
        if (o.second > maxy) maxy = o.second;
    }
    const int side = std::max(maxx - minx + 1, maxy - miny + 1);
    return Fixed::from_int(side) / Fixed::from_int(2);
}

bool World::site_blocked(const Unit& proto, Fixed x, Fixed y, uint32_t skip) const {
    if (placement_.configured()) {
        int cx = 0, cy = 0;
        placement_.to_cell(x, y, cx, cy);
        int minx = 0, maxx = 0, miny = 0, maxy = 0;
        for (const std::pair<int16_t, int16_t>& o : proto.footprint_offsets) {
            if (o.first < minx) minx = o.first;
            if (o.first > maxx) maxx = o.first;
            if (o.second < miny) miny = o.second;
            if (o.second > maxy) maxy = o.second;
        }
        const int fx = cx + minx, fy = cy + miny, fw = maxx - minx + 1, fh = maxy - miny + 1;
        if (!can_place_past_hidden(placement_, fx, fy, fw, fh, proto.requires_vespene)) return true;
        return !footprint_clear_of_blockers(*this, placement_, fx, fy, fw, fh, skip, proto.requires_vespene);
    }
    const Fixed h = site_half_extent(proto);
    for (const Unit& u : units_) {
        if (!u.alive || u.id == skip || u.flying || u.speed.raw() != 0) continue;
        if (proto.requires_vespene && u.is_gas && u.resource_left > 0) continue;
        const Fixed reach = h + site_half_extent(u);
        const Fixed dx = u.x > x ? u.x - x : x - u.x, dy = u.y > y ? u.y - y : y - u.y;
        if (dx < reach && dy < reach) return true;
    }
    return false;
}

bool World::site_reserved(const Unit& proto, Fixed x, Fixed y, int32_t pl, uint32_t skip_builder) const {
    const Fixed h = site_half_extent(proto);
    for (const WorkerBuild& wb : production_.worker_builds) {
        if (wb.builder == skip_builder || wb.builder >= units_.size() || units_[wb.builder].player != pl) continue;
        const Fixed reach = h + site_half_extent(wb.proto);
        const Fixed dx = wb.x > x ? wb.x - x : x - wb.x, dy = wb.y > y ? wb.y - y : y - wb.y;
        if (dx < reach && dy < reach) return true;
    }
    return false;
}

void World::evict_from_site(const Unit& structure, uint32_t builder, const std::vector<std::pair<int, int>>* closed) {
    static const double kR[6] = {0.375, 0.5, 0.5625, 0.875, 1.0, 1.375};
    static const double kD[6] = {4.07489, 4.07489, 4.1485, 4.9922, 4.4297, 5.26957};
    static const Fixed kRf[6] = {Fixed::parse("0.375"), Fixed::parse("0.5"), Fixed::parse("0.5625"),
                                 Fixed::parse("0.875"), Fixed::parse("1.0"), Fixed::parse("1.375")};
    static const Fixed kDf[6] = {Fixed::parse("4.07489"), Fixed::parse("4.07489"), Fixed::parse("4.1485"),
                                 Fixed::parse("4.9922"), Fixed::parse("4.4297"), Fixed::parse("5.26957")};
    static const Fixed kFootRise = Fixed::parse("1.405"), kFootRun = Fixed::parse("1.5");
    static const bool evict_double_old = std::getenv("OMC_EVICT_DOUBLE_OLD") != nullptr;
    const Fixed h = site_half_extent(structure);
    const double foot = (h.to_double() - 1.0) * (1.405 / 1.5);
    const Fixed footf = (h - Fixed::from_int(1)) * kFootRise / kFootRun;
    const std::size_t n = units_.size();
    for (std::size_t i = 0; i < n; ++i) {
        Unit& u = units_[i];
        if (!u.alive || u.id == structure.id || u.id == builder || u.flying || u.loaded) continue;
        if (u.speed.raw() == 0) continue;
        const Fixed dx = u.x - structure.x, dy = u.y - structure.y;
        const Fixed ax = dx.raw() < 0 ? Fixed() - dx : dx, ay = dy.raw() < 0 ? Fixed() - dy : dy;
        if (ax >= h || ay >= h || (closed && !DeadFootprints::stands_on(*this, u, *closed))) continue;
        Fixed D;
        if (evict_double_old) {
            const double r = u.radius.to_double();
            double d = kD[5];
            if (r <= kR[0]) d = kD[0];
            else
                for (int k = 0; k + 1 < 6; ++k)
                    if (r <= kR[k + 1]) {
                        d = kD[k] + (kD[k + 1] - kD[k]) * (r - kR[k]) / (kR[k + 1] - kR[k]);
                        break;
                    }
            D = Fixed::from_double(d + foot) + arrival_near(u);
        } else {
            const Fixed r = u.radius;
            Fixed d = kDf[5];
            if (r <= kRf[0]) d = kDf[0];
            else
                for (int k = 0; k + 1 < 6; ++k)
                    if (r <= kRf[k + 1]) {
                        d = kDf[k] + (kDf[k + 1] - kDf[k]) * (r - kRf[k]) / (kRf[k + 1] - kRf[k]);
                        break;
                    }
            D = d + footf + arrival_near(u);
        }
        const Fixed len = isqrt(dx * dx + dy * dy);
        Order mv;
        mv.type = OrderType::Move;
        static const bool kEvictStepped = std::getenv("OMC_EVICT_STEPPED_ARRIVAL") != nullptr;
        mv.exact_arrival = !kEvictStepped;
        mv.evict = true;
        if (len.raw() > 0) {
            mv.tx = structure.x + dx * D / len;
            mv.ty = structure.y + dy * D / len;
        } else {
            mv.tx = structure.x + D;
            mv.ty = structure.y;
        }
        u.orders.insert(u.orders.begin(), mv);
        u.path.clear();
        static const bool kEvictGuardOld = std::getenv("OMC_EVICT_GUARD_OLD") != nullptr;
        if (!kEvictGuardOld) {
            u.guarding = false;
            u.guard_set = false;
        }
    }
}

bool World::assign_builder(uint32_t worker, uint32_t building) {
    if (worker >= units_.size() || building >= units_.size()) return false;
    if (!units_[worker].alive) return false;
    Unit& b = units_[building];
    if (!b.constructing || !b.needs_builder) return false;
    const bool joins = b.builder < units_.size() && units_[b.builder].alive && units_[b.builder].construct_target == building &&
                       worker_research(b).crew > 1;
    if (joins && (units_[worker].construct_target == building || !wants_builder(building))) return false;
    if (!joins && b.builder < units_.size() && units_[b.builder].construct_target == building)
        units_[b.builder].construct_target = kNoTarget;
    Order o;
    o.type = OrderType::Move;
    o.tx = b.x;
    o.ty = b.y;
    issue(worker, o);
    if (!joins) b.builder = worker;
    units_[worker].construct_target = building;
    return true;
}

WorkerResearch World::worker_research(const Unit& u) const {
    static const bool kOld = std::getenv("OMC_WORKER_RESEARCH_OLD") != nullptr;
    return rules_.worker_research && !kOld ? rules_.worker_research(u) : WorkerResearch{};
}

int World::crew_size(uint32_t building) const {
    int n = 0;
    for (const Unit& w : units_)
        if (w.alive && w.construct_target == building) ++n;
    return n;
}

int World::builder_places(uint32_t id) const {
    if (id >= units_.size() || !units_[id].constructing || !units_[id].needs_builder) return 0;
    const int32_t crew = worker_research(units_[id]).crew;
    const int free = crew > 1 && units_[id].alive ? std::max(0, crew - crew_size(id)) : 0;
    return is_halted(id) ? std::max(1, free) : free;
}

bool World::work_on_site(const Unit& u, Unit& b, Fixed dt) {
    if (!within_reach(nav_, b, u, u.radius + b.radius + Fixed::from_int(2))) return false;
    if (!b.orders.empty()) b.orders.clear();
    if (b.fidget_max.raw() <= 0 || u.requires_vespene) {
        const Fixed h = site_half_extent(u);
        Fixed ring = h - b.radius;
        if (ring.raw() < 0) ring = Fixed();
        Fixed sx = u.x, sy = u.y;
        if (h <= Fixed::from_int(1)) sx = u.x + ring;
        else if (h <= Fixed::from_ratio(3, 2)) sy = u.y - ring;
        else { sx = u.x + ring; sy = u.y - ring; }
        const Fixed gx = sx - b.x, gy = sy - b.y;
        const Fixed gd = isqrt(gx * gx + gy * gy);
        const Fixed stride = b.speed * dt;
        if (gd.raw() > 0 && stride.raw() > 0) {
            if (gd <= stride) { b.x = sx; b.y = sy; }
            else { b.x = b.x + gx * stride / gd; b.y = b.y + gy * stride / gd; }
        }
    }
    return true;
}

void World::leave_site(const Unit& u, uint32_t worker) {
    units_[worker].construct_target = kNoTarget;
    const Unit& w = units_[worker];
    if (!w.alive || w.speed.raw() <= 0 || !w.orders.empty()) return;
    const Fixed h = site_half_extent(u);
    const Fixed wx = w.x - u.x, wy = w.y - u.y;
    const Fixed ax = wx.raw() < 0 ? Fixed() - wx : wx, ay = wy.raw() < 0 ? Fixed() - wy : wy;
    if (ax >= h || ay >= h) return;
    const Fixed out = h + Fixed::from_ratio(1, 4) + arrival_near(w);
    Order mv;
    mv.type = OrderType::Move;
    mv.tx = w.x;
    mv.ty = w.y;
    if (ax >= ay) mv.tx = u.x + (wx.raw() < 0 ? Fixed() - out : out);
    else mv.ty = u.y + (wy.raw() < 0 ? Fixed() - out : out);
    issue(worker, mv, false, false);
}

void World::step_construction(Unit& u, Fixed dt) {
    int32_t crew = 1;
    if (u.needs_builder) {
        const WorkerResearch research = worker_research(u);
        crew = research.crew;
        if (u.builder >= units_.size() || !units_[u.builder].alive ||
            units_[u.builder].construct_target != u.id) {
            u.builder = kNoTarget;
            if (crew > 1)
                for (const Unit& w : units_)
                    if (w.alive && w.construct_target == u.id) { u.builder = w.id; break; }
            if (u.builder == kNoTarget) return;
        }
        int32_t working = work_on_site(u, units_[u.builder], dt) ? 1 : 0;
        if (crew > 1)
            for (Unit& w : units_)
                if (working < crew && w.alive && w.construct_target == u.id && w.id != u.builder && work_on_site(u, w, dt)) ++working;
        if (working == 0) return;
        if (working > 1) dt = dt + dt * research.crew_rate * Fixed::from_int(working - 1);
    }
    dt = behavior_scaled(u, &BehaviorExtras::progress_rate, dt);

    if (u.build_time.raw() <= 0) {
        u.build_progress = Fixed::from_int(1);
        u.hp = u.hp_max;
        u.constructing = false;
        arm_spawner_on_completion(u);
        if (crew > 1)
            for (Unit& w : units_)
                if (w.construct_target == u.id) w.construct_target = kNoTarget;
        if (u.builder < units_.size() && units_[u.builder].construct_target == u.id)
            units_[u.builder].construct_target = kNoTarget;
        u.builder = kNoTarget;
        u.needs_builder = false;
        return;
    }
    Fixed dp = dt / u.build_time;
    if (rules_.exact_build_progress) {
        u.build_elapsed = u.build_elapsed + dt;
        const Fixed p = u.build_elapsed >= u.build_time ? Fixed::from_int(1) : u.build_elapsed / u.build_time;
        dp = p - u.build_progress;
    }
    u.build_progress = u.build_progress + dp;
    const Fixed hp_step = (u.hp_max - u.build_hp0) * dp;
    u.hp = u.hp + hp_step;
    u.build_hp_acc = u.build_hp_acc + hp_step;
    if (u.build_sh_grows) {
        const Fixed sh_step = (u.shields_max - u.build_sh0) * dp;
        u.shields = u.shields + sh_step;
        u.build_sh_acc = u.build_sh_acc + sh_step;
        if (u.shields > u.shields_max) u.shields = u.shields_max;
    }
    if (u.build_progress >= Fixed::from_int(1)) {
        u.build_progress = Fixed::from_int(1);
        u.hp = u.hp + (u.hp_max - u.build_hp0 - u.build_hp_acc);
        if (u.hp > u.hp_max) u.hp = u.hp_max;
        if (u.build_sh_grows) {
            u.shields = u.shields + (u.shields_max - u.build_sh0 - u.build_sh_acc);
            if (u.shields > u.shields_max) u.shields = u.shields_max;
        }
        u.build_sh_grows = false;
        u.constructing = false;
        arm_spawner_on_completion(u);
        if (u.builder < units_.size() && units_[u.builder].construct_target == u.id) {
            leave_site(u, u.builder);
        }
        if (crew > 1)
            for (std::size_t i = 0; i < units_.size(); ++i)
                if (units_[i].construct_target == u.id) leave_site(u, uint32_t(i));
        u.builder = kNoTarget;
        u.needs_builder = false;
    } else if (u.hp > u.hp_max) {
        u.hp = u.hp_max;
    }
}

bool World::creep_placement_ok(const Unit& proto, Fixed x, Fixed y) const {
    if (!proto.requires_creep) {
        if (proto.creep_check_offsets.empty()) return true;
        int fx = 0, fy = 0;
        creep_.grid().to_cell(x, y, fx, fy);
        for (const std::pair<int16_t, int16_t>& c : proto.creep_check_offsets)
            if (creep_.grid().is_creep_cell(fx + c.first, fy + c.second)) return false;
        return true;
    }
    if (proto.creep_check_offsets.empty()) return creep_.is_creep(x, y);
    int ox = 0, oy = 0;
    creep_.grid().to_cell(x, y, ox, oy);
    for (const std::pair<int16_t, int16_t>& c : proto.creep_check_offsets)
        if (!creep_.grid().is_creep_cell(ox + c.first, oy + c.second)) return false;
    return true;
}

bool World::resource_halo_ok(const Unit& proto, Fixed x, Fixed y) const {
    if (proto.near_resources_check_offsets.empty()) return true;
    const int ox = x.floor(), oy = y.floor();
    for (const Unit& n : units_) {
        if (!n.alive || n.near_resources_offsets.empty()) continue;
        const int nx = n.x.floor(), ny = n.y.floor();
        for (const std::pair<int16_t, int16_t>& c : proto.near_resources_check_offsets) {
            const int cx = ox + c.first - nx, cy = oy + c.second - ny;
            for (const std::pair<int16_t, int16_t>& h : n.near_resources_offsets)
                if (h.first == cx && h.second == cy) return false;
        }
    }
    return true;
}

void World::attach_addon(uint32_t building, int32_t kind) {
    if (building >= units_.size()) return;
    units_[building].addon = kind;
    units_[building].train_slots =
        addon_has(kind, kAddonReactor) ? std::max<int32_t>(1, units_[building].reactor_slots) : 1;
    if (rules_.addon_body_factory && kind != kAddonNone && units_[building].addon_body == kNoTarget) {
        if (in_step_) production_.pending_addon_bodies.push_back(building);
        else spawn_addon_body(building);
    }
}

void World::spawn_addon_body(uint32_t building) {
    if (building >= units_.size() || !rules_.addon_body_factory) return;
    const Unit host = units_[building];
    if (!host.alive || host.addon == kAddonNone || host.addon_body != kNoTarget) return;
    Unit body;
    if (!rules_.addon_body_factory(host, host.addon, body)) return;
    body.player = host.player;
    addon_slot(host, host.x, host.y, body.x, body.y);
    body.alive = true;
    body.constructing = false;
    body.speed = Fixed();
    body.addon_host = building;
    body.addon_body_kind = host.addon;
    const uint32_t id = add_unit(body);
    units_[building].addon_body = id;
    evict_from_site(units_[id], building);
}

bool World::build_addon(uint32_t building, int32_t kind, Fixed build_time) {
    if (building >= units_.size()) return false;
    Unit& b = units_[building];
    if (!b.alive || b.constructing) return false;
    if (b.land_early) {
        refuse(b.player, CmdError::TechRequirementsNotMet);
        return false;
    }
    if (b.addon != kAddonNone || b.addon_building != 0) return false;
    if (kind < kAddonTechLab || kind > kAddonBoth) return false;
    if (rules_.addon_body_factory) {
        Unit probe;
        if (rules_.addon_body_factory(b, kind, probe)) {
            if (!unit_allowed(b.player, probe.catalog_id)) {
                refuse(b.player, CmdError::TechRequirementsNotMet);
                return false;
            }
            Fixed ax, ay;
            addon_slot(b, b.x, b.y, ax, ay);
            if (site_blocked(probe, ax, ay, building)) {
                refuse(b.player, CmdError::CantBuildLocationBlocked);
                return false;
            }
        }
    }
    if (reporting()) {
        Command cmd;
        cmd.kind = CommandKind::Addon;
        cmd.addon_kind = kind;
        cmd.build_time = build_time;
        report_command(building, cmd);
    }
    if (build_time.raw() <= 0) { attach_addon(building, kind); return true; }
    b.addon_building = kind;
    b.addon_build_left = build_time;
    static const bool kEarlyOld = std::getenv("OMC_ADDON_BODY_EARLY_OLD") != nullptr;
    if (!kEarlyOld) spawn_addon_site(building, kind, build_time);
    return true;
}

void World::spawn_addon_site(uint32_t building, int32_t kind, Fixed build_time) {
    if (building >= units_.size() || !rules_.addon_body_factory) return;
    const Unit host = units_[building];
    if (!host.alive || host.addon_body != kNoTarget) return;
    Unit body;
    if (!rules_.addon_body_factory(host, kind, body)) return;
    body.player = host.player;
    addon_slot(host, host.x, host.y, body.x, body.y);
    body.alive = true;
    body.speed = Fixed();
    body.addon_host = building;
    body.addon_body_kind = kind;
    Fixed start_hp = Fixed::from_raw(body.hp_max.raw() / 10);
    if (start_hp.raw() <= 0) start_hp = Fixed::from_int(1);
    body.constructing = true;
    body.build_time = build_time;
    body.build_progress = Fixed();
    body.build_elapsed = Fixed();
    body.build_hp0 = start_hp;
    body.hp = start_hp;
    const uint32_t id = add_unit(body);
    units_[building].addon_body = id;
    evict_from_site(units_[id], building);
}

uint32_t World::found_charged_build(uint32_t caster, const Unit& proto, Fixed x, Fixed y, Fixed build_time) {
    if (caster >= units_.size()) return kNoTarget;
    const bool uncharged = units_[caster].build_charges < 0;
    if (!uncharged && !build_charge_ready(caster)) return kNoTarget;
    const Unit& c = units_[caster];
    const Fixed dx = x - c.x, dy = y - c.y, reach = c.radius + c.build_range;
    if ((!uncharged || c.build_range.raw() > 0) && dx * dx + dy * dy > reach * reach) return kNoTarget;
    const int32_t owner = c.player;
    if (!uncharged) spend_build_charge(caster);
    Unit u = proto;
    u.player = owner;
    u.x = x;
    u.y = y;
    u.speed = Fixed();
    const uint32_t id = add_unit(u);
    Fixed start_hp = Fixed::from_raw(u.hp_max.raw() / 10);
    if (start_hp.raw() <= 0) start_hp = Fixed::from_int(1);
    start_construction(id, build_time.raw() > 0 ? build_time : Fixed::from_int(1), start_hp);
    return id;
}

void World::start_construction(uint32_t id, Fixed build_time, Fixed start_hp) {
    if (id >= units_.size() || build_time.raw() <= 0) return;
    Unit& u = units_[id];
    u.constructing = true;
    u.build_time = build_time;
    u.build_progress = Fixed();
    u.build_elapsed = Fixed();
    u.build_hp0 = start_hp;
    u.hp = start_hp;
    u.build_hp_acc = Fixed();
    u.build_sh_acc = Fixed();
    if (u.shields_max.raw() > 0 && u.hp_max.raw() > 0) {
        u.build_sh0 = Fixed::from_raw(int32_t(int64_t(u.shields_max.raw()) * start_hp.raw() / u.hp_max.raw()));
        u.shields = u.build_sh0;
        u.build_sh_grows = true;
    }
    register_footprint_block(id);
}

bool World::lift_off(uint32_t id, Fixed lock, Fixed rise_delay, Fixed rise) {
    if (id >= units_.size()) return false;
    Unit& u = units_[id];
    if (!u.alive || u.flying) return false;
    if (u.land_early) {
        refuse(u.player, CmdError::TechRequirementsNotMet);
        return false;
    }
    u.flying = true;
    u.lift_lock = lock;
    u.lift_rise_delay = rise_delay;
    u.lift_rise = rise;
    u.lift_t = Fixed();
    u.orders.clear();
    if (u.addon_body != kNoTarget) {
        if (u.addon_body < units_.size()) units_[u.addon_body].addon_host = kNoTarget;
        u.addon_body = kNoTarget;
        u.addon = kAddonNone;
        u.train_slots = 1;
    }
    return true;
}

uint32_t World::free_addon_at_slot(uint32_t id, Fixed x, Fixed y) const {
    if (!rules_.addon_body_factory || id >= units_.size() || units_[id].addon_body != kNoTarget) return kNoTarget;
    Fixed ax, ay;
    addon_slot(units_[id], x, y, ax, ay);
    const Fixed tol = Fixed::from_ratio(1, 4);
    for (const Unit& o : units_) {
        if (!o.alive || o.addon_body_kind == 0 || o.addon_host != kNoTarget || o.player != units_[id].player) continue;
        if (o.x < ax - tol || o.x > ax + tol || o.y < ay - tol || o.y > ay + tol) continue;
        Unit probe;
        if (!rules_.addon_body_factory(units_[id], o.addon_body_kind, probe)) continue;
        return o.id;
    }
    return kNoTarget;
}

bool World::can_land(uint32_t id, Fixed x, Fixed y) const {
    if (id >= units_.size()) return false;
    const Unit& u = units_[id];
    if (!u.alive || !u.flying) return false;
    if (!creep_placement_ok(u, x, y)) return false;
    return !site_blocked(u, x, y, id);
}

bool World::order_land(uint32_t id, Fixed x, Fixed y) {
    if (!can_land(id, x, y)) return false;
    if (units_[id].lift_lock.raw() > 0) return wait_to_land(id, x, y);
    issue(id, Order{OrderType::Move, x, y});
    Unit& u = units_[id];
    u.land_pending = true;
    u.land_x = x;
    u.land_y = y;
    u.land_timer = Fixed::from_int(-1);
    if (u.land_addon != 0) {
        player(u.player).minerals += u.land_addon_minerals;
        player(u.player).gas += u.land_addon_gas;
    }
    u.land_addon = 0;
    return true;
}

bool World::addon_slot_clear(uint32_t id, Fixed x, Fixed y, int32_t kind) const {
    if (id >= units_.size() || !rules_.addon_body_factory) return true;
    Unit probe;
    if (!rules_.addon_body_factory(units_[id], kind, probe)) return true;
    Fixed ax, ay;
    addon_slot(units_[id], x, y, ax, ay);
    return !site_blocked(probe, ax, ay, id);
}

bool World::order_land_addon(uint32_t id, Fixed x, Fixed y, int32_t kind, Fixed build_time, int32_t minerals,
                      int32_t gas) {
    if (kind < kAddonTechLab || kind > kAddonBoth) return false;
    if (!addon_slot_clear(id, x, y, kind)) return false;
    if (id >= units_.size()) return false;
    Player& pl = player(units_[id].player);
    if (pl.minerals < minerals || pl.gas < gas) return false;
    if (!order_land(id, x, y)) return false;
    pl.minerals -= minerals;
    pl.gas -= gas;
    Unit& u = units_[id];
    u.land_addon = kind;
    u.land_addon_time = build_time;
    u.land_addon_minerals = minerals;
    u.land_addon_gas = gas;
    return true;
}

bool World::relocate_for_addon(uint32_t id, int32_t kind, Fixed build_time, int32_t minerals, int32_t gas, Fixed lock,
                        Fixed rise_delay, Fixed rise, Fixed tx, Fixed ty) {
    if (id >= units_.size() || kind == kAddonNone) return false;
    Unit& h = units_[id];
    if (!h.alive || h.flying || h.constructing || h.addon != kAddonNone || h.addon_building != 0) return false;
    Player& pl = player(h.player);
    if (pl.minerals < minerals || pl.gas < gas) return false;
    if (tx.raw() < 0 || ty.raw() < 0 || (tx == h.x && ty == h.y)) return false;
    if (!creep_placement_ok(h, tx, ty) || site_blocked(h, tx, ty, id) || !addon_slot_clear(id, tx, ty, kind)) return false;
    const Fixed bx = tx, by = ty;
    if (!lift_off(id, lock, rise_delay, rise)) return false;
    pl.minerals -= minerals;
    pl.gas -= gas;
    Unit& u = units_[id];
    u.relocate_addon = kind;
    u.relocate_x = bx;
    u.relocate_y = by;
    u.relocate_time = build_time;
    u.relocate_minerals = minerals;
    u.relocate_gas = gas;
    return true;
}

void World::step_relocate_addon(Unit& u) {
    if (u.relocate_addon == 0 || !u.alive || !u.flying || u.lift_lock.raw() > 0) return;
    const int32_t kind = u.relocate_addon;
    u.relocate_addon = 0;
    Player& pl = player(u.player);
    pl.minerals += u.relocate_minerals;
    pl.gas += u.relocate_gas;
    order_land_addon(u.id, u.relocate_x, u.relocate_y, kind, u.relocate_time, u.relocate_minerals, u.relocate_gas);
}

bool World::land(uint32_t id, Fixed x, Fixed y, bool finish) {
    if (!can_land(id, x, y)) return false;
    Unit& u = units_[id];
    u.x = x;
    u.y = y;
    grid_touch(u);
    u.flying = false;
    register_footprint_block(id);
    evict_from_site(units_[id], kNoTarget);
    if (finish) finish_land(id);
    return true;
}

void World::finish_land(uint32_t id) {
    if (events_.track_landings) events_.landed.push_back(id);
    take_free_addon(id);
}

bool World::take_free_addon(uint32_t id) {
    const uint32_t take = free_addon_at_slot(id, units_[id].x, units_[id].y);
    if (take == kNoTarget) return false;
    Unit body;
    const int32_t kind = units_[take].addon_body_kind;
    if (!rules_.addon_body_factory(units_[id], kind, body)) return false;
    if (!body.catalog_id.empty()) units_[take].catalog_id = body.catalog_id;
    units_[take].addon_host = id;
    units_[id].addon_body = take;
    attach_addon(id, kind);
    return true;
}

void RuleAccess::keep_addon_link(World& w, Unit& u, std::uint32_t host, std::int32_t kind) {
    if (kind == World::kAddonNone || addon_forms_old() || !w.rules_.addon_kind_of) return;
    u.addon_body_kind = w.rules_.addon_kind_of(u.catalog_id);
    if (host >= w.units_.size() || w.units_[host].addon_body != u.id) return;
    u.addon_host = host;
    w.attach_addon(host, u.addon_body_kind);
}

void RuleAccess::keep_own_addon(World& w, std::uint32_t id, std::uint32_t body) {
    static const bool kOld = std::getenv("OMC_ADDON_HOST_FORM_OLD") != nullptr;
    if (kOld || body >= w.units_.size() || !w.units_[body].alive || w.units_[body].constructing || w.units_[body].addon_host != id) return;
    w.units_[body].addon_host = kNoTarget;
    if (!w.units_[id].flying) w.take_free_addon(id);
}

void World::adopt_placed_addons(const std::function<int32_t(const std::string&)>& kind_of) {
    rules_.addon_kind_of = kind_of;
    bool any = false;
    for (Unit& u : units_) {
        if (!u.alive || u.constructing || (u.attributes & kAttrStructure) == 0 || u.addon_body_kind != kAddonNone) continue;
        u.addon_body_kind = kind_of(u.catalog_id);
        any = any || u.addon_body_kind != kAddonNone;
    }
    if (!any) return;
    for (uint32_t id = 0; id < units_.size(); ++id) {
        const Unit& u = units_[id];
        if (!u.alive || u.constructing || u.flying || u.addon_body_kind != kAddonNone || (u.attributes & kAttrStructure) == 0) continue;
        if (u.addon_dx.raw() == 0 && u.addon_dy.raw() == 0) continue;
        take_free_addon(id);
    }
}

bool World::lower(uint32_t id) {
    if (id >= units_.size()) return false;
    Unit& u = units_[id];
    if (!u.alive || u.lowered) return false;
    u.lowered = true;
    for (Destructible& d : map_.destructibles) {
        if (d.id != id || d.cleared) continue;
        for (const auto& c : d.cells) release_nav_cell(c.first, c.second);
        d.cleared = true;
    }
    return true;
}

bool World::raise(uint32_t id) {
    if (id >= units_.size()) return false;
    Unit& u = units_[id];
    if (!u.alive || !u.lowered) return false;
    if (!rules_.raise_evicts)
        for (const Unit& o : units_) {
            if (!o.alive || o.id == id || o.flying) continue;
            const Fixed dx = o.x - u.x, dy = o.y - u.y;
            const Fixed rr = u.radius + o.radius;
            if (dx * dx + dy * dy < rr * rr) return false;
        }
    u.lowered = false;
    register_footprint_block(id);
    if (rules_.raise_evicts) evict_from_site(units_[id], kNoTarget);
    return true;
}

bool World::begin_salvage(uint32_t structure, Fixed delay, int32_t refund_minerals, int32_t refund_gas) {
    if (structure >= units_.size()) return false;
    Unit& u = units_[structure];
    if (!u.alive || u.player < 0 || u.salvage_timer.raw() > 0) return false;
    if (refund_minerals < 0) refund_minerals = 0;
    if (refund_gas < 0) refund_gas = 0;
    if (delay.raw() <= 0) {
        Player& p = player(u.player);
        p.minerals += refund_minerals;
        p.gas += refund_gas;
        u.alive = false;
        return true;
    }
    u.salvage_timer = delay;
    u.salvage_total = delay;
    u.salvage_minerals = refund_minerals;
    u.salvage_gas = refund_gas;
    return true;
}

bool World::set_creep_generation(uint32_t id, bool engage) {
    if (id >= units_.size()) return false;
    Unit& u = units_[id];
    if (!u.has_toggle_creep) return false;
    if (engage == u.creep_gen_on) return u.creep_gen_on;
    if (engage) {
        u.toggle_creep_wait = u.toggle_creep_delay;
    } else if (u.creep_source_idx >= 0) {
        creep_.kill_source(u.creep_source_idx);
        u.creep_source_idx = -1;
    }
    u.creep_gen_on = engage;
    return u.creep_gen_on;
}

}
