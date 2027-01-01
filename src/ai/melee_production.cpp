#include "omc/ai/melee_ai.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>
#include <vector>

#include "omc/sim/addon_forms.hpp"
#include "omc/sim/world.hpp"

namespace omc::ai {

using sim::Fixed;
using sim::Order;
using sim::OrderType;
using sim::Unit;

const BuildItem* MeleeAI::stock_item(StockKind kind, bool hall_trained) const {
    for (const StockStep& s : cfg_.stock)
        if (s.kind == kind && (!hall_trained || (s.item.proto.hall_trained && s.item.proto.speed.raw() > 0))) return &s.item;
    return nullptr;
}

const bool MeleeAI::kSupplyAfterProducer =std::getenv("OMC_AI_SUPPLY_AFTER_PRODUCER") != nullptr;

int MeleeAI::trainer_count(const sim::World& w) const {
    std::string pid = producer_id_;
    if (base_.producer < w.units().size() && w.units()[base_.producer].alive) pid = w.units()[base_.producer].catalog_id;
    if (pid.empty()) pid = cfg_.producer_unit.proto.catalog_id;
    int n = 0;
    for (const Unit& u : w.units()) {
        if (!u.alive || u.player != player_) continue;
        if (u.catalog_id == "Larva") { ++n; continue; }
        if (u.speed.raw() != 0 || u.constructing || u.flying) continue;
        if (u.drop_off_ground || u.id == base_.depot || (!pid.empty() && u.catalog_id == pid)) ++n;
    }
    return n;
}

int MeleeAI::pending_cap(const sim::World& w) const {
    if (!pending_per_trainer_) return cfg_.max_pending;
    const int cap = std::max(cfg_.max_pending, trainer_count(w));
    static const bool kLarvaPendingOld = std::getenv("OMC_AI_LARVA_PENDING_OLD") != nullptr;
    if (kLarvaPendingOld || base_.depot >= w.units().size() || w.units()[base_.depot].spawner_proto < 0) return cap;
    int morphing = own_pending(w);
    for (const Unit& u : w.units())
        if (u.alive && u.player == player_ && u.speed.raw() == 0) morphing -= w.queue_count(u.id);
    return cap + std::max(0, morphing);
}

int MeleeAI::own_pending(const sim::World& w) const {
    static const bool kWorld = std::getenv("OMC_AI_WORLD_PENDING") != nullptr;
    return int(kWorld ? w.pending_count() : w.pending_count(player_));
}

bool MeleeAI::run_supply(sim::World& w) {
    if (!cfg_.has_supply || kSupplyAfterProducer) return false;
    const Fixed used = w.supply_used(player_), cap = w.supply_max(player_);
    const std::string& sid = cfg_.supply_unit.proto.catalog_id;
    if (supply_ahead_) {
        if (cap >= Fixed::from_int(200)) return false;
        int rising = 0;
        for (const Unit& u : w.units())
            if (u.alive && u.player == player_ && u.constructing && u.supply_provides.raw() > 0) ++rising;
        for (const SiteBuild& s : site_builds_)
            if (s.id == sid) ++rising;
        if (!sid.empty()) rising += w.pending_of_type(player_, sid);
        const Fixed per = cfg_.supply_unit.proto.supply_provides.raw() > 0 ? cfg_.supply_unit.proto.supply_provides : Fixed::from_int(8);
        Fixed unit_sup = cfg_.army_unit.proto.supply_uses * Fixed::from_int(cfg_.army_unit.count > 1 ? cfg_.army_unit.count : 1);
        if (unit_sup < Fixed::from_int(1)) unit_sup = Fixed::from_int(1);
        Fixed margin = unit_sup * Fixed::from_int(2 * trainer_count(w));
        if (margin < cfg_.supply_margin) margin = cfg_.supply_margin;
        if (margin > Fixed::from_int(24)) margin = Fixed::from_int(24);
        if (used + margin < cap + per * Fixed::from_int(rising)) return false;
        if (rising >= 4) return false;
    } else {
        if (cap >= Fixed::from_int(200) || used + cfg_.supply_margin < cap) return false;
        for (const Unit& u : w.units())
            if (u.alive && u.player == player_ && u.constructing && u.supply_provides.raw() > 0) return false;
        for (const SiteBuild& s : site_builds_)
            if (s.id == sid) return false;
        if (!sid.empty() && w.pending_of_type(player_, sid) > 0) return false;
    }
    if (!afford(w, cfg_.supply_unit)) return false;
    const bool morph_at_hall = base_.depot < w.units().size() && w.unit(base_.depot).spawner_proto >= 0 &&
                               cfg_.supply_unit.proto.speed.raw() > 0;
    const bool has_producer = base_.producer < w.units().size() && w.unit(base_.producer).alive;
    return make_item(w, morph_at_hall || !has_producer ? base_.depot : base_.producer, cfg_.supply_unit);
}

void MeleeAI::run_production(sim::World& w) {
    if (run_supply(w)) return;

    if (cfg_.worker_target > 0 && base_.depot < w.units().size() &&
        w.unit(base_.depot).alive && worker_count(w) < cfg_.worker_target &&
        own_pending(w) < pending_cap(w) && afford(w, cfg_.worker_unit) &&
        supply_ok(w, cfg_.worker_unit) && multi_expand_) {
        if (cfg_.worker_train_delay_ticks <= 0 || w.tick() - last_worker_train_tick_ >= cfg_.worker_train_delay_ticks)
            train_worker_spread(w);
    } else if (cfg_.worker_target > 0 && base_.depot < w.units().size() &&
        w.unit(base_.depot).alive && worker_count(w) < cfg_.worker_target &&
        own_pending(w) < pending_cap(w) && afford(w, cfg_.worker_unit) &&
        supply_ok(w, cfg_.worker_unit)) {
        uint32_t hall = base_.depot;
        Unit wp = cfg_.worker_unit.proto;
        if (base_.expansion < w.units().size() && w.unit(base_.expansion).alive &&
            base_.expansion_mineral < w.units().size() &&
            w.unit(base_.expansion_mineral).alive &&
            w.unit(base_.expansion_mineral).resource_left > 0) {
            hall = base_.expansion;
            wp.home_depot = base_.expansion;
            wp.gather_target = base_.expansion_mineral;
        }
        const bool hall_free = !pending_per_trainer_ || w.queue_count(hall) < 2;
        if (hall_free && (cfg_.worker_train_delay_ticks <= 0 || w.tick() - last_worker_train_tick_ >= cfg_.worker_train_delay_ticks)) {
            if (w.queue_train(hall, wp, cfg_.worker_unit.minerals, cfg_.worker_unit.gas, cfg_.worker_unit.build_time))
                last_worker_train_tick_ = w.tick();
        }
    }

    if (base_.producer >= w.units().size() || !w.unit(base_.producer).alive) {
        base_.producer = sim::kNoTarget;
        if (producer_pending_) {
            for (const Unit& u : w.units()) {
                if (u.alive && u.player == player_ && u.speed.raw() == 0 && !u.constructing &&
                    (producer_id_.empty() || u.catalog_id == producer_id_) &&
                    u.id != base_.depot) {
                    base_.producer = u.id;
                    producer_pending_ = false;
                    break;
                }
            }
        }
        if (base_.producer == sim::kNoTarget) {
            if (cfg_.has_producer && !producer_pending_ && !stock_active() &&
                base_.depot < w.units().size() && afford(w, cfg_.producer_unit)) {
                if (make_item(w, base_.depot, cfg_.producer_unit)) {
                    producer_pending_ = true;
                    if (cfg_.worker_builds) producer_id_ = cfg_.producer_unit.proto.catalog_id;
                }
            }
            return;
        }
    }
    if (w.player(player_).minerals < cfg_.expansion_unit.minerals && hall_due(w)) return;
    if (extra_producers_ && cfg_.has_producer && cfg_.worker_builds && !stock_active() && base_.depot < w.units().size() &&
        w.unit(base_.depot).alive && w.unit(base_.depot).spawner_proto < 0) {
        const std::string& pid = w.unit(base_.producer).catalog_id;
        int halls = 0, rising = 0;
        for (const Unit& u : w.units()) {
            if (!u.alive || u.player != player_ || u.speed.raw() != 0) continue;
            if (!u.constructing && u.drop_off_ground) ++halls;
            if (u.constructing && u.catalog_id == pid) ++rising;
        }
        const int have = owned_or_pending(w, pid);
        bool walking = false;
        for (const SiteBuild& s : site_builds_)
            if (s.id == pid) walking = true;
        const int cap = multi_expand_ ? std::min(12, 1 + 3 * halls) : std::min(8, 1 + 2 * halls);
        if (!walking && rising < (multi_expand_ ? 2 : 1) && have < cap &&
            w.player(player_).minerals >= cfg_.producer_unit.minerals + 400 && afford(w, cfg_.producer_unit) &&
            cfg_.producer_unit.proto.catalog_id == pid)
            place_structure(w, cfg_.producer_unit);
    }
    const bool larva_spend = larva_macro_ && base_.depot < w.units().size() && w.unit(base_.depot).spawner_proto >= 0 &&
                             w.player(player_).minerals >= 400;
    if (own_pending(w) >= pending_cap(w) && !larva_spend) return;
    if (stock_active()) return;

    if (cfg_.has_army_unit2 && !cfg_.tech_chain.empty() && base_.depot < w.units().size() &&
        w.unit(base_.depot).alive) {
        for (const BuildItem& tb : cfg_.tech_chain) {
            if (tb.addon_self) {
                const uint32_t prod = base_.producer;
                if (prod >= w.units().size() || !w.unit(prod).alive) break;
                if (sim::addon_has(w.addon_of(prod), sim::World::kAddonTechLab)) continue;
                if (w.unit(prod).addon_building != 0) return;
                if (!afford(w, tb)) break;
                w.player(player_).minerals -= tb.minerals;
                w.player(player_).gas -= tb.gas;
                w.build_addon(prod, sim::World::kAddonTechLab, tb.build_time);
                return;
            }
            bool have = false;
            for (const Unit& u : w.units())
                if (u.alive && u.player == player_ && u.catalog_id == tb.proto.catalog_id) { have = true; break; }
            if (tech_counts_sites_ && !have && owned_or_pending(w, tb.proto.catalog_id) > 0) have = true;
            if (have) continue;
            if (tb.morph_self) {
                if (w.is_morphing(base_.depot) || w.units()[base_.depot].land_early) return;
                if (!afford(w, tb)) break;
                w.player(player_).minerals -= tb.minerals;
                w.player(player_).gas -= tb.gas;
                const int32_t idx = w.add_spawn_proto(tb.proto);
                std::vector<int32_t> body_proto;
                for (const Unit& b : tb.morph_bodies) body_proto.push_back(w.add_spawn_proto(b));
                std::vector<sim::MorphStep> steps;
                for (sim::MorphStep s : tb.morph_steps) {
                    if (s.proto >= int32_t(body_proto.size())) continue;
                    s.proto = s.proto < 0 ? idx : body_proto[size_t(s.proto)];
                    steps.push_back(s);
                }
                w.begin_morph(base_.depot, idx, tb.build_time, tb.morph_finish_beh, std::move(steps), tb.morph_extras);
                return;
            }
            if (afford(w, tb) && make_item(w, base_.depot, tb))
                return;
            break;
        }
    }

    if (cfg_.has_supply && kSupplyAfterProducer) {
        Fixed used = w.supply_used(player_), cap = w.supply_max(player_);
        if (cap < Fixed::from_int(200) && used + cfg_.supply_margin >= cap &&
            afford(w, cfg_.supply_unit)) {
            const bool morph_at_hall = base_.depot < w.units().size() &&
                                       w.unit(base_.depot).spawner_proto >= 0 &&
                                       cfg_.supply_unit.proto.speed.raw() > 0;
            make_item(w, morph_at_hall ? base_.depot : base_.producer, cfg_.supply_unit);
            return;
        }
    }

    for (int rep = 0; rep < (larva_spend ? 4 : 1); ++rep) {
    if (rep > 0 && w.player(player_).minerals < 400) break;
    const bool in_order = build_idx_ < cfg_.build_order.size();
    const bool want2 = cfg_.has_army_unit2 && army_alt_ && army_unit2_gate_ok(w);
    const BuildItem& item =
        in_order ? cfg_.build_order[build_idx_]
                 : (want2 ? cfg_.army_unit2 : cfg_.army_unit);
    auto try_item = [&](const BuildItem& it) {
        if (!afford(w, it) || !supply_ok(w, it)) return false;
        const bool morph_at_hall = base_.depot < w.units().size() &&
                                   w.unit(base_.depot).spawner_proto >= 0 &&
                                   it.proto.speed.raw() > 0;
        const uint32_t train_from = morph_at_hall ? base_.depot : base_.producer;
        return make_item(w, train_from, it);
    };
    if (try_item(item)) {
        if (in_order) ++build_idx_;
        else if (cfg_.has_army_unit2) army_alt_ = !army_alt_;
    } else if (alt_fallback_ && !in_order && cfg_.has_army_unit2) {
        const bool other2 = !want2 && army_unit2_gate_ok(w);
        if (!(want2 || other2) || !try_item(other2 ? cfg_.army_unit2 : cfg_.army_unit)) break;
    } else {
        break;
    }
    }
}

bool MeleeAI::army_unit2_gate_ok(const sim::World& w) const {
    if (cfg_.army_unit2_gate.empty()) return true;
    for (const Unit& u : w.units())
        if (u.alive && u.player == player_ && u.catalog_id == cfg_.army_unit2_gate) return true;
    return false;
}

int MeleeAI::owned_or_pending(const sim::World& w, const std::string& id) const {
    int n = 0;
    for (const Unit& u : w.units())
        if (u.alive && u.player == player_ && u.catalog_id == id) ++n;
    for (const SiteBuild& sb : site_builds_)
        if (sb.id == id) ++n;
    return n + w.pending_of_type(player_, id);
}

bool MeleeAI::make_item(sim::World& w, uint32_t from, const BuildItem& item) {
    if (cfg_.worker_builds && item.proto.speed.raw() == 0 && !item.morph_self && !item.addon_self)
        return place_structure(w, item);
    const std::size_t U = w.units().size();
    const bool spread = pending_per_trainer_ && cfg_.worker_builds && item.proto.speed.raw() > 0 && from != base_.depot &&
                        from < U && w.queue_count(from) > 0;
    if (!spread && w.queue_train(from, item.proto, item.minerals, item.gas, item.build_time, item.count)) return true;
    if (larva_macro_ && from < U && w.unit(from).spawner_proto >= 0 && item.proto.speed.raw() > 0 && !item.proto.hall_trained) {
        for (uint32_t h : own_halls(w, true))
            if (h != from && w.queue_train(h, item.proto, item.minerals, item.gas, item.build_time, item.count)) return true;
        return false;
    }
    if (!cfg_.worker_builds || item.proto.speed.raw() == 0 || from == base_.depot) return false;
    std::vector<std::pair<int32_t, uint32_t>> others;
    if (spread) others.push_back({w.queue_count(from), from});
    for (uint32_t id = 0; id < U; ++id) {
        const Unit& u = w.unit(id);
        if (!u.alive || u.player != player_ || u.speed.raw() != 0 || u.constructing || u.flying) continue;
        if (id == from || id == base_.depot || u.is_gas || u.addon_body_kind != 0) continue;
        if (pending_per_trainer_ && from < U && u.catalog_id != w.unit(from).catalog_id) continue;
        others.push_back({w.queue_count(id), id});
    }
    std::sort(others.begin(), others.end());
    for (const std::pair<int32_t, uint32_t>& o : others) {
        if (pending_per_trainer_ && o.first >= 2) break;
        if (w.queue_train(o.second, item.proto, item.minerals, item.gas, item.build_time, item.count)) return true;
    }
    return false;
}

void MeleeAI::run_stock(sim::World& w) {
    const std::size_t U = w.units().size();
    while (stock_idx_ < cfg_.stock.size()) {
        const StockStep& s = cfg_.stock[stock_idx_];
        if (s.kind == StockKind::Skip || (s.kind == StockKind::Gas && !stock_gas_)) { ++stock_idx_; continue; }
        if (s.kind == StockKind::Gas) {
            if (owned_or_pending(w, s.id) >= s.count || !free_geyser_near_hall(w)) { ++stock_idx_; continue; }
            if (own_pending(w) >= pending_cap(w) || !afford(w, s.item)) return;
            if (base_.depot < U && w.unit(base_.depot).alive) make_item(w, base_.depot, s.item);
            return;
        }
        if (stock_gas_ && s.item.gas > 0 && w.player(player_).gas < s.item.gas && !has_gas_source(w)) { ++stock_idx_; continue; }
        if (s.kind == StockKind::Worker) {
            if (cfg_.worker_target < s.count) cfg_.worker_target = s.count;
            if (worker_count(w) + w.pending_of_type(player_, s.id) >= s.count) { ++stock_idx_; continue; }
            return;
        }
        if (owned_or_pending(w, s.id) >= s.count) { ++stock_idx_; continue; }
        if (own_pending(w) >= pending_cap(w)) return;
        if (!afford(w, s.item) || !supply_ok(w, s.item)) return;
        const bool hall_ok = base_.depot < U && w.unit(base_.depot).alive;
        const bool prod_ok = base_.producer < U && w.unit(base_.producer).alive;
        const bool larva_hall = hall_ok && w.unit(base_.depot).spawner_proto >= 0;
        uint32_t from = sim::kNoTarget;
        if (s.kind == StockKind::Structure || s.kind == StockKind::Producer) from = hall_ok ? base_.depot : sim::kNoTarget;
        else if (s.kind == StockKind::Supply) from = s.item.proto.speed.raw() > 0 && larva_hall ? base_.depot : (hall_ok ? base_.depot : sim::kNoTarget);
        else if (s.kind == StockKind::Army) from = larva_hall && s.item.proto.speed.raw() > 0 ? base_.depot : (prod_ok ? base_.producer : sim::kNoTarget);
        if (from == sim::kNoTarget) return;
        if (make_item(w, from, s.item) && s.kind == StockKind::Producer && base_.producer == sim::kNoTarget) {
            producer_pending_ = true;
            if (cfg_.worker_builds) producer_id_ = s.item.proto.catalog_id;
        }
        return;
    }
}

void MeleeAI::run_larva_macro(sim::World& w) {
    const std::size_t U = w.units().size();
    if (base_.depot >= U || w.unit(base_.depot).spawner_proto < 0) return;
    const std::vector<uint32_t> halls = own_halls(w, true);
    for (std::size_t i = 0; i < queen_hall_.size();) {
        const uint32_t q = queen_hall_[i].first, h = queen_hall_[i].second;
        const bool ok = q < U && w.unit(q).alive && w.unit(q).player == player_ && h < U && w.unit(h).alive &&
                        w.unit(h).player == player_;
        if (ok) ++i;
        else queen_hall_.erase(queen_hall_.begin() + long(i));
    }
    const BuildItem* queen = stock_item(StockKind::Army, true);
    if (queen) {
        const std::string& qid = queen->proto.catalog_id;
        int owned = 0;
        for (const Unit& u : w.units()) {
            if (!u.alive || u.player != player_ || u.catalog_id != qid) continue;
            ++owned;
            if (is_inject_queen(u.id)) continue;
            uint32_t best = sim::kNoTarget;
            Fixed bd;
            for (uint32_t h : halls) {
                bool has = false;
                for (const auto& qh : queen_hall_)
                    if (qh.second == h) has = true;
                if (has) continue;
                const Fixed dx = w.unit(h).x - u.x, dy = w.unit(h).y - u.y, d2 = dx * dx + dy * dy;
                if (best == sim::kNoTarget || d2 < bd) { best = h; bd = d2; }
            }
            if (best != sim::kNoTarget) queen_hall_.push_back({u.id, best});
        }
        for (const auto& qh : queen_hall_) {
            Unit& qu = w.unit(qh.first);
            if (!qu.orders.empty() || evicting(qu)) continue;
            const Unit& h = w.unit(qh.second);
            const Fixed dx = h.x - qu.x, dy = h.y - qu.y;
            if (dx * dx + dy * dy > Fixed::from_int(7 * 7)) {
                const Fixed d = sim::isqrt(dx * dx + dy * dy);
                const Fixed stand = h.radius + Fixed::from_int(2);
                w.issue(qh.first, Order{OrderType::Move, h.x - dx * stand / d, h.y - dy * stand / d, sim::kNoTarget});
            }
        }
        const int want = std::min(6, int(halls.size()));
        if (!stock_active() && owned + w.pending_of_type(player_, qid) < want && afford(w, *queen) && supply_ok(w, *queen))
            for (uint32_t h : halls) {
                bool has = false;
                for (const auto& qh : queen_hall_)
                    if (qh.second == h) has = true;
                if (has || w.queue_count(h) > 0) continue;
                if (w.queue_train(h, queen->proto, queen->minerals, queen->gas, queen->build_time)) break;
            }
    }
    if (!cfg_.has_expansion || stock_active() || expansion_pending_) return;
    const int cost = cfg_.expansion_unit.minerals;
    if (w.player(player_).minerals < cost + 300) return;
    int larva = 0;
    for (const Unit& u : w.units())
        if (u.alive && u.player == player_ && u.catalog_id == "Larva") ++larva;
    if (larva > int(halls.size())) return;
    const std::string& hid = cfg_.expansion_unit.proto.catalog_id;
    for (const Unit& u : w.units())
        if (u.alive && u.player == player_ && u.constructing && u.catalog_id == hid) return;
    for (const SiteBuild& s : site_builds_)
        if (s.id == hid) return;
    if (int(halls.size()) >= bases(w) + 1) return;
    place_structure(w, cfg_.expansion_unit);
}

}
