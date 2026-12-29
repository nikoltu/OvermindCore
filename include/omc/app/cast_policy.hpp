#pragma once

#include <algorithm>
#include <cstdio>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "omc/rules/ability.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/core/env_once.hpp"
#include "omc/data/abil_charge.hpp"
#include "omc/data/economy.hpp"
#include "omc/sim/ability_system.hpp"
#include "omc/sim/mule.hpp"
#include "omc/sim/world.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::app {

class CastPolicy {
public:
    using Fixed = sim::Fixed;

    explicit CastPolicy(const data::Catalog& cat) : cat_(&cat) {}

    using CooldownFold = std::function<Fixed(std::int32_t player, const std::string& abil_id, Fixed base)>;
    void set_cooldown_fold(CooldownFold f) { cd_fold_ = std::move(f); }
    using ButtonGate = std::function<bool(std::uint32_t caster, const std::string& requirement)>;
    void set_button_gate(ButtonGate f) { button_gate_ = std::move(f); }
    std::uint64_t gate_epoch() const { return gate_open_ ? gate_epoch_ : 0; }
    Fixed player_cooldown(const sim::World& world, std::uint32_t caster_id, const std::string& abil_id, Fixed base) const {
        if (!cd_fold_ || base.raw() <= 0 || caster_id >= world.units().size()) return base;
        return cd_fold_(world.units()[caster_id].player, abil_id, base);
    }
    bool ability_flag(const std::string& abil_id, const std::string& flag) const;

    sim::CastCost order_cost(const sim::World& world, std::uint32_t caster_id, int32_t slot,
                             const std::string& abil_id) const {
        sim::CastCost c;
        if (const sim::AbilitySpec* sp = abils_.spec(slot)) c.cooldown = player_cooldown(world, caster_id, abil_id, sp->cooldown);
        c.wait = ability_flag(abil_id, "WaitToSpend");
        return c;
    }

    static bool pending_cast(const sim::World& world, std::uint32_t id) {
        if (sim::AbilitySystem::cost_at_order() || id >= world.units().size()) return false;
        const sim::Unit& u = world.units()[id];
        return !u.orders.empty() && u.orders.front().type == sim::OrderType::Cast && u.orders.front().pay_due;
    }

    const std::string& abil_of_effect(int32_t effect) const {
        static const std::string kNone;
        auto it = effect_abil_.find(effect);
        return it == effect_abil_.end() ? kNone : it->second;
    }
    void refold_cooldown(sim::World& world, std::uint32_t caster_id, int32_t slot, const std::string& abil_id) {
        if (!cd_fold_ || slot < 0 || caster_id >= world.units().size()) return;
        const int32_t fx = abils_.effect_of(slot);
        if (fx < 0) return;
        const Fixed left = world.ability_cooldown_left(caster_id, fx);
        if (left.raw() <= 0) return;
        const Fixed folded = player_cooldown(world, caster_id, abil_id, left);
        if (folded.raw() > 0 && folded != left) world.arm_ability_cooldown(caster_id, fx, folded);
    }

    bool register_offensive(sim::World& world, const std::string& unit_id,
                            const std::string& abil_id);

    bool register_selfcast(sim::World& world, const std::string& unit_id, const std::string& abil_id,
                           Fixed engage_range);

    bool register_support(sim::World& world, const std::string& unit_id, const std::string& abil_id,
                          Fixed range) {
        auto b = make_ability_ai(*cat_, abil_id);
        if (!b) return false;
        const bool has_tree =
            !b->tree.empty() && b->tree_root >= 0 && b->tree_root < int32_t(b->tree.size());
        const sim::EffectKind eff_kind = has_tree ? b->tree[b->tree_root].kind : b->def.kind;
        const bool own_only_tree = b->from_effect_tree && b->target_rel_authored &&
                                   (b->target_exc_rel & sim::kAffilEnemy) && !(b->target_exc_rel & sim::kAffilPlayer);
        if (eff_kind != sim::EffectKind::CreateHealer && eff_kind != sim::EffectKind::Heal && !own_only_tree) return false;
        Entry e = book_entry(world, unit_id, *b);
        e.support = true;
        e.engage_range = range;
        entries_.push_back(std::move(e));
        return true;
    }

