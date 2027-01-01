#pragma once

#include <algorithm>
#include <cstdio>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "omc/app/ability_upgrades.hpp"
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
    friend struct MatchBytes;
public:
    using Fixed = sim::Fixed;

    explicit CastPolicy(const data::Catalog& cat) : cat_(&cat) {}

    void set_upgrades(const data::UpgradeCatalog* upgrades) { upgrades_.set_upgrades(upgrades); }
    const data::UpgradeCatalog* upgrades() const { return upgrades_.upgrades(); }
    const data::Catalog& catalog_of(const sim::World& world, std::int32_t player, const std::string& abil_id) const;
    std::int32_t cast_variant(sim::World& world, const sim::Unit& caster, std::int32_t effect);

    using CooldownFold = std::function<Fixed(std::int32_t player, const std::string& abil_id, Fixed base)>;
    void set_cooldown_fold(CooldownFold f) { cd_fold_ = std::move(f); }
    using ButtonGate = std::function<bool(std::uint32_t caster, const std::string& requirement)>;
    using ButtonReader = std::function<std::string(std::uint32_t caster, const std::string& abil, const std::string& command, const std::string& requirement)>;
    void set_button_reader(ButtonReader f) { button_reader_ = std::move(f); }
    void set_button_gate(ButtonGate f) { button_gate_ = std::move(f); }
    using CommandGate = std::function<bool(std::uint32_t caster, const std::string& abil_id, const std::string& command)>;
    using CastListener = std::function<void(std::uint32_t caster, const std::string& abil_id, Fixed x, Fixed y)>;
    void set_cast_listener(CastListener f) { cast_listener_ = std::move(f); }
    void announce(const sim::World& world, std::uint32_t caster, const std::string& abil_id, std::uint32_t target) const {
        const sim::Unit& at = world.units()[target < world.units().size() ? target : caster];
        if (cast_listener_) cast_listener_(caster, abil_id, at.x, at.y);
    }
    void announce_point(std::uint32_t caster, const std::string& abil_id, Fixed x, Fixed y) const {
        if (cast_listener_) cast_listener_(caster, abil_id, x, y);
    }
    using ToggleCaster = std::function<bool(std::uint32_t caster, const std::string& abil_id)>;
    void set_toggle_caster(ToggleCaster f) { toggle_caster_ = std::move(f); }
    void set_command_gate(CommandGate f) { command_gate_ = std::move(f); }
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

    struct ChargeNeed {
        sim::CastChargeSpec spec;
        int32_t use = 0;
    };
    struct ChargeShape {
        ChargeNeed need;
        bool per_unit = false;
    };
    ChargeShape read_charge(const sim::World& world, const std::string& abil_id, const data::Catalog& cat) const;
    ChargeNeed charge_need(const sim::World& world, std::uint32_t caster_id, const std::string& abil_id) const;
    static bool charges_ready(const sim::World& world, std::int32_t player, const ChargeNeed& need);
    static void add_charge(sim::World& world, const ChargeNeed& need, sim::CastCost& pay);
    static void take_charge(sim::World& world, std::int32_t player, const ChargeNeed& need);
    bool autocast_charged(const sim::World& world, std::uint32_t caster_id, const std::string& abil_id) const;

    std::string computer_requirement(const std::string& abil_id) const;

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
        Entry e = computer_entry(world, unit_id, abil_id, *b);
        e.support = true;
        e.button_req = computer_requirement(abil_id);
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

    float unused_fraction(const sim::World& world, std::uint32_t caster_id, const std::string& abil_id) const;
    float cooldown_fraction(const sim::World& world, std::uint32_t caster_id,
                            const std::string& abil_id) const {
        if (caster_id >= world.units().size() || abil_id.empty()) return 0.0f;
        const std::string& unit_id = world.units()[caster_id].catalog_id;
        if (unit_id.empty()) return 0.0f;
        auto it = ondemand_.find(unit_id + '\x1f' + abil_id);
        if (it == ondemand_.end()) return unused_fraction(world, caster_id, abil_id);
        const Entry& e = it->second;
        if (e.slot < 0 || e.cooldown.raw() <= 0) return 0.0f;
        const sim::Fixed left = abils_.cooldown_left(world, caster_id, e.slot);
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
                if (e.repair) {
                    if (start_repair(world, ci, e)) { ++casts; break; }
                    continue;
                }
                if (e.toggle) {
                    if (toggle_caster_ && best_target(world, u, e) != sim::kNoTarget && button_allows(ci, e) && toggle_caster_(ci, e.abil_id)) ++casts;
                    continue;
                }
                if (!abils_.ready(world, ci, e.slot)) continue;
                if (!autocast_caster_ok(u, e) || (e.charged && !autocast_charged(world, ci, e.abil_id))) continue;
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
                sim::CastCost ac_cost = order_cost(world, ci, e.slot, e.abil_id);
                const ChargeNeed need = !e.charged ? ChargeNeed{} : charge_need(world, ci, e.abil_id);
                add_charge(world, need, ac_cost);
                if (gate_renew() && abils_.try_cast(world, ci, e.slot, order_tgt, false,
                                    sim::AbilitySystem::cost_at_order() ? nullptr : &ac_cost)) {
                    refold_cooldown(world, ci, e.slot, e.abil_id);
                    if (sim::AbilitySystem::cost_at_order()) take_charge(world, u.player, need);
                    if (has_resume) world.issue(ci, resume,  true,  false);
                    announce(world, ci, e.abil_id, order_tgt);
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
            if (e.repair) {
                if (repair_target(world, u, e) != sim::kNoTarget) return true;
                continue;
            }
            if (!abils_.ready(world, ci, e.slot) || !autocast_caster_ok(u, e) || (e.charged && !autocast_charged(world, ci, e.abil_id))) continue;
            const std::uint32_t tgt = e.support ? wounded_ally(world, u, e.engage_range, e.heal_vital, &e) : best_target(world, u, e);
            if (tgt == sim::kNoTarget || !abils_.castable(world, ci, e.slot, e.instant_self ? ci : tgt)) continue;
            if (button_allows(ci, e)) return true;
        }
        return false;
    }

    bool autocast_holds(const sim::World& world, std::uint32_t ci) const {
        if (ci >= world.units().size()) return false;
        const sim::Unit& u = world.units()[ci];
        const auto it = u.catalog_id.empty() ? autocast_cache_.end() : autocast_cache_.find(autocast_key(u));
        if (it == autocast_cache_.end()) return false;
        for (const Entry& e : it->second)
            if (e.acquire_attackers && autocast_on(ci, e.abil_id, e.autocast_default_on) && attacker_within(world, u, e.engage_range)) return true;
        return false;
    }

    struct Choice {
        std::string ability;
        std::uint32_t target = sim::kNoTarget;
        bool at_point = false;
        Fixed x, y;
    };
    std::optional<Choice> choose(sim::World& world, std::uint32_t caster);

    int run(sim::World& world, int player) {
        const GateScope scope(*this);
        int casts = 0;
        const auto& units = world.units();
        for (std::uint32_t ci = 0; ci < units.size(); ++ci) {
            const sim::Unit& u = units[ci];
            if (!u.alive || u.player != player || u.catalog_id.empty()) continue;
            if (pending_cast(world, ci)) continue;
            if (!OMC_ENV_ONCE("OMC_AI_REDIRECT_OLD")) {
                if (u.loaded) continue;
                if (u.cargo_space > 0 && pass_on(world, ci)) {
                    ++casts;
                    continue;
                }
            }
            for (const Entry& e : entries_) {
                if (e.unit_id != u.catalog_id) continue;
                if (!abils_.ready(world, ci, e.slot)) continue;
                if (!button_allows(ci, e)) continue;
                if (!calldown_stocked(world, u.player, e)) continue;
                if (e.charged && !autocast_charged(world, ci, e.abil_id)) continue;
                bool cast = false;
                if (e.self_cast) {
                    cast = enemy_within(world, u, e.engage_range) && gate_renew() && computer_cast(world, ci, e, ci);
                } else if (e.support) {
                    const std::uint32_t tgt = wounded_ally(world, u, e.engage_range, e.heal_vital, target_rules_old() ? nullptr : &e);
                    cast = tgt != sim::kNoTarget && gate_renew() && computer_cast(world, ci, e, tgt);
                } else if (e.point_cast) {
                    Fixed px, py;
                    cast = best_point(world, u, e, px, py) && gate_renew() &&
                           computer_cast_point(world, ci, e, px, py);
                } else {
                    const std::uint32_t tgt = best_target(world, u, e);
                    cast = tgt != sim::kNoTarget && gate_renew() && computer_cast(world, ci, e, tgt);
                }
                if (cast) {
                    ++casts;
                    break;
                }
            }
        }
        return casts;
    }

    bool pass_on(sim::World& world, std::uint32_t carrier);

    static void resume_after_transient(sim::World& world, std::uint32_t caster_id, const std::vector<sim::Order>& resume) {
        if (resume.empty()) return;
        std::vector<sim::Order>& now = world.unit(caster_id).orders;
        if (now.size() != 1 || now.front().type != sim::OrderType::Cast) return;
        for (const sim::Order& o : resume)
            if (o.type != sim::OrderType::Cast) now.push_back(o);
    }

    const char* lacks(const sim::World& world, std::uint32_t caster_id, const std::string& abil_id) const;
    std::string why_not(const sim::World& world, std::uint32_t caster_id, const std::string& abil_id, std::uint32_t target_id, bool has_point,
                        Fixed px, Fixed py) const;

    bool cast_now(sim::World& world, std::uint32_t caster_id, const std::string& abil_id,
                  std::uint32_t target_id, bool queued = false, bool by_script = false) {
        const Entry* e = ensure_booked(world, caster_id, abil_id);
        if (!e) return false;
        if (caster_id >= world.units().size() || target_id >= world.units().size()) return false;
        const sim::Unit& c = world.units()[caster_id];
        const sim::Unit& t = world.units()[target_id];
        if (!c.alive || !t.alive) return false;
        if (!button_allows(caster_id, *e) || !calldown_stocked(world, c.player, *e)) return false;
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
        if (!autocast_filter_ok(world, c, t, e->target_filter)) return false;
        if (!target_seen(world, c, t, abil_id, by_script)) return false;
        if (caster_id != target_id && too_near(c, t.x, t.y, t.radius, *e, queued)) return false;
        const Fixed dx = t.x - c.x, dy = t.y - c.y;
        const Fixed reach = e->range + c.radius + t.radius;
        static const bool kRangeOld = std::getenv("OMC_CAST_RANGE_REFUSE_OLD") != nullptr;
        static const bool kBurrowCastOld = std::getenv("OMC_BURROW_CAST_OLD") != nullptr;
        const bool walks = !kRangeOld && (c.burrowed ? !kBurrowCastOld && c.can_burrow_move
                                                     : c.speed.raw() > 0 || (c.flying && c.speed_air.raw() > 0));
        if (!walks && dx * dx + dy * dy > reach * reach) return false;
        const ChargeNeed need = charge_need(world, caster_id, abil_id);
        if (!charges_ready(world, c.player, need)) return false;
        static const bool kTransientOld = std::getenv("OMC_CAST_TRANSIENT_OLD") != nullptr;
        std::vector<sim::Order> resume;
        static const bool kPreferredOld = std::getenv("OMC_TRANSIENT_PREFERRED_OLD") != nullptr;
        if (!kTransientOld && !queued &&
            (ability_flag(abil_id, "Transient") || (!kPreferredOld && ability_flag(abil_id, "TransientPreferred"))))
            resume = c.orders;
        if (!sim::AbilitySystem::cost_at_order()) {
            sim::CastCost pay = order_cost(world, caster_id, e->slot, abil_id);
            add_charge(world, need, pay);
            if (!abils_.try_cast(world, caster_id, e->slot, target_id, queued, &pay, by_script)) return false;
            resume_after_transient(world, caster_id, resume);
            return true;
        }
        if (!abils_.try_cast(world, caster_id, e->slot, target_id, queued, nullptr, by_script)) return false;
        resume_after_transient(world, caster_id, resume);
        refold_cooldown(world, caster_id, e->slot, abil_id);
        take_charge(world, c.player, need);
        return true;
    }

    bool cast_now_point(sim::World& world, std::uint32_t caster_id, const std::string& abil_id, Fixed px,
                        Fixed py, bool queued = false, bool by_script = false) {
        const Entry* e = ensure_booked(world, caster_id, abil_id);
        if (!e) return false;
        if (caster_id >= world.units().size()) return false;
        const sim::Unit& c = world.units()[caster_id];
        if (!c.alive) return false;
        if (!button_allows(caster_id, *e) || !calldown_stocked(world, c.player, *e)) return false;
        bool walk_point = false;
        if (too_near(c, px, py, Fixed(), *e, queued)) return false;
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
        const ChargeNeed need = charge_need(world, caster_id, abil_id);
        if (!charges_ready(world, c.player, need)) return false;
        if (!sim::AbilitySystem::cost_at_order()) {
            sim::CastCost pay = order_cost(world, caster_id, e->slot, abil_id);
            add_charge(world, need, pay);
            if (!abils_.try_cast_point(world, caster_id, e->slot, px, py, queued, &pay, by_script)) return false;
            if (walk_point && !world.units()[caster_id].orders.empty() &&
                world.units()[caster_id].orders.back().type == sim::OrderType::Cast)
                world.unit(caster_id).orders.back().walk_in = true;
            return true;
        }
        if (!abils_.try_cast_point(world, caster_id, e->slot, px, py, queued, nullptr, by_script)) return false;
        refold_cooldown(world, caster_id, e->slot, abil_id);
        if (walk_point && !world.units()[caster_id].orders.empty() &&
            world.units()[caster_id].orders.back().type == sim::OrderType::Cast)
            world.unit(caster_id).orders.back().walk_in = true;
        take_charge(world, c.player, need);
        return true;
    }

    sim::AbilitySystem& system() { return abils_; }

    void list_gaps();

    const std::unordered_set<std::string>& reduced_abilities() const { return reduced_; }

