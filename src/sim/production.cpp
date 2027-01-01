#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/sim/addon_forms.hpp"
#include "omc/sim/behavior_senses.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/set_down.hpp"
#include "omc/sim/weapon.hpp"

namespace omc::sim {

static void make_room(Unit& u) {
    static const bool on = std::getenv("OMC_TRAIN_SPREAD") != nullptr;
    if (!on || u.flying || u.loaded || u.speed.raw() <= 0) return;
    u.arrived = true;
    u.arrive_x = u.x;
    u.arrive_y = u.y;
}

bool World::queue_train(uint32_t producer, const Unit& proto, int32_t mineral_cost,
                        int32_t gas_cost, Fixed build_time, int32_t count) {
    if (producer >= units_.size()) return false;
    if (units_[producer].constructing || units_[producer].addon_building != 0) return false;
    if (production_disabled(units_[producer])) return false;
    if (units_[producer].land_early) {
        refuse(units_[producer].player, CmdError::TechRequirementsNotMet);
        return false;
    }
    static const bool tech_kept = std::getenv("OMC_CAMPAIGN_TECH_OLD") != nullptr;
    const bool any_tech = !tech_kept && supply_ceiling(units_[producer].player).raw() < 0;
    if (!any_tech && !tech_requirements_met(units_[producer].player, proto.catalog_id)) return false;
    if (!unit_allowed(units_[producer].player, proto.catalog_id)) {
        refuse(units_[producer].player, CmdError::TechRequirementsNotMet);
        return false;
    }
    if (!any_tech && rules_.train_gate && !rules_.train_gate(producer, proto.catalog_id, false)) return false;
    if (!rules_.techlab_gated.empty() && rules_.techlab_gated.count(proto.catalog_id) &&
        !addon_has(units_[producer].addon, kAddonTechLab))
        return false;
    const bool larva_morph = (units_[producer].train_morphs_self || units_[producer].spawner_proto >= 0) &&
                             proto.speed.raw() > 0 && !proto.hall_trained;
    if (const int32_t depth = queue_depth(producer); depth > 0 && !larva_morph)
        if (queue_count(producer) >= depth) return false;
    const TrainRow row = train_row(producer, proto.catalog_id, true);
    const int32_t row_player = units_[producer].player;
    const int32_t row_count = count > 1 ? count : 1;
    const int32_t minerals_due = std::max(0, mineral_cost * row_count + row.minerals);
    const int32_t gas_due = std::max(0, gas_cost * row_count + row.gas);
    if (!train_row_ready(row_player, row)) {
        refuse(row_player, CmdError::Cooldown);
        return false;
    }
    if (row.minerals != 0 && player(row_player).minerals < minerals_due) {
        refuse(row_player, CmdError::NotEnoughMinerals);
        return false;
    }
    if (row.gas != 0 && player(row_player).gas < gas_due) {
        refuse(row_player, CmdError::NotEnoughVespene);
        return false;
    }
    if (rules_.train_affordability) {
        const int32_t pl_gate = units_[producer].player;
        const Player& pg = player(pl_gate);
        const int32_t n_gate = count > 1 ? count : 1;
        if (pg.minerals < minerals_due) { refuse(pl_gate, CmdError::NotEnoughMinerals); return false; }
        if (pg.gas < gas_due) { refuse(pl_gate, CmdError::NotEnoughVespene); return false; }
        if (!supply_room(pl_gate, proto.supply_uses, n_gate)) {
            refuse(pl_gate, CmdError::NotEnoughFood);
            return false;
        }
    }
    uint32_t consumed_larva = kNoTarget;
    uint32_t egg_id = kNoTarget;
    uint32_t larva_hall = kNoTarget;
    const bool self_morph = units_[producer].train_morphs_self;
    if (larva_morph) {
        uint32_t larva = kNoTarget;
        if (self_morph) {
            larva = producer;
        } else {
            for (uint32_t i = 0; i < units_.size(); ++i)
                if (units_[i].alive && units_[i].spawn_parent == producer) { larva = i; break; }
        }
        if (larva == kNoTarget) return false;
        larva_hall = units_[larva].spawn_parent;
        if (rules_.larva_egg_morph && egg_proto_ >= 0) {
            const Fixed lx = units_[larva].x, ly = units_[larva].y;
            Unit egg = spawn_protos_[egg_proto_];
            egg.id = units_[larva].id;
            egg.player = units_[larva].player;
            egg.x = lx;
            egg.y = ly;
            egg.spawn_parent = kNoTarget;
            units_[larva] = egg;
            grid_touch(units_[larva]);
            egg_id = larva;
        } else {
            units_[larva].alive = false;
            consumed_larva = larva;
        }
    }
    int32_t pl = units_[producer].player;
    Player& pp = player(pl);
    const int32_t n = row_count;
    pp.minerals -= minerals_due;
    pp.gas -= gas_due;
    spend_train_row(pl, row);
    Unit u = proto;
    u.player = pl;
    Pending pd{producer, u, build_time, build_time};
    pd.count = n;
    pd.mineral_cost = minerals_due;
    pd.gas_cost = gas_due;
    pd.effect = row.effect;
    pd.at_rally = row.at_rally;
    if (row.charge_max > 0) {
        pd.charge = row.charge;
        pd.charge_use = row.charge_use;
    }
    pd.consumed_larva = consumed_larva;
    pd.rally_from = larva_hall;
    if (egg_id != kNoTarget) {
        pd.egg = egg_id;
        pd.has_pos = true;
        pd.px = units_[egg_id].x;
        pd.py = units_[egg_id].y;
    }
    if (stat_sink_) stat_sink_->on_train(StatSink::Step::Start, pd.egg != kNoTarget ? pd.egg : pd.producer, pd.proto, pd.count);
    production_.pending.push_back(std::move(pd));
    if (reporting()) {
        Command cmd;
        cmd.kind = CommandKind::Train;
        cmd.proto = proto;
        cmd.mineral_cost = mineral_cost;
        cmd.gas_cost = gas_cost;
        cmd.build_time = build_time;
        cmd.count = count;
        report_command(producer, cmd);
    }
    return true;
}

int32_t World::train_row_charges(int32_t player, const TrainRow& row) const {
    if (row.charge_max <= 0) return -1;
    return charge_pool_count(player, row.charge, row.charge_start, row.charge_max, row.charge_start_ticks, row.charge_ticks);
}

Fixed World::train_row_cooldown(int32_t player, const TrainRow& row) const {
    if (row.cooldown.empty()) return Fixed();
    const ChargePool* p = find_charge_pool(player, row.cooldown);
    const int ready = p ? p->next_tick : charge_link_birth(row.cooldown) + row.cooldown_start_ticks;
    const int whole = p ? p->use_ticks : row.cooldown_start_ticks;
    if (ready <= tick_ || whole <= 0) return Fixed();
    const Fixed left = Fixed::from_ratio(ready - tick_, whole);
    return left > Fixed::from_int(1) ? Fixed::from_int(1) : left;
}

bool World::train_row_ready(int32_t player, const TrainRow& row) const {
    if (train_row_cooldown(player, row).raw() > 0) return false;
    return row.charge_max <= 0 || train_row_charges(player, row) >= row.charge_use;
}

void World::spend_train_row(int32_t player, const TrainRow& row) {
    if (row.charge_max > 0)
        charge_pool_take(player, row.charge, row.charge_start, row.charge_max, row.charge_start_ticks, row.charge_ticks,
                         row.charge_use);
    if (row.cooldown.empty() || row.cooldown_ticks <= 0) return;
    ChargePool* p = &open_charge_pool(player, row.cooldown, 0, 1, 0, 0);
    p->cooldown = true;
    p->count = 0;
    p->use_ticks = row.cooldown_ticks;
    p->next_tick = tick_ + row.cooldown_ticks;
}

void World::run_train_effect(EffectRef effect, uint32_t producer, const std::vector<uint32_t>& delivered) {
    for (const uint32_t id : delivered) {
        EffectContext ctx;
        ctx.source = producer < units_.size() ? producer : id;
        ctx.target = id;
        ctx.origin = units_[id].player;
        ctx.sx = units_[ctx.source].x;
        ctx.sy = units_[ctx.source].y;
        ctx.tx = units_[id].x;
        ctx.ty = units_[id].y;
        execute_effect(effect, ctx);
    }
}

bool World::cancel_train(uint32_t producer) {
    return cancel_train_slot(producer, queued_count(producer) - 1);
}

bool World::cancel_train_slot(uint32_t producer, int slot) {
    if (slot < 0) return false;
    if (hangar_cancel_slot(producer, slot)) return true;
    int idx = -1, seen = 0;
    for (std::size_t i = 0; i < production_.pending.size(); ++i)
        if (production_.pending[i].producer == producer && seen++ == slot) { idx = int(i); break; }
    if (idx < 0) return false;
    return cancel_pending_at(std::size_t(idx));
}

bool World::cancel_egg(uint32_t egg) {
    if (egg == kNoTarget) return false;
    for (std::size_t i = 0; i < production_.pending.size(); ++i)
        if (production_.pending[i].egg == egg) return cancel_pending_at(i);
    return false;
}

bool World::cancel_pending_at(std::size_t idx) {
    if (idx >= production_.pending.size()) return false;
    const Pending& pd = production_.pending[idx];
    Player& pp = player(pd.proto.player);
    pp.minerals += pd.mineral_cost;
    pp.gas += pd.gas_cost;
    if (ChargePool* p = pd.charge.empty() ? nullptr : find_charge_pool_mut(pd.proto.player, pd.charge)) {
        advance_charge_pool(*p, tick_);
        p->count = std::min(p->count + pd.charge_use, p->max);
        if (p->count >= p->max) p->next_tick = -1;
    }
    if (pd.egg != kNoTarget) {
        if (pd.egg < units_.size()) units_[pd.egg].alive = false;
    } else if (pd.consumed_larva < units_.size() && !units_[pd.consumed_larva].alive) {
        units_[pd.consumed_larva].alive = true;
        const auto at = std::lower_bound(scan_ids_.begin(), scan_ids_.end(), uint32_t(pd.consumed_larva));
        if (at == scan_ids_.end() || *at != pd.consumed_larva) scan_ids_.insert(at, uint32_t(pd.consumed_larva));
        grid_add(units_[pd.consumed_larva]);
    }
    if (train_sink_) train_sink_->on_train_cancel(tick_, pd.producer, pd.egg, pd.proto.catalog_id);
    if (stat_sink_) stat_sink_->on_train(StatSink::Step::Cancel, pd.egg != kNoTarget ? pd.egg : pd.producer, pd.proto, pd.count);
    production_.pending.erase(production_.pending.begin() + std::ptrdiff_t(idx));
    return true;
}

void World::train_exit_point(const Unit& pr, Fixed unit_radius, Fixed& ox, Fixed& oy) const {
    const Fixed h = site_half_extent(pr);
    Fixed dx, dy = Fixed() - Fixed::from_int(1);
    if (pr.has_rally) {
        const Fixed rx = pr.rally_x - pr.x, ry = pr.rally_y - pr.y;
        const Fixed len = isqrt(rx * rx + ry * ry);
        if (len.raw() > 0) {
            dx = rx / len;
            dy = ry / len;
        }
    }
    const Fixed ax = dx.raw() < 0 ? Fixed() - dx : dx, ay = dy.raw() < 0 ? Fixed() - dy : dy;
    const Fixed m = ax > ay ? ax : ay;
    Fixed d = m.raw() > 0 ? (h + unit_radius) / m : h + unit_radius;
    Fixed cut = h / Fixed::from_int(2) - Fixed::from_ratio(1, 2);
    if (cut.raw() < 0) cut = Fixed();
    const Fixed span = ax + ay;
    if (span.raw() > 0) {
        const Fixed cap = (h - cut) * Fixed::from_int(2) / span + unit_radius;
        if (cap < d) d = cap;
    }
    static const bool kExitRay = std::getenv("OMC_EXIT_RAY") != nullptr;
    if (!kExitRay) {
        const Fixed s = (h - cut) * Fixed::from_int(2);
        const Fixed rt2 = unit_radius * Fixed::from_ratio(5793, 4096);
        const Fixed f = h + unit_radius;
        const Fixed y0 = s + rt2 - f;
        if (y0.raw() > 0 && y0 < f) {
            const Fixed n = Fixed() - f, m = Fixed() - y0;
            const Fixed vx[8] = {f, f, y0, m, n, n, m, y0};
            const Fixed vy[8] = {m, y0, f, f, y0, m, n, n};
            Fixed best_x = dx * d, best_y = dy * d, best_cos = Fixed::from_int(-2);
            for (int e = 0; e < 8; ++e) {
                const int e2 = (e + 1) % 8;
                for (int k = 0; k < 8; ++k) {
                    const Fixed cx = vx[e] + (vx[e2] - vx[e]) * Fixed::from_int(k) / Fixed::from_int(8);
                    const Fixed cy = vy[e] + (vy[e2] - vy[e]) * Fixed::from_int(k) / Fixed::from_int(8);
                    const Fixed len = isqrt(cx * cx + cy * cy);
                    if (len.raw() <= 0) continue;
                    const Fixed c = (cx * dx + cy * dy) / len;
                    if (c > best_cos) {
                        best_cos = c;
                        best_x = cx;
                        best_y = cy;
                    }
                }
            }
            ox = pr.x + best_x;
            oy = pr.y + best_y;
            return;
        }
    }
    ox = pr.x + dx * d;
    oy = pr.y + dy * d;
}

bool World::body_overlaps_blocked(Fixed cx, Fixed cy, Fixed r) const {
    if (!nav_.configured() || !nav_.has_blocked()) return false;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    nav_.to_cell(cx - r, cy - r, x0, y0);
    nav_.to_cell(cx + r, cy + r, x1, y1);
    const Fixed half = nav_.cell_size() / Fixed::from_int(2);
    for (int gy = y0; gy <= y1; ++gy)
        for (int gx = x0; gx <= x1; ++gx) {
            if (!nav_.in_bounds(gx, gy)) return true;
            if (!nav_.is_blocked_cell(gx, gy)) continue;
            Fixed mx, my;
            nav_.cell_center(gx, gy, mx, my);
            const Fixed nx = cx < mx - half ? mx - half : (cx > mx + half ? mx + half : cx);
            const Fixed ny = cy < my - half ? my - half : (cy > my + half ? my + half : cy);
            const Fixed dx = nx - cx, dy = ny - cy;
            if (dx * dx + dy * dy < r * r) return true;
        }
    return false;
}

bool World::ground_nospawn_at(Fixed x, Fixed y) const {
    int cx = 0, cy = 0;
    nav_.to_cell(x, y, cx, cy);
    for (const Unit& s : units_) {
        if (!s.alive || s.flying || s.nospawn_offsets.empty()) continue;
        int ox = 0, oy = 0;
        nav_.to_cell(s.x, s.y, ox, oy);
        for (const std::pair<int16_t, int16_t>& o : s.nospawn_offsets)
            if (ox + o.first == cx && oy + o.second == cy) return true;
    }
    return false;
}

bool World::nearest_open_spot(Fixed& x, Fixed& y, Fixed r, bool avoid_nospawn) const {
    if (!nav_.configured() || !nav_.has_blocked()) return true;
    if (!body_overlaps_blocked(x, y, r) && !(avoid_nospawn && ground_nospawn_at(x, y))) return true;
    int ocx = 0, ocy = 0;
    nav_.to_cell(x, y, ocx, ocy);
    constexpr int kRing = 12;
    bool found = false;
    Fixed bx, by, bd;
    for (int ring = 0; ring <= kRing; ++ring) {
        for (int dy = -ring; dy <= ring; ++dy)
            for (int dx = -ring; dx <= ring; ++dx) {
                if (dx > -ring && dx < ring && dy > -ring && dy < ring) continue;
                const int cx = ocx + dx, cy = ocy + dy;
                if (!nav_.in_bounds(cx, cy) || nav_.is_blocked_cell(cx, cy)) continue;
                Fixed px, py;
                nav_.cell_center(cx, cy, px, py);
                if (body_overlaps_blocked(px, py, r)) continue;
                if (avoid_nospawn && ground_nospawn_at(px, py)) continue;
                const Fixed ex = px - x, ey = py - y, d = ex * ex + ey * ey;
                if (!found || d < bd) {
                    found = true;
                    bx = px;
                    by = py;
                    bd = d;
                }
            }
        if (found && ring > 0) {
            const Fixed reach = nav_.cell_size() * Fixed::from_int(ring - 1);
            if (bd <= reach * reach) break;
        }
    }
    if (!found) return false;
    x = bx;
    y = by;
    return true;
}

bool World::queue_train_at(uint32_t producer, const Unit& proto, int32_t mineral_cost,
                           int32_t gas_cost, Fixed build_time, Fixed x, Fixed y, int32_t count) {
    if (producer >= units_.size() || units_[producer].constructing) return false;
    if (units_[producer].land_early) {
        refuse(units_[producer].player, CmdError::TechRequirementsNotMet);
        return false;
    }
    if (!tech_requirements_met(units_[producer].player, proto.catalog_id)) return false;
    if (!unit_allowed(units_[producer].player, proto.catalog_id)) {
        refuse(units_[producer].player, CmdError::TechRequirementsNotMet);
        return false;
    }
    if (rules_.train_gate && !rules_.train_gate(producer, proto.catalog_id, true)) return false;
    if (const int32_t depth = queue_depth(producer); depth > 0)
        if (queue_count(producer) >= depth) return false;
    int32_t pl = units_[producer].player;
    Player& pp = player(pl);
    const int32_t n = count > 1 ? count : 1;
    pp.minerals -= mineral_cost * n;
    pp.gas -= gas_cost * n;
    Unit u = proto;
    u.player = pl;
    Pending pd{producer, u, build_time, build_time};
    pd.has_pos = true;
    pd.px = x;
    pd.py = y;
    pd.count = n;
    pd.mineral_cost = mineral_cost * n;
    pd.gas_cost = gas_cost * n;
    if (stat_sink_) stat_sink_->on_train(StatSink::Step::Start, pd.egg != kNoTarget ? pd.egg : pd.producer, pd.proto, pd.count);
    production_.pending.push_back(std::move(pd));
    if (reporting()) {
        Command cmd;
        cmd.kind = CommandKind::TrainAt;
        cmd.proto = proto;
        cmd.mineral_cost = mineral_cost;
        cmd.gas_cost = gas_cost;
        cmd.build_time = build_time;
        cmd.x = x;
        cmd.y = y;
        cmd.count = count;
        report_command(producer, cmd);
    }
    return true;
}

void World::step_production(Fixed dt) {
    production_.prod_rank.resize(production_.pending.size());
    production_.prod_done.assign(units_.size(), 0);
    for (size_t k = 0; k < production_.pending.size(); ++k) {
        const uint32_t pk = production_.pending[k].producer;
        production_.prod_rank[k] = pk < production_.prod_done.size() ? production_.prod_done[pk]++ : 0;
    }
    production_.prod_done.assign(units_.size(), 0);
    auto report = [&](const Pending& pd, StatSink::Step step) {
        if (stat_sink_) stat_sink_->on_train(step, pd.egg != kNoTarget ? pd.egg : pd.producer, pd.proto, pd.count);
    };
    auto drop = [&](size_t at) {
        const uint32_t pk = production_.pending[at].producer;
        if (pk < production_.prod_done.size()) ++production_.prod_done[pk];
        production_.pending.erase(production_.pending.begin() + at);
        production_.prod_rank.erase(production_.prod_rank.begin() + at);
    };
    for (size_t i = 0; i < production_.pending.size();) {
        Pending& pd = production_.pending[i];
        if (pd.egg != kNoTarget && (pd.egg >= units_.size() || !units_[pd.egg].alive)) {
            report(pd, StatSink::Step::Cancel);
            drop(i);
            continue;
        }
        if (rules_.research_dies_with_host && pd.egg == kNoTarget &&
            (pd.producer >= units_.size() || !units_[pd.producer].alive)) {
            if (pd.producer < units_.size()) {
                Player& pl = player(units_[pd.producer].player);
                pl.minerals += pd.mineral_cost;
                pl.gas += pd.gas_cost;
            }
            report(pd, StatSink::Step::Cancel);
            drop(i);
            continue;
        }
        if (pd.producer < units_.size()) {
            const Unit& pr = units_[pd.producer];
            if (pr.needs_power && pr.power_managed && !pr.powered) { ++i; continue; }
            if (production_disabled(pr)) { ++i; continue; }
        }
        if (pd.producer < units_.size() && pd.egg == kNoTarget) {
            int32_t slots = units_[pd.producer].train_slots;
            if (slots > 0) {
                slots += RuleAccess::queue_bonus(*this, units_[pd.producer], &BehaviorInstance::queue_count);
                const int ahead = production_.prod_rank[i] - (pd.producer < production_.prod_done.size() ? production_.prod_done[pd.producer] : 0);
                if (ahead >= slots) { ++i; continue; }
            }
        }
        Fixed adv = dt;
        if (pd.producer < units_.size() && units_[pd.producer].chrono_timer.raw() > 0)
            adv = adv * units_[pd.producer].chrono_mult;
        else if (pd.producer < units_.size())
            adv = behavior_scaled(units_[pd.producer], &BehaviorExtras::queue_rate, adv);
        pd.timer = pd.timer - adv;
        if (pd.timer.raw() <= 0) {
            if (train_sink_) train_sink_->on_train_finish(tick_, pd.producer, pd.egg, pd.proto.catalog_id);
            report(pd, StatSink::Step::Finish);
            if (pd.egg != kNoTarget && pd.egg < units_.size()) units_[pd.egg].alive = false;
            Unit u = pd.proto;
            bool rally = false;
            Fixed rx, ry;
            if (u.magazine_ammo && pd.producer < units_.size()) {
                const Unit& pr = units_[pd.producer];
                u.x = pr.x;
                u.y = pr.y;
                u.loaded = true;
                u.transport_id = pd.producer;
            } else if (pd.has_pos) {
                u.x = pd.px;
                u.y = pd.py;
                const uint32_t rally_owner = pd.rally_from != kNoTarget ? pd.rally_from : pd.producer;
                if (pd.egg != kNoTarget && rally_owner < units_.size() && units_[rally_owner].alive) {
                    const Unit& pr = units_[rally_owner];
                    if (pr.dual_rally) {
                        if (u.is_worker && pr.has_worker_rally) {
                            rally = true;
                            rx = pr.worker_rally_x;
                            ry = pr.worker_rally_y;
                        } else if (!u.is_worker && !u.rally_exempt && pr.has_rally) {
                            rally = true;
                            rx = pr.rally_x;
                            ry = pr.rally_y;
                        }
                    } else if (pr.has_rally) {
                        rally = true;
                        rx = pr.rally_x;
                        ry = pr.rally_y;
                    }
                }
            } else if (pd.producer < units_.size()) {
                const Unit& pr = units_[pd.producer];
                if (u.speed.raw() > 0) {
                    train_exit_point(pr, u.radius, u.x, u.y);
                    if (rules_.exit_open_spot && !u.flying) nearest_open_spot(u.x, u.y, u.radius, u.mover_avoids_nospawn);
                    Fixed fdx = Fixed(), fdy = Fixed() - Fixed::from_int(1);
                    if (pr.has_rally) {
                        const Fixed rx = pr.rally_x - pr.x, ry = pr.rally_y - pr.y;
                        if (rx.raw() != 0 || ry.raw() != 0) {
                            fdx = rx;
                            fdy = ry;
                        }
                    }
                    u.facing = fixed_atan2(fdy, fdx);
                    u.facing_random = false;
                } else {
                    u.x = pr.x + pr.radius + Fixed::from_int(1);
                    u.y = pr.y;
                }
                if (pr.dual_rally) {
                    if (u.is_worker && pr.has_worker_rally) {
                        rally = true;
                        rx = pr.worker_rally_x;
                        ry = pr.worker_rally_y;
                    } else if (!u.is_worker && !u.rally_exempt && pr.has_rally) {
                        rally = true;
                        rx = pr.rally_x;
                        ry = pr.rally_y;
                    }
                } else if (pr.has_rally) {
                    rally = true;
                    rx = pr.rally_x;
                    ry = pr.rally_y;
                }
            }
            if (pd.at_rally && rally && u.speed.raw() > 0) {
                rally = false;
                u.x = rx;
                u.y = ry;
                if (rules_.exit_open_spot && !u.flying) nearest_open_spot(u.x, u.y, u.radius, u.mover_avoids_nospawn);
            }
            uint32_t nid = add_unit(u);
            events_.tap_created(pd.producer, nid, TapCreated::By::Train);
            std::vector<uint32_t> delivered{nid};
            if (rally) {
                const uint32_t node = units_[nid].is_worker ? SetDown::field_at(*this, rx, ry) : kNoTarget;
                if (node != kNoTarget) {
                    units_[nid].gather_target = node;
                    units_[nid].home_depot = pd.rally_from != kNoTarget ? pd.rally_from : pd.producer;
                    issue(nid, Order{OrderType::Gather, Fixed(), Fixed(), kNoTarget}, false);
                } else {
                    issue(nid, Order{OrderType::Move, rx, ry}, false);
                }
            }
            for (int32_t k = 1; k < pd.count; ++k) {
                static const int DXk[8] = {1, 1, 0, -1, -1, -1, 0, 1};
                static const int DYk[8] = {0, 1, 1, 1, 0, -1, -1, -1};
                Unit extra = pd.proto;
                extra.player = units_[nid].player;
                extra.x = units_[nid].x + Fixed::from_int(DXk[k & 7]);
                extra.y = units_[nid].y + Fixed::from_int(DYk[k & 7]);
                if (rules_.exit_open_spot && !extra.flying)
                    nearest_open_spot(extra.x, extra.y, extra.radius, extra.mover_avoids_nospawn);
                const uint32_t enid = add_unit(extra);
                events_.tap_created(pd.producer, enid, TapCreated::By::Train);
                delivered.push_back(enid);
                if (rally) issue(enid, Order{OrderType::Move, rx, ry, kNoTarget}, false);
            }
            if (rally)
                for (const uint32_t id : delivered) SetDown::trained(*this, pd.egg != kNoTarget && pd.rally_from != kNoTarget ? pd.rally_from : pd.producer, id);
            if (!rally)
                for (const uint32_t id : delivered) make_room(units_[id]);
            const EffectRef effect = pd.effect;
            const uint32_t producer = pd.producer;
            drop(i);
            if (effect != kNoEffect) run_train_effect(effect, producer, delivered);
        } else {
            ++i;
        }
    }
}

void World::begin_research(int32_t player, const std::string& id, Fixed delay, uint32_t producer, int32_t minerals,
                           int32_t gas) {
    if (has_upgrade(player, id)) return;
    for (const PendingResearch& p : production_.research_pending)
        if (p.player == player && p.id == id) return;
    production_.research_pending.push_back(PendingResearch{player, id, delay, delay, producer, minerals, gas});
    if (stat_sink_) stat_sink_->on_research(StatSink::Step::Start, player, id);
    if (reporting()) {
        Command cmd;
        cmd.kind = CommandKind::Research;
        cmd.player = player;
        cmd.research_id = id;
        cmd.build_time = delay;
        cmd.producer = producer;
        cmd.mineral_cost = minerals;
        cmd.gas_cost = gas;
        report_command(kNoTarget, cmd);
    }
}

void World::grant_upgrade(int32_t player, const std::string& id, std::uint32_t written_tag) {
    if (written_tag != 0) production_.written_tags.insert(written_tag);
    if (has_upgrade(player, id)) return;
    RuleAccess::add_upgrade_level(*this, player, id);
}

std::vector<std::pair<int32_t, std::string>> World::take_completed_research() {
    std::vector<std::pair<int32_t, std::string>> out;
    out.swap(production_.research_done);
    return out;
}

void World::step_research(Fixed dt) {
    if (production_.research_pending.empty()) return;
    std::vector<uint32_t> busy;
    for (std::size_t i = 0; i < production_.research_pending.size();) {
        if (rules_.research_dies_with_host && production_.research_pending[i].producer != kNoTarget) {
            const uint32_t pr = production_.research_pending[i].producer;
            if (pr >= units_.size() || !units_[pr].alive) {
                production_.research_lost.push_back(
                    LostResearch{production_.research_pending[i].player, production_.research_pending[i].id, pr});
                Player& pl = player(production_.research_pending[i].player);
                pl.minerals += production_.research_pending[i].minerals;
                pl.gas += production_.research_pending[i].gas;
                if (stat_sink_) stat_sink_->on_research(StatSink::Step::Cancel, production_.research_pending[i].player, production_.research_pending[i].id);
                production_.research_pending.erase(production_.research_pending.begin() + std::ptrdiff_t(i));
                continue;
            }
        }
        if (production_.research_pending[i].producer != kNoTarget && production_.research_pending[i].producer < units_.size() &&
            units_[production_.research_pending[i].producer].alive && research_disabled(units_[production_.research_pending[i].producer])) {
            ++i;
            continue;
        }
        if (rules_.research_queue && production_.research_pending[i].producer != kNoTarget) {
            const uint32_t pr = production_.research_pending[i].producer;
            const bool host_gone = pr >= units_.size() || !units_[pr].alive;
            if (!host_gone && std::find(busy.begin(), busy.end(), pr) != busy.end()) {
                ++i;
                continue;
            }
            busy.push_back(pr);
        }
        const uint32_t host = production_.research_pending[i].producer;
        const Fixed adv = host < units_.size() ? behavior_scaled(units_[host], &BehaviorExtras::queue_rate, dt) : dt;
        production_.research_pending[i].timer = production_.research_pending[i].timer - adv;
        if (production_.research_pending[i].timer.raw() <= 0) {
            if (stat_sink_) stat_sink_->on_research(StatSink::Step::Finish, production_.research_pending[i].player, production_.research_pending[i].id);
            if (!has_upgrade(production_.research_pending[i].player, production_.research_pending[i].id)) {
                production_.research_done.emplace_back(production_.research_pending[i].player, production_.research_pending[i].id);
                grant_upgrade(production_.research_pending[i].player, production_.research_pending[i].id);
            }
            production_.research_pending.erase(production_.research_pending.begin() + std::ptrdiff_t(i));
        } else {
            ++i;
        }
    }
}

bool World::is_building_now(uint32_t id) const {
    if (id >= units_.size()) return false;
    const uint32_t bld = units_[id].construct_target;
    return bld != kNoTarget && bld < units_.size() && units_[bld].alive && units_[bld].constructing &&
           (units_[bld].builder == id || (units_[bld].builder != kNoTarget && worker_research(units_[bld]).crew > 1));
}

size_t World::pending_count(int32_t player) const {
    size_t n = 0;
    for (const Pending& p : production_.pending)
        if (p.producer < units_.size() && units_[p.producer].player == player) ++n;
    return n;
}

bool World::pending_progress(uint32_t producer, Fixed& frac) const {
    for (int i = int(production_.pending.size()) - 1; i >= 0; --i) {
        const Pending& p = production_.pending[size_t(i)];
        if (p.producer != producer) continue;
        if (p.total.raw() <= 0) return false;
        Fixed f = Fixed::from_int(1) - p.timer / p.total;
        if (f.raw() < 0) f = Fixed();
        if (f > Fixed::from_int(1)) f = Fixed::from_int(1);
        frac = f;
        return true;
    }
    return false;
}

void World::pending_by_type(int32_t player, std::unordered_map<std::string, int>& out) const {
    for (const Pending& p : production_.pending) {
        if (p.producer >= units_.size() || units_[p.producer].player != player) continue;
        if (p.proto.catalog_id.empty()) continue;
        out[p.proto.catalog_id] += p.count > 1 ? p.count : 1;
    }
}

void World::pending_at_producer(uint32_t producer, std::unordered_map<std::string, int>& queued,
                         std::unordered_map<std::string, int>& held) const {
    pending_at_producer(producer, queued);
    for (const Unit& u : units_)
        if (u.alive && u.magazine_ammo && u.loaded && u.transport_id == producer && !u.catalog_id.empty())
            ++held[u.catalog_id];
}

bool World::research_progress(int32_t player, Fixed& frac, std::string& id) const {
    for (const PendingResearch& p : production_.research_pending) {
        if (p.player != player) continue;
        if (p.total.raw() <= 0) return false;
        Fixed f = Fixed::from_int(1) - p.timer / p.total;
        if (f.raw() < 0) f = Fixed();
        if (f > Fixed::from_int(1)) f = Fixed::from_int(1);
        frac = f;
        id = p.id;
        return true;
    }
    return false;
}

std::vector<World::ResearchSlotView> World::research_at(uint32_t producer) const {
    std::vector<ResearchSlotView> out;
    if (producer == kNoTarget) return out;
    for (const PendingResearch& p : production_.research_pending) {
        if (p.producer != producer) continue;
        ResearchSlotView v;
        v.id = p.id;
        if (p.total.raw() > 0) {
            const double f = 1.0 - p.timer.to_double() / p.total.to_double();
            v.progress = float(f < 0.0 ? 0.0 : (f > 1.0 ? 1.0 : f));
        }
        out.push_back(std::move(v));
    }
    return out;
}

size_t World::pending_for(uint32_t producer) const {
    size_t n = 0;
    for (const Pending& p : production_.pending)
        if (p.producer == producer) ++n;
    return n;
}

int32_t World::queue_count(uint32_t producer) const {
    int32_t n = 0;
    for (const Pending& p : production_.pending)
        if (p.producer == producer && queue_entry(p)) ++n;
    return n + hangar_queued(producer);
}

int World::pending_of_type(int32_t player, const std::string& catalog_id) const {
    int n = 0;
    for (const Pending& p : production_.pending)
        if (p.producer < units_.size() && units_[p.producer].player == player && p.proto.catalog_id == catalog_id)
            n += p.count > 1 ? p.count : 1;
    return n;
}

bool World::egg_pending(uint32_t egg) const {
    if (egg == kNoTarget) return false;
    for (const Pending& p : production_.pending)
        if (p.egg == egg) return true;
    return false;
}

std::vector<World::QueueSlotView> World::queue_view(uint32_t producer) const {
    std::vector<QueueSlotView> out;
    for (const Pending& pd : production_.pending) {
        if (pd.producer != producer) continue;
        QueueSlotView v;
        v.catalog_id = pd.proto.catalog_id;
        if (pd.total.raw() > 0) {
            const double f = 1.0 - pd.timer.to_double() / pd.total.to_double();
            v.progress = float(f < 0.0 ? 0.0 : (f > 1.0 ? 1.0 : f));
        }
        out.push_back(std::move(v));
    }
    hangar_view(producer, out);
    return out;
}

int32_t World::queue_depth(uint32_t building) const {
    if (building >= units_.size()) return 0;
    const Unit& u = units_[building];
    if (u.queue_size <= 0) return u.train_slots;
    return u.queue_size + RuleAccess::queue_bonus(*this, u, &BehaviorInstance::queue_size) + (addon_has(u.addon, kAddonReactor) ? u.queue_bonus_reactor : 0);
}

void World::begin_spawner(uint32_t id, int32_t proto, int32_t cap, Fixed period, int32_t hard_cap) {
    if (id >= units_.size() || proto < 0 || proto >= int32_t(spawn_protos_.size())) return;
    units_[id].spawner_proto = proto;
    units_[id].spawner_cap = cap;
    units_[id].spawner_hard_cap = hard_cap;
    units_[id].spawner_period = period;
    units_[id].spawner_timer = period;
    for (int32_t i = 0; i < cap; ++i)
        effect_state_.pending_spawns.push_back(
            {proto, 1, units_[id].x, units_[id].y, units_[id].player, id, false});
}

int World::spawner_brood(uint32_t id) const {
    int n = 0;
    for (const Unit& u : units_)
        if (u.alive && u.spawn_parent == id && !u.larva_injected) ++n;
    return n;
}

void World::brood_counts(uint32_t id, int& natural, int& total) const {
    natural = total = 0;
    for (const Unit& u : units_)
        if (u.alive && u.spawn_parent == id) {
            ++total;
            if (!u.larva_injected) ++natural;
        }
}

int World::larva_total(uint32_t id) const {
    int n = 0;
    for (const Unit& u : units_)
        if (u.alive && u.spawn_parent == id) ++n;
    return n;
}

bool World::train_larva(uint32_t larva, const Unit& proto, Fixed build_time,
                 int32_t mineral_cost, int32_t gas_cost) {
    if (larva >= units_.size()) return false;
    Unit& lv = units_[larva];
    if (!lv.alive || lv.spawn_parent == kNoTarget) return false;
    const uint32_t hall = lv.spawn_parent;
    if (hall >= units_.size()) return false;
    Player& pl = player(lv.player);
    if (pl.minerals < mineral_cost || pl.gas < gas_cost) return false;
    const Fixed hx = lv.x, hy = lv.y;
    static const bool kLarvaCheckOld = std::getenv("OMC_LARVA_CHECK_OLD") != nullptr;
    lv.alive = false;
    const bool was_internal = in_step_;
    in_step_ = true;
    const bool queued = queue_train_at(hall, proto, mineral_cost, gas_cost, build_time, hx, hy);
    in_step_ = was_internal;
    if (!queued && !kLarvaCheckOld) {
        lv.alive = true;
        return false;
    }
    if (reporting()) {
        Command cmd;
        cmd.kind = CommandKind::TrainLarva;
        cmd.proto = proto;
        cmd.build_time = build_time;
        cmd.mineral_cost = mineral_cost;
        cmd.gas_cost = gas_cost;
        report_command(larva, cmd);
    }
    return queued;
}

bool World::warp_train(uint32_t gate, const Unit& proto, Fixed tx, Fixed ty, Fixed forming_time,
                Fixed cooldown, int32_t mineral_cost, int32_t gas_cost, bool needs_field) {
    if (gate >= units_.size()) return false;
    Unit& g = units_[gate];
    if (!g.alive || g.warp_cd.raw() > 0 || proto.hp_max.raw() <= 0) return false;
    const int32_t owner = g.player;
    if (!unit_allowed(owner, proto.catalog_id)) {
        refuse(owner, CmdError::TechRequirementsNotMet);
        return false;
    }
    if (needs_field && !powered_at(tx, ty, owner)) return false;
    static const bool kNeutralPaysOld = std::getenv("OMC_NEUTRAL_WARP_OLD") != nullptr;
    if (is_neutral(owner) && !kNeutralPaysOld) mineral_cost = gas_cost = 0;
    Player& pl = player(owner);
    if (pl.minerals < mineral_cost || pl.gas < gas_cost) return false;
    if (!supply_room(owner, proto.supply_uses)) {
        refuse(owner, CmdError::NotEnoughFood);
        return false;
    }
    pl.minerals -= mineral_cost;
    pl.gas -= gas_cost;
    g.warp_cd = cooldown;
    Unit u = proto;
    u.player = owner;
    u.x = tx;
    u.y = ty;
    const uint32_t id = add_unit(u);
    events_.tap_created(gate, id, TapCreated::By::Train);
    start_construction(id, forming_time, units_[id].hp_max);
    units_[id].warp_forming = true;
    return true;
}

void World::arm_spawner_on_completion(Unit& u) {
    if (u.spawner_proto >= 0 || u.catalog_id.empty()) return;
    auto it = effect_state_.spawner_type_reg.find(u.catalog_id);
    if (it == effect_state_.spawner_type_reg.end()) return;
    const SpawnerType& t = it->second;
    if (t.proto < 0 || t.proto >= int32_t(spawn_protos_.size())) return;
    u.spawner_proto = t.proto;
    u.spawner_cap = t.cap;
    u.spawner_hard_cap = t.hard_cap;
    u.spawner_period = t.period;
    u.spawner_timer = Fixed();
}

}