    bool autocast_on(std::uint32_t unit, const std::string& abil, bool authored_default) const {
        auto it = autocast_toggle_.find(toggle_key(unit, abil));
        return it == autocast_toggle_.end() ? authored_default : it->second;
    }
    bool toggle_autocast(sim::World& world, std::uint32_t unit, const std::string& abil_id);
    bool autocast_state(sim::World& world, std::uint32_t unit, const std::string& abil_id);
    bool autocast_peek(const sim::World& world, std::uint32_t unit, const std::string& abil_id) const;

    using BookListener = std::function<void(const std::string&, const std::string&)>;
    void set_book_listener(BookListener f) { book_listener_ = std::move(f); }
    bool book(sim::World& world, const std::string& unit_id, const std::string& abil_id) {
        return book_ability(world, unit_id, abil_id) != nullptr;
    }
    int32_t effect_of(const std::string& unit_id, const std::string& abil_id) const {
        if (const auto it = ondemand_.find(unit_id + '\x1f' + abil_id); it != ondemand_.end())
            return abils_.effect_of(it->second.slot);
        if (const auto it = autocast_cache_.find(unit_id); it != autocast_cache_.end())
            for (const Entry& e : it->second)
                if (e.abil_id == abil_id) return abils_.effect_of(e.slot);
        return -1;
    }
    void book_autocast(sim::World& world, const std::string& unit_id) { autocast_entries(world, unit_id); }
    void set_autocast(std::uint32_t unit, const std::string& abil_id, bool on) {
        autocast_toggle_[toggle_key(unit, abil_id)] = on;
    }

    float cooldown_fraction(const sim::World& world, std::uint32_t caster_id,
                            const std::string& abil_id) const {
        if (caster_id >= world.units().size() || abil_id.empty()) return 0.0f;
        const std::string& unit_id = world.units()[caster_id].catalog_id;
        if (unit_id.empty()) return 0.0f;
        auto it = ondemand_.find(unit_id + '\x1f' + abil_id);
        if (it == ondemand_.end()) return 0.0f;
        const Entry& e = it->second;
        if (e.slot < 0 || e.cooldown.raw() <= 0) return 0.0f;
        const sim::Fixed left = world.ability_cooldown_left(caster_id, e.slot);
        if (left.raw() <= 0) return 0.0f;
        const sim::Fixed whole = player_cooldown(world, caster_id, abil_id, e.cooldown);
        const float f = float(left.to_double() / (whole.raw() > 0 ? whole : e.cooldown).to_double());
        return f > 1.0f ? 1.0f : f;
    }