private:
    static bool chain_report_old() {
        static const bool v = std::getenv("OMC_CHAIN_GAP_REPORT_OLD") != nullptr;
        return v;
    }
    void note_reduced(const std::string& abil, const std::optional<AbilityBuild>& b) {
        if (!chain_report_old() && looked_.insert(abil).second) print_gaps(abil, b.has_value());
    }
    mutable std::unordered_map<std::string, ChargeShape> charge_shapes_;
    mutable std::size_t charge_kinds_ = 0;
    void print_gaps(const std::string& abil, bool built);
    std::unordered_set<std::string> reduced_, looked_, printed_;

    struct Entry {
        std::string unit_id;
        int32_t slot = -1;
        Fixed range, nearest;
        std::uint32_t req_attr = 0;
        std::uint32_t exc_attr = 0;
        bool req_energy = false;
        bool point_cast = false;
        Fixed aoe_radius;
        bool aoe_spares_buildings = false;
        bool self_cast = false;
        bool support = false;
        bool acquire_attackers = false;
        bool helps_allies = false;
        bool repair = false;
        bool charged = false;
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
        bool toggle = false;
        std::vector<sim::ValidatorOp> autocast_ops;
        std::vector<std::uint16_t> autocast_roots;
        AutoCastFilter autocast_filter, target_filter;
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

    static bool calldown_stocked(const sim::World& world, std::int32_t player, const Entry& e) {
        if (e.calldown_unit.empty()) return true;
        return std::count_if(world.units().begin(), world.units().end(), [&](const sim::Unit& s) {
                   return s.alive && s.player == player && s.catalog_id == e.calldown_unit;
               }) >= e.calldown_count;
    }

    bool button_allows(std::uint32_t caster, const Entry& e) const {
        static const bool kOneCommandOld = std::getenv("OMC_TOGGLE_COMMAND_OLD") != nullptr;
        const std::string command = e.toggle && !kOneCommandOld ? "On" : "Execute";
        if (command_gate_ && !e.abil_id.empty() && !command_gate_(caster, e.abil_id, command)) return false;
        if (!button_gate_) return true;
        const std::string needs = button_reader_ ? button_reader_(caster, e.abil_id, command, e.button_req) : e.button_req;
        return needs.empty() || button_gate_(caster, needs);
    }

    static bool autocast_caster_ok(const sim::Unit& u, const Entry& e) {
        for (const sim::VitalGate& g : e.autocast_caster_gates)
            if (!sim::vital_gate_passes(g, u)) return false;
        for (std::uint32_t tag : e.autocast_not_behaviors)
            for (const sim::BehaviorInstance& b : u.behaviors)
                if (b.src == tag) return false;
        return true;
    }

    static bool too_near(const sim::Unit& caster, Fixed x, Fixed y, Fixed radius, const Entry& e, bool queued = false) {
        const bool leaves = queued && (caster.burrowed ? caster.can_burrow_move : caster.speed.raw() > 0 || caster.speed_air.raw() > 0);
        if (e.nearest.raw() <= 0 || leaves) return false;
        const Fixed dx = x - caster.x, dy = y - caster.y, least = e.nearest + caster.radius + radius;
        return dx * dx + dy * dy < least * least;
    }

    static bool out_of_aim(const sim::Unit& u) {
        static const bool kOld = std::getenv("OMC_AUTOCAST_SCRIPT_MARK_OLD") != nullptr;
        return kOld ? u.no_aim : u.no_target();
    }

    static bool enemy_within(const sim::World& world, const sim::Unit& caster, Fixed range, bool seen = false, bool no_buildings = false) {
        for (const sim::Unit& c : world.units()) {
            if (!c.alive || world.are_allied(c.player, caster.player) || c.player < 0 || out_of_aim(c)) continue;
            const Fixed dx = c.x - caster.x, dy = c.y - caster.y;
            const Fixed reach = range + caster.radius + c.radius;
            if (seen && (c.loaded || !point_seen(world, caster, c) || (no_buildings && (c.attributes & sim::kAttrStructure)))) continue;
            if (dx * dx + dy * dy <= reach * reach) return true;
        }
        return false;
    }

    static bool attacker_within(const sim::World& world, const sim::Unit& caster, Fixed range) {
        for (const sim::Unit& o : world.units()) {
            if (!o.alive || o.loaded || o.player < 0 || world.are_allied(o.player, caster.player) || (o.wpn_damage.raw() <= 0 && o.wpn2_damage.raw() <= 0)) continue;
            const Fixed dx = o.x - caster.x, dy = o.y - caster.y, reach = range + caster.radius + o.radius;
            if (dx * dx + dy * dy <= reach * reach && world.visible_to(caster.player, o)) return true;
        }
        return false;
    }

    bool target_seen(const sim::World& world, const sim::Unit& caster, const sim::Unit& t, const std::string& abil_id, bool by_script) const;

    static bool target_rules_old() {
        static const bool kOld = std::getenv("OMC_AI_TARGET_RULES_OLD") != nullptr;
        return kOld;
    }
    static bool target_allowed(const sim::World& world, const sim::Unit& caster, const sim::Unit& o, const Entry& e) {
        if (target_rules_old()) return true;
        const std::uint8_t rel = o.id == caster.id                         ? sim::kAffilSelf
                                 : sim::World::is_neutral(o.player)        ? sim::kAffilNeutral
                                 : o.player == caster.player               ? sim::kAffilPlayer
                                 : world.are_allied(o.player, caster.player) ? sim::kAffilAlly
                                                                           : sim::kAffilEnemy;
        if ((e.rel_authored && (e.exc_rel & rel)) || (e.requires_ground && o.flying) || (e.requires_air && !o.flying)) return false;
        return autocast_filter_ok(world, caster, o, e.target_filter);
    }

    static bool autocast_filter_ok(const sim::World& world, const sim::Unit& caster, const sim::Unit& o, const AutoCastFilter& f) {
        if (out_of_aim(o) && o.id != caster.id) return false;
        if ((o.attributes & f.req_attr) != f.req_attr || (o.attributes & f.exc_attr) != 0) return false;
        const std::uint8_t plane = o.flying ? 2 : 1;
        if ((f.req_plane != 0 && (f.req_plane & plane) == 0) || (f.exc_plane & plane) != 0) return false;
        if ((f.exc_constructing && o.constructing) || (f.req_destructible && !o.destructible)) return false;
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
            if (!o.alive || o.id == caster.id) continue;
            if (o.player != caster.player && !(e && e->helps_allies && !sim::World::is_neutral(o.player) && world.are_allied(o.player, caster.player))) continue;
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
                if (!autocast_filter_ok(world, caster, o, e->autocast_filter) || !target_allowed(world, caster, o, *e)) continue;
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
    const std::vector<Entry>& choice_entries(sim::World& world, const std::string& unit_id);

    static std::uint32_t repair_target(const sim::World& world, const sim::Unit& worker, const Entry& e);
    static Entry repair_entry(const data::Catalog& cat, const std::string& unit_id, const std::string& abil);
    static bool start_repair(sim::World& world, std::uint32_t worker, const Entry& e);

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
        e.nearest = b.nearest;
        if (!b.tree.empty() && b.tree_root >= 0 && b.tree_root < int32_t(b.tree.size()))
            e.heal_vital = b.tree[b.tree_root].heal_vital;
        return e;
    }

    Entry computer_entry(sim::World& world, const std::string& unit_id, const std::string& abil_id, const AbilityBuild& shape);
    bool computer_cast(sim::World& world, std::uint32_t caster, const Entry& e, std::uint32_t target);
    bool computer_cast_point(sim::World& world, std::uint32_t caster, const Entry& e, Fixed px, Fixed py);

    const Entry* ensure_booked(sim::World& world, std::uint32_t caster_id, const std::string& abil_id) {
        if (caster_id >= world.units().size()) return nullptr;
        const std::string unit_id = world.units()[caster_id].catalog_id;
        const Entry* base = book_ability(world, unit_id, abil_id);
        const Variant* own = base ? variant(world, world.units()[caster_id], abil_id) : nullptr;
        return own ? &own->entry : base;
    }

    bool flat_shape(const data::Catalog& cat, const std::string& abil_id, const std::string& writes);
    std::unordered_map<std::string, bool> flat_shapes_;
    struct Variant {
        std::int32_t effect = -1;
        Entry entry;
    };
    const Variant* variant(sim::World& world, const sim::Unit& caster, const std::string& abil_id);
    std::optional<AbilityBuild> build_ability(sim::World& world, const data::Catalog& cat, const std::string& unit_id, const std::string& abil_id);

    const Entry* book_ability(sim::World& world, const std::string& unit_id, const std::string& abil_id);

    static bool point_seen(const sim::World& world, const sim::Unit& caster, const sim::Unit& o) {
        AutoCastFilter seen;
        seen.visible = true;
        return autocast_filter_ok(world, caster, o, seen);
    }

    bool best_point(const sim::World& world, const sim::Unit& caster, const Entry& e, Fixed& out_x,
                    Fixed& out_y) const {
        const auto& units = world.units();
        std::uint32_t best = sim::kNoTarget;
        int best_cov = 0;
        const Fixed r2 = e.aoe_radius * e.aoe_radius;
        for (const sim::Unit& c : units) {
            if (!c.alive || world.are_allied(c.player, caster.player) || c.player < 0) continue;
            if (!target_rules_old() && (c.loaded || !point_seen(world, caster, c))) continue;
            if (e.aoe_spares_buildings && (c.attributes & sim::kAttrStructure)) continue;
            const Fixed dx = c.x - caster.x, dy = c.y - caster.y;
            const Fixed reach = e.range + caster.radius + c.radius;
            if (dx * dx + dy * dy > reach * reach || too_near(caster, c.x, c.y, Fixed(), e)) continue;
            int cov = 0;
            for (const sim::Unit& o : units) {
                if (!o.alive || world.are_allied(o.player, caster.player) || o.player < 0) continue;
                if (e.aoe_spares_buildings && (o.loaded || (o.attributes & sim::kAttrStructure))) continue;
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
            if (o.loaded || too_near(caster, o.x, o.y, o.radius, e)) continue;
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
            if (!autocast_filter_ok(world, caster, o, e.autocast_filter) || !target_allowed(world, caster, o, e)) continue;
            best = o.id;
            best_d2 = d2;
        }
        return best;
    }

    const data::Catalog* cat_;
    ButtonGate button_gate_;
    CommandGate command_gate_;
    ToggleCaster toggle_caster_;
    CastListener cast_listener_;
    ButtonReader button_reader_;
    std::uint64_t gate_epoch_ = 0;
    bool gate_open_ = false;
    CooldownFold cd_fold_;
    BookListener book_listener_;
    sim::AbilitySystem abils_;
    std::unordered_map<std::string, Entry> ondemand_;
    std::unordered_map<int32_t, std::string> effect_abil_;
    AbilityUpgrades upgrades_;
    std::unordered_map<std::string, Variant> variants_;
    std::vector<Entry> entries_;
    std::unordered_map<std::string, std::vector<Entry>> autocast_cache_, choice_cache_;
    std::unordered_map<std::string, bool> autocast_toggle_;
    mutable std::unordered_map<std::string, bool> flag_cache_;
    static std::string toggle_key(std::uint32_t unit, const std::string& abil) {
        return std::to_string(unit) + "|" + abil;
    }
};

}