    int run_autocast(sim::World& world, int player, bool phased = false) {
        const GateScope scope(*this);
        int casts = 0;
        const auto& units = world.units();
        for (std::uint32_t ci = 0; ci < units.size(); ++ci) {
            const sim::Unit& u = units[ci];
            if (!u.alive || u.player != player || u.catalog_id.empty()) continue;
            if (phased && !world.scan_due(ci, world.tick() - 1)) continue;
            if (u.loaded && !OMC_ENV_ONCE("OMC_AUTOCAST_LOADED_OLD")) continue;
            if (pending_cast(world, ci)) continue;
            for (const Entry& e : autocast_entries(world, burrow_form_id(*cat_, u))) {
                if (!autocast_on(ci, e.abil_id, e.autocast_default_on)) continue;
                if (!abils_.ready(world, ci, e.slot)) continue;
                if (!autocast_caster_ok(u, e)) continue;
                const std::uint32_t tgt = e.support ? wounded_ally(world, u, e.engage_range, e.heal_vital,
                                                                   OMC_ENV_ONCE("OMC_AUTOCAST_ALLY_OLD") ? nullptr : &e)
                                                    : best_target(world, u, e);
                if (tgt == sim::kNoTarget) continue;
                if (!button_allows(ci, e)) continue;
                const std::uint32_t order_tgt = e.instant_self ? ci : tgt;
                static const bool kResumeOld = std::getenv("OMC_AUTOCAST_RESUME_OLD") != nullptr;
                sim::Order resume;
                bool has_resume = false;
                if (!kResumeOld && !u.orders.empty()) {
                    const sim::OrderType t = u.orders.front().type;
                    if (t == sim::OrderType::Move || t == sim::OrderType::AttackMove || t == sim::OrderType::Patrol) {
                        resume = u.orders.front();
                        has_resume = true;
                    }
                }
                const sim::CastCost ac_cost = order_cost(world, ci, e.slot, e.abil_id);
                if (gate_renew() && abils_.try_cast(world, ci, e.slot, order_tgt, false,
                                    sim::AbilitySystem::cost_at_order() ? nullptr : &ac_cost)) {
                    refold_cooldown(world, ci, e.slot, e.abil_id);
                    if (has_resume) world.issue(ci, resume,  true,  false);
                    ++casts;
                    break;
                }
            }
        }
        return casts;
    }

    void prime_autocast(sim::World& world, int player, std::size_t& from) {
        for (; from < world.units().size(); ++from) {
            const sim::Unit& u = world.units()[from];
            if (u.alive && u.player == player && !u.catalog_id.empty()) autocast_entries(world, autocast_key(u));
        }
    }

    const std::string& autocast_key(const sim::Unit& u) const { return burrow_form_id(*cat_, u); }

    bool autocast_due(const sim::World& world, std::uint32_t ci) const {
        if (ci >= world.units().size()) return false;
        const sim::Unit& u = world.units()[ci];
        if (!u.alive || u.loaded || u.catalog_id.empty() || pending_cast(world, ci)) return false;
        const auto it = autocast_cache_.find(autocast_key(u));
        if (it == autocast_cache_.end()) return false;
        for (const Entry& e : it->second) {
            if (!autocast_on(ci, e.abil_id, e.autocast_default_on)) continue;
            if (!abils_.ready(world, ci, e.slot) || !autocast_caster_ok(u, e)) continue;
            const std::uint32_t tgt = e.support ? wounded_ally(world, u, e.engage_range, e.heal_vital, &e) : best_target(world, u, e);
            if (tgt == sim::kNoTarget || !abils_.castable(world, ci, e.slot, e.instant_self ? ci : tgt)) continue;
            if (button_allows(ci, e)) return true;
        }
        return false;
    }

    int run(sim::World& world, int player) {
        const GateScope scope(*this);
        int casts = 0;
        const auto& units = world.units();
        for (std::uint32_t ci = 0; ci < units.size(); ++ci) {
            const sim::Unit& u = units[ci];
            if (!u.alive || u.player != player || u.catalog_id.empty()) continue;
            if (pending_cast(world, ci)) continue;
            for (const Entry& e : entries_) {
                if (e.unit_id != u.catalog_id) continue;
                if (!abils_.ready(world, ci, e.slot)) continue;
                if (!button_allows(ci, e)) continue;
                if (!e.calldown_unit.empty()) {
                    int stock = 0;
                    for (const sim::Unit& s : units)
                        if (s.alive && s.player == u.player && s.catalog_id == e.calldown_unit) ++stock;
                    if (stock < e.calldown_count) continue;
                }
                bool cast = false;
                if (e.self_cast) {
                    cast = enemy_within(world, u, e.engage_range) && gate_renew() && abils_.try_cast(world, ci, e.slot, ci);
                } else if (e.support) {
                    const std::uint32_t tgt = wounded_ally(world, u, e.engage_range, e.heal_vital);
                    cast = tgt != sim::kNoTarget && gate_renew() && abils_.try_cast(world, ci, e.slot, tgt);
                } else if (e.point_cast) {
                    Fixed px, py;
                    cast = best_point(world, u, e, px, py) && gate_renew() &&
                           abils_.try_cast_point(world, ci, e.slot, px, py);
                } else {
                    const std::uint32_t tgt = best_target(world, u, e);
                    cast = tgt != sim::kNoTarget && gate_renew() && abils_.try_cast(world, ci, e.slot, tgt);
                }
                if (cast) {
                    ++casts;
                    break;
                }
            }
        }
        return casts;
    }

    static void resume_after_transient(sim::World& world, std::uint32_t caster_id, const std::vector<sim::Order>& resume) {
        if (resume.empty()) return;
        std::vector<sim::Order>& now = world.unit(caster_id).orders;
        if (now.size() != 1 || now.front().type != sim::OrderType::Cast) return;
        for (const sim::Order& o : resume)
            if (o.type != sim::OrderType::Cast) now.push_back(o);
    }

    bool cast_now(sim::World& world, std::uint32_t caster_id, const std::string& abil_id,
                  std::uint32_t target_id, bool queued = false) {
        const Entry* e = ensure_booked(world, caster_id, abil_id);
        if (!e) return false;
        if (caster_id >= world.units().size() || target_id >= world.units().size()) return false;
        const sim::Unit& c = world.units()[caster_id];
        const sim::Unit& t = world.units()[target_id];
        if (!c.alive || !t.alive) return false;
        if (!button_allows(caster_id, *e)) return false;
        if (e->rel_authored) {
            std::uint8_t rel = sim::kAffilEnemy;
            if (caster_id == target_id) rel = sim::kAffilSelf;
            else if (sim::World::is_neutral(t.player)) rel = sim::kAffilNeutral;
            else if (t.player == c.player) rel = sim::kAffilPlayer;
            else if (world.are_allied(c.player, t.player)) rel = sim::kAffilAlly;
            if (e->exc_rel & rel) return false;
        } else if (e->support) {
            if (t.player != c.player) return false;
        } else if (t.player == c.player && caster_id != target_id) {
            return false;
        }
        if (e->requires_ground && t.flying) return false;
        if (e->requires_air && !t.flying) return false;
        if (e->requires_spawner && t.spawner_proto < 0) return false;
        const Fixed dx = t.x - c.x, dy = t.y - c.y;
        const Fixed reach = e->range + c.radius + t.radius;
        static const bool kRangeOld = std::getenv("OMC_CAST_RANGE_REFUSE_OLD") != nullptr;
        static const bool kBurrowCastOld = std::getenv("OMC_BURROW_CAST_OLD") != nullptr;
        const bool walks = !kRangeOld && (c.burrowed ? !kBurrowCastOld && c.can_burrow_move
                                                     : c.speed.raw() > 0 || (c.flying && c.speed_air.raw() > 0));
        if (!walks && dx * dx + dy * dy > reach * reach) return false;
        static const bool no_pool = [] { const char* v = std::getenv("OMC_NO_CHARGE_POOL"); return v && v[0] == '1'; }();
        const data::ChargeSpec ch = no_pool ? data::ChargeSpec{} : data::ability_cost_charge(*cat_, abil_id);
        const bool pooled = ch.found && ch.location == "Player" && ch.count_max > 0.0;
        const int32_t use = pooled ? std::max<int32_t>(1, int32_t(ch.count_use)) : 0;
        auto ticks = [](double s) { return int(s * double(sim::World::kTicksPerSecond) + 0.5); };
        const std::string link = ch.link.empty() ? abil_id : ch.link;
        const int32_t start = ch.count_start > 0.0 ? int32_t(ch.count_start) : int32_t(ch.count_max);
        if (pooled && world.charge_pool_count(c.player, link, start, int32_t(ch.count_max), ticks(ch.time_start),
                                              ticks(ch.time_use)) < use)
            return false;
        static const bool kTransientOld = std::getenv("OMC_CAST_TRANSIENT_OLD") != nullptr;
        std::vector<sim::Order> resume;
        static const bool kPreferredOld = std::getenv("OMC_TRANSIENT_PREFERRED_OLD") != nullptr;
        if (!kTransientOld && !queued &&
            (ability_flag(abil_id, "Transient") || (!kPreferredOld && ability_flag(abil_id, "TransientPreferred"))))
            resume = c.orders;
        if (!sim::AbilitySystem::cost_at_order()) {
            sim::CastCost pay = order_cost(world, caster_id, e->slot, abil_id);
            if (pooled) {
                pay.charge = world.cast_charge_spec(link, start, int32_t(ch.count_max), ticks(ch.time_start), ticks(ch.time_use));
                pay.charge_use = use;
            }
            if (!abils_.try_cast(world, caster_id, e->slot, target_id, queued, &pay)) return false;
            resume_after_transient(world, caster_id, resume);
            return true;
        }
        if (!abils_.try_cast(world, caster_id, e->slot, target_id, queued)) return false;
        resume_after_transient(world, caster_id, resume);
        refold_cooldown(world, caster_id, e->slot, abil_id);
        if (pooled)
            world.charge_pool_take(c.player, link, start, int32_t(ch.count_max), ticks(ch.time_start), ticks(ch.time_use), use);
        return true;
    }

    bool cast_now_point(sim::World& world, std::uint32_t caster_id, const std::string& abil_id, Fixed px,
                        Fixed py, bool queued = false) {
        const Entry* e = ensure_booked(world, caster_id, abil_id);
        if (!e) return false;
        if (caster_id >= world.units().size()) return false;
        const sim::Unit& c = world.units()[caster_id];
        if (!c.alive) return false;
        if (!button_allows(caster_id, *e)) return false;
        bool walk_point = false;
        if (e->requires_creep) {
            if (!world.creep().is_creep(px, py)) return false;
        } else if (e->range.raw() > 0) {
            const Fixed dx = px - c.x, dy = py - c.y;
            const Fixed reach = e->range + c.radius;
            static const bool kRangeOldPt = std::getenv("OMC_CAST_RANGE_REFUSE_OLD") != nullptr;
            static const bool kBurrowCastOldPt = std::getenv("OMC_BURROW_CAST_OLD") != nullptr;
            const bool walks_pt = !kRangeOldPt && (c.burrowed ? !kBurrowCastOldPt && c.can_burrow_move
                                                              : c.speed.raw() > 0 || (c.flying && c.speed_air.raw() > 0));
            if (dx * dx + dy * dy > reach * reach) {
                if (!walks_pt) return false;
                walk_point = true;
            } else if (queued && walks_pt) {
                walk_point = true;
            }
        }
        static const bool no_pool = [] { const char* v = std::getenv("OMC_NO_CHARGE_POOL"); return v && v[0] == '1'; }();
        const data::ChargeSpec ch = no_pool ? data::ChargeSpec{} : data::ability_cost_charge(*cat_, abil_id);
        const bool pooled = ch.found && ch.location == "Player" && ch.count_max > 0.0;
        const int32_t use = pooled ? std::max<int32_t>(1, int32_t(ch.count_use)) : 0;
        auto ticks = [](double s) { return int(s * double(sim::World::kTicksPerSecond) + 0.5); };
        const std::string link = ch.link.empty() ? abil_id : ch.link;
        const int32_t start = ch.count_start > 0.0 ? int32_t(ch.count_start) : int32_t(ch.count_max);
        if (pooled && world.charge_pool_count(c.player, link, start, int32_t(ch.count_max), ticks(ch.time_start),
                                              ticks(ch.time_use)) < use)
            return false;
        if (!sim::AbilitySystem::cost_at_order()) {
            sim::CastCost pay = order_cost(world, caster_id, e->slot, abil_id);
            if (pooled) {
                pay.charge = world.cast_charge_spec(link, start, int32_t(ch.count_max), ticks(ch.time_start), ticks(ch.time_use));
                pay.charge_use = use;
            }
            if (!abils_.try_cast_point(world, caster_id, e->slot, px, py, queued, &pay)) return false;
            if (walk_point && !world.units()[caster_id].orders.empty() &&
                world.units()[caster_id].orders.back().type == sim::OrderType::Cast)
                world.unit(caster_id).orders.back().walk_in = true;
            return true;
        }
        if (!abils_.try_cast_point(world, caster_id, e->slot, px, py, queued)) return false;
        refold_cooldown(world, caster_id, e->slot, abil_id);
        if (walk_point && !world.units()[caster_id].orders.empty() &&
            world.units()[caster_id].orders.back().type == sim::OrderType::Cast)
            world.unit(caster_id).orders.back().walk_in = true;
        if (pooled)
            world.charge_pool_take(c.player, link, start, int32_t(ch.count_max), ticks(ch.time_start), ticks(ch.time_use), use);
        return true;
    }

    sim::AbilitySystem& system() { return abils_; }

    const std::unordered_set<std::string>& reduced_abilities() const { return reduced_; }

private:
    static bool chain_report_old() {
        static const bool v = std::getenv("OMC_CHAIN_GAP_REPORT_OLD") != nullptr;
        return v;
    }
    void note_reduced(const std::string& abil, const std::optional<AbilityBuild>& b) {
        if (chain_report_old() || reduced_.count(abil)) return;
        const std::vector<std::string> gaps = b ? b->unbuilt : effect_tree_gaps(*cat_, abil);
        if (gaps.empty()) return;
        reduced_.insert(abil);
        std::fprintf(stderr, "ability %s %s; unbuilt parts of its effect chain:", abil.c_str(),
                     b ? "runs on the reduced flat build" : "has no build and cannot be cast");
        for (const std::string& g : gaps) std::fprintf(stderr, " [%s]", g.c_str());
        std::fputc('\n', stderr);
    }
    std::unordered_set<std::string> reduced_;

    struct Entry {
        std::string unit_id;
        int32_t slot = -1;
        Fixed range;
        std::uint32_t req_attr = 0;
        std::uint32_t exc_attr = 0;
        bool req_energy = false;
        bool point_cast = false;
        Fixed aoe_radius;
        bool self_cast = false;
        bool support = false;
        sim::HealVital heal_vital = sim::HealVital::Life;
        Fixed engage_range;
        sim::Fixed cooldown;
        std::string abil_id;
        bool autocast_default_on = false;
        std::vector<sim::VitalGate> autocast_caster_gates;
        std::vector<std::uint32_t> autocast_not_behaviors;
        bool requires_creep = false;
        bool requires_ground = false;
        bool requires_air = false;
        bool rel_authored = false;
        std::uint8_t exc_rel = 0;
        std::string calldown_unit;
        int32_t calldown_count = 1;
        bool requires_spawner = false;
        std::string button_req;
        bool instant_self = false;
        std::vector<sim::ValidatorOp> autocast_ops;
        std::vector<std::uint16_t> autocast_roots;
        AutoCastFilter autocast_filter;
    };

    struct GateScope {
        explicit GateScope(CastPolicy& p) : policy(p) {
            ++policy.gate_epoch_;
            policy.gate_open_ = true;
        }
        ~GateScope() { policy.gate_open_ = false; }
        GateScope(const GateScope&) = delete;
        GateScope& operator=(const GateScope&) = delete;
        CastPolicy& policy;
    };
    bool gate_renew() {
        ++gate_epoch_;
        return true;
    }

    bool button_allows(std::uint32_t caster, const Entry& e) const {
        return e.button_req.empty() || !button_gate_ || button_gate_(caster, e.button_req);
    }

    static bool autocast_caster_ok(const sim::Unit& u, const Entry& e) {
        for (const sim::VitalGate& g : e.autocast_caster_gates)
            if (!sim::vital_gate_passes(g, u)) return false;
        for (std::uint32_t tag : e.autocast_not_behaviors)
            for (const sim::BehaviorInstance& b : u.behaviors)
                if (b.src == tag) return false;
        return true;
    }

    static bool enemy_within(const sim::World& world, const sim::Unit& caster, Fixed range) {
        for (const sim::Unit& c : world.units()) {
            if (!c.alive || world.are_allied(c.player, caster.player) || c.player < 0) continue;
            const Fixed dx = c.x - caster.x, dy = c.y - caster.y;
            const Fixed reach = range + caster.radius + c.radius;
            if (dx * dx + dy * dy <= reach * reach) return true;
        }
        return false;
    }

    static bool autocast_filter_ok(const sim::World& world, const sim::Unit& caster, const sim::Unit& o, const AutoCastFilter& f) {
        if ((o.attributes & f.req_attr) != f.req_attr || (o.attributes & f.exc_attr) != 0) return false;
        const std::uint8_t plane = o.flying ? 2 : 1;
        if ((f.req_plane != 0 && (f.req_plane & plane) == 0) || (f.exc_plane & plane) != 0) return false;
        if (f.exc_constructing && o.constructing) return false;
        if (f.exc_invulnerable && world.is_invulnerable(o)) return false;
        if (f.visible && !world.are_allied(o.player, caster.player)) {
            if ((o.burrowed || o.cloaked_effective()) && !world.revealed_to(caster.player, o.id)) return false;
            if (!world.visible_to(caster.player, o)) return false;
        }
        return true;
    }

    static std::uint32_t wounded_ally(const sim::World& world, const sim::Unit& caster, Fixed range,
                                      sim::HealVital vital = sim::HealVital::Life, const Entry* e = nullptr) {
        std::uint32_t best = sim::kNoTarget;
        Fixed best_d2;
        for (const sim::Unit& o : world.units()) {
            if (!o.alive || o.id == caster.id || o.player != caster.player) continue;
            if (vital == sim::HealVital::Shields ? (o.shields_max.raw() <= 0 || o.shields >= o.shields_max)
                                                 : o.hp >= o.hp_max)
                continue;
            if (o.loaded) continue;
            const Fixed dx = o.x - caster.x, dy = o.y - caster.y;
            const Fixed reach = range + caster.radius + o.radius;
            const Fixed d2 = dx * dx + dy * dy;
            if (d2 > reach * reach) continue;
            if (best != sim::kNoTarget && d2 >= best_d2) continue;
            if (e) {
                if ((o.attributes & e->req_attr) != e->req_attr || (o.attributes & e->exc_attr) != 0) continue;
                if (!autocast_filter_ok(world, caster, o, e->autocast_filter)) continue;
                bool passes = true;
                for (const std::uint16_t r : e->autocast_roots)
                    if (!world.validators_pass(e->autocast_ops, r, caster.id, o.id)) { passes = false; break; }
                if (!passes) continue;
            }
            best = o.id;
            best_d2 = d2;
        }
        return best;
    }

    const std::vector<Entry>& autocast_entries(sim::World& world, const std::string& unit_id);

    Entry book_entry(sim::World& world, const std::string& unit_id, const AbilityBuild& b) {
        sim::AbilitySpec spec;
        spec.effect = register_ability(world, b);
        spec.energy_cost = b.energy_cost;
        spec.life_cost = b.life_cost;
        spec.cooldown = b.cooldown;
        spec.req_attr_mask = b.req_attr_mask;
        spec.exc_attr_mask = b.exc_attr_mask;
        spec.require_energy = b.require_energy;
        spec.require_energy_pool = b.require_energy_pool;
        spec.vital_gates = b.vital_gates;
        Entry e;
        e.unit_id = unit_id;
        e.slot = abils_.add(spec);
        e.range = b.def.range;
        e.req_attr = b.req_attr_mask;
        e.exc_attr = b.exc_attr_mask;
        e.req_energy = b.require_energy;
        e.requires_ground = b.requires_ground;
        e.requires_air = b.requires_air;
        e.cooldown = b.cooldown;
        if (!b.tree.empty() && b.tree_root >= 0 && b.tree_root < int32_t(b.tree.size()))
            e.heal_vital = b.tree[b.tree_root].heal_vital;
        return e;
    }

    const Entry* ensure_booked(sim::World& world, std::uint32_t caster_id, const std::string& abil_id) {
        if (caster_id >= world.units().size()) return nullptr;
        const std::string unit_id = world.units()[caster_id].catalog_id;
        return book_ability(world, unit_id, abil_id);
    }

    const Entry* book_ability(sim::World& world, const std::string& unit_id, const std::string& abil_id);

    bool best_point(const sim::World& world, const sim::Unit& caster, const Entry& e, Fixed& out_x,
                    Fixed& out_y) const {
        const auto& units = world.units();
        std::uint32_t best = sim::kNoTarget;
        int best_cov = 0;
        const Fixed r2 = e.aoe_radius * e.aoe_radius;
        for (const sim::Unit& c : units) {
            if (!c.alive || world.are_allied(c.player, caster.player) || c.player < 0) continue;
            const Fixed dx = c.x - caster.x, dy = c.y - caster.y;
            const Fixed reach = e.range + caster.radius + c.radius;
            if (dx * dx + dy * dy > reach * reach) continue;
            int cov = 0;
            for (const sim::Unit& o : units) {
                if (!o.alive || world.are_allied(o.player, caster.player) || o.player < 0) continue;
                const Fixed ex = o.x - c.x, ey = o.y - c.y;
                if (ex * ex + ey * ey <= r2) ++cov;
            }
            if (best == sim::kNoTarget || cov > best_cov) {
                best = c.id;
                best_cov = cov;
                out_x = c.x;
                out_y = c.y;
            }
        }
        return best != sim::kNoTarget;
    }

    std::uint32_t best_target(const sim::World& world, const sim::Unit& caster, const Entry& e) const {
        std::uint32_t best = sim::kNoTarget;
        Fixed best_d2;
        const auto& units = world.units();
        for (const sim::Unit& o : units) {
            if (!o.alive || world.are_allied(o.player, caster.player) || o.player < 0) continue;
            if (o.loaded) continue;
            if ((o.attributes & e.req_attr) != e.req_attr) continue;
            if (o.attributes & e.exc_attr) continue;
            if (e.req_energy && o.energy.raw() <= 0) continue;
            const Fixed dx = o.x - caster.x, dy = o.y - caster.y;
            const Fixed d2 = dx * dx + dy * dy;
            const Fixed reach = e.range + caster.radius + o.radius;
            if (d2 > reach * reach) continue;
            if (best != sim::kNoTarget && d2 >= best_d2) continue;
            bool passes = true;
            for (const std::uint16_t r : e.autocast_roots)
                if (!world.validators_pass(e.autocast_ops, r, caster.id, o.id)) { passes = false; break; }
            if (!passes) continue;
            if (!autocast_filter_ok(world, caster, o, e.autocast_filter)) continue;
            best = o.id;
            best_d2 = d2;
        }
        return best;
    }

    const data::Catalog* cat_;
    ButtonGate button_gate_;
    std::uint64_t gate_epoch_ = 0;
    bool gate_open_ = false;
    CooldownFold cd_fold_;
    BookListener book_listener_;
    sim::AbilitySystem abils_;
    std::unordered_map<std::string, Entry> ondemand_;
    std::unordered_map<int32_t, std::string> effect_abil_;
    std::vector<Entry> entries_;
    std::unordered_map<std::string, std::vector<Entry>> autocast_cache_;
    std::unordered_map<std::string, bool> autocast_toggle_;
    mutable std::unordered_map<std::string, bool> flag_cache_;
    static std::string toggle_key(std::uint32_t unit, const std::string& abil) {
        return std::to_string(unit) + "|" + abil;
    }
};

}
