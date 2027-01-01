#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "omc/sim/behavior_senses.hpp"
#include "omc/sim/creep.hpp"
#include "omc/sim/death_reveal.hpp"
#include "omc/core/fixed.hpp"
#include "omc/sim/nav.hpp"
#include "omc/sim/range_sq.hpp"
#include "omc/sim/rng.hpp"
#include "omc/sim/scan_sweep.hpp"
#include "omc/sim/spatial_grid.hpp"
#include "omc/core/terrain_map.hpp"
#include "omc/sim/tick.hpp"
#include "omc/sim/types.hpp"
#include "omc/sim/weapon.hpp"
#include "omc/sim/world_state.hpp"

namespace omc::sim {

bool in_board_reach(const Unit& transport, const Unit& unit);
bool touches_body(const NavGrid& grid, const Unit& unit, const Unit& body);
bool within_reach(const NavGrid& grid, const Unit& unit, const Unit& body, Fixed reach);

class World {
    friend struct WorldProbe; friend struct ScriptAccess; friend struct DeadFootprints; friend struct DamageTap; friend struct RuleAccess; friend struct SetDown; friend struct StateBytes;
public:
    struct ShotView {
        std::uint32_t attacker = 0, target = 0;
        Fixed x, y;
        std::uint8_t slot = 0;
        Fixed progress;
        Fixed launch_x, launch_y, speed;
    };
    std::vector<ShotView> shots_in_flight() const;
    using HitEvent = sim::HitEvent;
    using TapOrder = sim::TapOrder;
    using TapDeath = sim::TapDeath;
    using TapCast = sim::TapCast;
    void set_event_tap(bool on) { events_.event_tap = on; }
    bool event_tap() const { return events_.event_tap; }
    void set_smart_board(bool on) { rules_.smart_board = on; }
    std::size_t tap_orders_of(uint32_t id) const { return events_.tap_orders_of(id); }
    std::vector<TapOrder> take_tap_orders() { return EventLog::take(events_.tap_orders); }
    std::vector<HitEvent> take_tap_hits() { return EventLog::take(events_.tap_hits); }
    std::vector<TapDeath> take_tap_deaths() { return EventLog::take(events_.tap_deaths); }
    std::vector<TapCreated> take_tap_creations() { return EventLog::take(events_.tap_creations); }
    std::vector<TapCast> take_tap_casts() { return EventLog::take(events_.tap_casts); }
    std::vector<HitEvent> take_hit_events() { return EventLog::take(events_.hit_log); }
    using LaunchEvent = sim::LaunchEvent;
    std::vector<LaunchEvent> take_launch_events() { return EventLog::take(events_.launch_log); }
    using ResourceEmptyEvent = sim::ResourceEmptyEvent;
    std::vector<ResourceEmptyEvent> take_resource_empty_events() { return EventLog::take(events_.resource_empty_log); }
    static constexpr int kTicksPerSecond = sim::kTicksPerSecond;
    static Fixed dt() { return Fixed::from_ratio(1, kTicksPerSecond); }

    explicit World(uint64_t seed = 1) : rng_(seed), seed_(seed) {}
    uint64_t seed() const { return seed_; }

    uint32_t add_unit(Unit u);

    void set_order_sink(OrderSink* s) { order_sink_ = s; }
    void set_train_sink(TrainSink* s) { train_sink_ = s; }
    void set_stat_sink(StatSink* s) { stat_sink_ = s; }

    static bool is_movement_order(OrderType t) {
        return t == OrderType::Move || t == OrderType::AttackMove || t == OrderType::Attack ||
               t == OrderType::HoldPosition || t == OrderType::Patrol;
    }

    bool attack_suppressed(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.suppress_attack && !innate_switched_off(b)) return true;
        return false;
    }
    bool validator_passes(const std::vector<ValidatorOp>& ops, std::uint16_t i, const EffectContext& ctx,
                          bool no_unit_passes = true) const;
    bool validator_passes_ext(const std::vector<ValidatorOp>& ops, const ValidatorOp& v, const EffectContext& ctx,
                              bool no_unit_passes) const;
    bool point_visible_to(int32_t player, Fixed x, Fixed y) const;
    using EffectFieldFold = sim::EffectFieldFold;
    void set_effect_field_fold(EffectFieldFold fold, std::unordered_set<std::uint32_t> tags) {
        rules_.effect_fold = std::move(fold);
        rules_.effect_fold_tags = std::move(tags);
    }
    Fixed effect_field(int32_t player, std::uint32_t tag, std::uint8_t field, std::uint8_t index, Fixed base) const {
        if (!rules_.effect_fold || player < 0 || tag == 0 || (!rules_.effect_fold_tags.count(tag) && !production_.written_tags.count(tag))) return base;
        return rules_.effect_fold(player, tag, field, index, base);
    }
    bool revealed_by_behavior(int32_t player, const Unit& target, bool by_detection = false) const;
    void update_toggled_creep();
    bool validators_pass(const std::vector<ValidatorOp>& ops, std::uint16_t root, std::uint32_t source, std::uint32_t target) const;
    static Fixed behavior_armor(const Unit& u, bool shield);
    bool abils_disabled(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.disable_abils && behavior_live(b)) return true;
        return false;
    }
    static bool not_drawn(const Unit& u) {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.no_draw && !b.disabled && behavior_live(b)) return true;
        return false;
    }
    static bool aboard_unseeing(const Unit& u) {
        static const bool kOld = std::getenv("OMC_CARGO_SIGHT_OLD") != nullptr;
        return u.loaded && !kOld;
    }
    static bool out_of_area(const Unit& u) {
        static const bool kOld = std::getenv("OMC_AREA_LOADED_OLD") != nullptr;
        return u.loaded && !kOld;
    }
    static bool boarding_suppressed(const Unit& u) {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.suppress_passenger && behavior_live(b)) return true;
        return false;
    }
    static bool collision_suppressed(const Unit& u) {
        if (u.in_gas_structure) return true;
        if (u.loaded && default_cargo_hidden()) return true;
        for (const BehaviorInstance& b : u.behaviors)
            if (b.suppress_collision && behavior_live(b)) return true;
        return false;
    }
    static Fixed behavior_decel_mult(const Unit& u);
    static Fixed behavior_speed_bonus(const Unit& u, int which);
    static Fixed behavior_accel_mult(const Unit& u);
    using BehaviorUpgradeMod = sim::BehaviorUpgradeMod;
    void put_behavior_upgrade_mod(int32_t player, std::uint32_t beh_tag, const BehaviorUpgradeMod& m) {
        effect_state_.behavior_upgrade_mods[{player, beh_tag}] = m;
    }
    const BehaviorUpgradeMod* behavior_upgrade_mod(int32_t player, std::uint32_t beh_tag) const {
        auto it = effect_state_.behavior_upgrade_mods.find({player, beh_tag});
        return it == effect_state_.behavior_upgrade_mods.end() ? nullptr : &it->second;
    }
    static bool weapon_disabled(const Unit& u, std::uint32_t slot_tag);
    static Fixed behavior_speed_cap(const Unit& u);
    Fixed weapon_range_bonus(const Unit& u) const;
    Fixed ranged_range_bonus(const Unit& u) const;
    static bool detection_suppressed(const Unit& u) {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.no_detect && behavior_live(b)) return true;
        return false;
    }
    bool research_disabled(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.disable_research && behavior_live(b)) return true;
        return false;
    }
    bool production_disabled(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.disable_production && behavior_live(b)) return true;
        return false;
    }
    bool spawner_disabled(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.disable_spawner && behavior_live(b)) return true;
        return false;
    }
    bool morph_disabled(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.disable_morph && behavior_live(b)) return true;
        return false;
    }
    bool transport_disabled(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.disable_transport && behavior_live(b)) return true;
        return false;
    }
    bool abil_link_disabled(const Unit& u, std::uint32_t abil_tag) const;
    static bool ability_off(const Unit& u, std::uint32_t abil_tag);
    bool order_off(const Unit& u, const Order& o) const;
    bool uncommandable(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.uncommandable && !innate_switched_off(b)) return true;
        return false;
    }
    static bool hidden_target_old();
    bool untargetable(const Unit& u) const {
        if (u.in_gas_structure || u.no_target()) return true;
        if (u.hidden && !hidden_target_old()) return true;
        for (const BehaviorInstance& b : u.behaviors)
            if (b.untargetable && !innate_switched_off(b)) return true;
        return false;
    }
    bool summoned(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.summoned && behavior_live(b)) return true;
        return false;
    }
    bool benign(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.benign && behavior_live(b)) return true;
        return false;
    }
    bool passive(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.passive && behavior_live(b)) return true;
        return false;
    }
    bool is_invulnerable(const Unit& u) const;
    bool out_of_weapons(const Unit& u) const;

    bool commandable(uint32_t id) const { return id < units_.size() && units_[id].commandable; }
    bool revealed_to(int32_t player, uint32_t id) const {
        return id < units_.size() && detected_by(player, units_[id]);
    }
    bool hidden_from(int32_t player, const Unit& target) const {
        static const bool kHiddenOld = std::getenv("OMC_UNDETECTED_TARGET_OLD") != nullptr;
        if (kHiddenOld || player < 0 || are_allied(player, target.player)) return false;
        return (target.burrowed || target.cloaked_effective()) && !detected_by(player, target);
    }

    bool creep_placement_ok(const Unit& proto, Fixed x, Fixed y) const;

    bool resource_halo_ok(const Unit& proto, Fixed x, Fixed y) const;

    static bool harvesting(const Unit& u) {
        return u.is_worker && !u.orders.empty() && u.orders.front().type == OrderType::Gather;
    }

    CmdError last_error() const { return last_error_; }
    int32_t last_error_player() const { return last_error_player_; }
    void clear_last_error() { last_error_ = CmdError::None; last_error_player_ = -1; }
    void report_error(int32_t player, CmdError e) { refuse(player, e); }

    bool splash_hits(const Unit& attacker, const Unit::WeaponArea& area, const Unit& victim) const;

    bool splash_hits(const Unit& attacker, const Unit& victim) const;

    bool issue(uint32_t id, const Order& o, bool queued = false, bool player_order = true, bool trigger_order = false);
    void stop(uint32_t id, bool trigger_order = false);

    static bool glide_guard_old() {
        static const bool kOld = std::getenv("OMC_GLIDE_GUARD_OLD") != nullptr;
        return kOld;
    }
    static bool hold_glide_old() {
        static const bool kOld = std::getenv("OMC_HOLD_GLIDE_OLD") != nullptr;
        return kOld;
    }
    static bool queue_behind_land_old();
    static bool land_rise_old();
    static bool land_stop_old();
    static bool rise_orders_old();
    bool rising(uint32_t id) const;
    bool order_held(uint32_t id) const;
    bool orders_parked(uint32_t id) const;
    void hold_orders(uint32_t id, bool on);
    void resume_orders(uint32_t id, std::vector<Order> rest);
    bool can_wait_to_land(uint32_t id) const;
    bool is_building_now(uint32_t id) const;

    static bool leash_order_old() {
        static const bool kOld = std::getenv("OMC_LEASH_ORDER_OLD") != nullptr;
        return kOld;
    }

    bool cast_prep_uninterruptible(const Unit& u) const;
    bool cast_phase_uninterruptible(const Unit& u) const;
    bool is_channelling(uint32_t id) const;
    bool cancel_channel(uint32_t id);
    bool cancel_cast(uint32_t id);
    void cancel_cast_prep(Unit& u);
    static bool prep_loss_old() {
        static const bool kOld = std::getenv("OMC_PREP_LOSS_OLD") != nullptr;
        return kOld;
    }
    static void cancel_windup(Unit& u);

    void detach_builder(uint32_t id);

    bool rally_disabled(uint32_t id) const {
        return id < units_.size() && abil_link_disabled(units_[id], units_[id].rally_abil_tag);
    }
    void set_rally(uint32_t id, Fixed x, Fixed y, int32_t row = 0);
    void clear_rally(uint32_t id);

    Order smart_order(uint32_t actor, uint32_t target, Fixed tx, Fixed ty) const;
    void start_patrol(uint32_t id, Order& o, bool queued) const;

    void issue_smart(uint32_t actor, uint32_t target, Fixed tx, Fixed ty,
                     bool queued = false) {
        issue(actor, smart_order(actor, target, tx, ty), queued);
    }

    bool teleport_unit(uint32_t id, Fixed tx, Fixed ty);

    void apply_spell_damage(uint32_t target, Fixed dmg, uint32_t caster,
                            Fixed armor_reduction = Fixed::from_int(1),
                            bool reveals_attacker = true,
                            std::uint8_t damage_kind = kDamageKindSpell,
                            std::uint8_t death_code = 0);

    void apply_weapon_hit(std::uint32_t target, Fixed base, std::uint32_t bonus_attr,
                          Fixed bonus_amount, std::uint32_t attacker,
                          Fixed armor_reduction = Fixed::from_int(1),
                          bool reveals_attacker = true);

    void record_flee_trigger(Unit& target, std::uint32_t attacker, Fixed vitals_before,
                             bool reveals_attacker = true);

    void apply_weapon_fire(std::uint32_t attacker, std::uint32_t target, Fixed w_dmg,
                           std::uint32_t w_battr, Fixed w_bamt, int hits = 1,
                           Fixed w_ar = Fixed::from_int(1), std::uint8_t w_slot = 0);
    void apply_weapon_fire_core(std::uint32_t attacker, std::uint32_t target, Fixed w_dmg,
                          std::uint32_t w_battr, Fixed w_bamt, int hits, Fixed w_ar, std::uint8_t w_slot);
    void step_windup(Fixed dt);
    Fixed reload_after_shot(const Unit& u, Fixed period, Fixed rd_min, Fixed rd_max);
    void step_landing(Fixed dt);
    void step_projectiles(Fixed dt);
    void step_effect_missiles(Fixed dt);
    void carry_missile_to(uint32_t id, Fixed x, Fixed y);
    bool weapon_tree_ready(const Unit& u, uint32_t target, std::uint8_t slot) const;
    void step_point_defense(Fixed dt);
    void queue_projectile(std::uint32_t attacker, Fixed px, Fixed py, std::uint32_t target, Fixed speed,
                          Fixed dmg, std::uint32_t battr, Fixed bamt, Fixed ar = Fixed::from_int(1),
                          int hits = 1, std::uint8_t slot = 0);

    Fixed heal_unit(uint32_t id, Fixed amount);

    Unit& unit(uint32_t id) { return units_[id]; }

    void step();
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) step();
    }

    void begin_research(int32_t player, const std::string& id, Fixed delay, uint32_t producer = kNoTarget,
                        int32_t minerals = 0, int32_t gas = 0);
    void grant_upgrade(int32_t player, const std::string& id, std::uint32_t written_tag = 0);
    const std::vector<std::string>& researched(int32_t player) const;
    bool has_upgrade(int32_t player, const std::string& id) const;
    static constexpr int32_t kChargeCooldownSlot = -1001;
    static constexpr uint16_t kChargeBehaviorKind = 0xC0DE;
    bool is_charging(uint32_t id) const;
    bool research_pending(int32_t player, const std::string& id) const;
    int research_in_progress() const { return int(production_.research_pending.size()); }
    std::vector<std::pair<int32_t, std::string>> take_completed_research();

    void note_combat(int32_t p) {
        if (p >= 0) player(p).last_combat_tick = tick_;
    }
    Player& player(int32_t p);
    const Player& player(int32_t p) const;

    int32_t add_ability(AbilityDef def);
    EffectRef add_effect(EffectNode n) {
        effects_.push_back(std::move(n));
        return EffectRef(effects_.size()) - 1;
    }
    std::size_t effect_count() const { return effects_.size(); }
    void set_weapon_executor(bool on);
    bool weapon_executor() const { return rules_.weapon_executor; }
    EffectRef ability_root(int32_t ability) const {
        return ability >= 0 && std::size_t(ability) < abilities_.size() ? abilities_[std::size_t(ability)].root : kNoEffect;
    }
    int32_t add_ability_with_root(AbilityDef def, EffectRef root) {
        def.root = root;
        abilities_.push_back(def);
        return int32_t(abilities_.size()) - 1;
    }

    bool cast(uint32_t caster, int32_t ability, uint32_t target, bool queued = false, const CastCost* pay = nullptr, bool by_script = false);

    bool cast(uint32_t caster, int32_t ability, Fixed tx, Fixed ty, bool queued = false, const CastCost* pay = nullptr, bool by_script = false);

    int32_t cast_charge_spec(const std::string& link, int32_t start, int32_t max, int start_ticks, int use_ticks);
    bool cast_cost_payable(const Unit& u, const Order& o) const;
    bool pay_cast_cost(Unit& u, Order& o);
    bool effect_would_pass(EffectRef ref, const EffectContext& ctx, int depth) const;

    int32_t add_veterancy(VeterancyDef def);
    Fixed supply_used(int32_t p) const;
    Fixed supply_max(int32_t p) const;
    Fixed supply_reserved(int32_t p) const;
    Fixed supply_ceiling(int32_t p) const {
        return p >= 0 && std::size_t(p) < supply_ceiling_.size() ? supply_ceiling_[std::size_t(p)] : Fixed::from_int(200);
    }
    bool supply_room(int32_t p, Fixed uses, int32_t n = 1) const {
        if (uses.raw() <= 0) return true;
        const Fixed cap = supply_max(p);
        return cap.raw() <= 0 || supply_used(p) + uses * Fixed::from_int(n) <= cap;
    }
    void set_supply_ceiling(int32_t p, Fixed ceiling);

    static bool is_neutral(int32_t p) { return p < 0; }
    int32_t team_of(int32_t p) const {
        if (p < 0 || p >= int32_t(players_.size())) return -1;
        return players_[p].team;
    }
    bool are_allied(int32_t a, int32_t b) const {
        if (a == b) return true;
        if (stance_any_) {
            const Stance st = stance(a, b);
            if (st == Stance::Ally) return true;
            if (st != Stance::Default) return false;
        }
        const int32_t ta = team_of(a);
        return ta >= 0 && ta == team_of(b);
    }
    enum class Stance : int8_t { Default = 0, Ally = 1, Passive = 2, Enemy = 3 };
    void set_stance(int32_t a, int32_t b, Stance st);
    Stance stance(int32_t a, int32_t b) const {
        if (!stance_any_ || a < 0 || b < 0 || a >= 16 || b >= 16) return Stance::Default;
        return stance_[std::size_t(a) * 16 + std::size_t(b)];
    }
    bool passive_toward(int32_t self, int32_t other) const { return stance(self, other) == Stance::Passive; }

    bool queue_train(uint32_t producer, const Unit& proto, int32_t mineral_cost,
                     int32_t gas_cost, Fixed build_time, int32_t count = 1);
    bool queue_train_at(uint32_t producer, const Unit& proto, int32_t mineral_cost,
                        int32_t gas_cost, Fixed build_time, Fixed x, Fixed y, int32_t count = 1);
    size_t pending_count() const { return production_.pending.size(); }
    size_t pending_count(int32_t player) const;
    bool pending_progress(uint32_t producer, Fixed& frac) const;
    void pending_research_by_type(int32_t player, std::unordered_map<std::string, int>& out) const {
        for (const PendingResearch& p : production_.research_pending)
            if (p.player == player && !p.id.empty()) ++out[p.id];
    }
    void pending_by_type(int32_t player, std::unordered_map<std::string, int>& out) const;
    template <typename F>
    void each_pending(F&& f) const {
        for (const Pending& p : production_.pending)
            if (!p.proto.catalog_id.empty()) f(p.producer, p.proto.catalog_id, int(p.count > 1 ? p.count : 1));
    }
    void pending_at_producer(uint32_t producer, std::unordered_map<std::string, int>& queued) const {
        for (const Pending& p : production_.pending)
            if (p.producer == producer && !p.proto.catalog_id.empty()) queued[p.proto.catalog_id] += p.count > 1 ? p.count : 1;
    }
    void pending_at_producer(uint32_t producer, std::unordered_map<std::string, int>& queued,
                             std::unordered_map<std::string, int>& held) const;
    bool research_progress(int32_t player, Fixed& frac, std::string& id) const;

    struct ResearchSlotView {
        std::string id;
        float progress = 0.0f;
    };
    std::vector<ResearchSlotView> research_at(uint32_t producer) const;

    size_t pending_for(uint32_t producer) const;
    int32_t queue_count(uint32_t producer) const;
    template <class P> static bool queue_entry(const P& p) { return p.consumed_larva == kNoTarget && p.egg == kNoTarget; }
    int pending_of_type(int32_t player, const std::string& catalog_id) const;
    bool cancel_train(uint32_t producer);
    bool cancel_train_slot(uint32_t producer, int slot);
    bool egg_pending(uint32_t egg) const;
    bool cancel_egg(uint32_t egg);
    int queued_count(uint32_t producer) const;
    struct QueueSlotView {
        std::string catalog_id;
        float progress = 0.0f;
    };
    std::vector<QueueSlotView> queue_view(uint32_t producer) const;

    bool cancel_construction(uint32_t building, int32_t mineral_cost, int32_t gas_cost,
                             Fixed refund = Fixed::from_ratio(3, 4));
    bool cancel_worker_build(uint32_t builder, int32_t mineral_cost, int32_t gas_cost);

    void set_tech_requirement(std::string unit_id, std::vector<std::string> prereqs);
    using OrderMorph = sim::OrderMorph;
    void set_order_morph(OrderMorph f) { rules_.order_morph = std::move(f); }
    using OrderAutocast = sim::OrderAutocast;
    void set_order_autocast(OrderAutocast f) { rules_.order_autocast = std::move(f); }
    uint32_t intern_deferred(const std::string& cmd);
    static std::string deferred_text(const std::string& cmd, Fixed x, Fixed y) {
        if (x.raw() == 0 && y.raw() == 0) return cmd;
        return cmd + "@" + std::to_string(x.raw()) + "," + std::to_string(y.raw());
    }
    std::vector<std::pair<uint32_t, std::string>> take_deferred();
    using TrainGate = sim::TrainGate;
    void set_train_gate(TrainGate gate) { rules_.train_gate = std::move(gate); }
    using TrainRow = sim::TrainRow;
    void set_train_rows(TrainRowOf rows) { rules_.train_row = std::move(rows); }
    bool has_train_rows() const { return bool(rules_.train_row); }
    TrainRow train_row(uint32_t producer, const std::string& unit_id, bool install = false) const {
        return rules_.train_row ? rules_.train_row(producer, unit_id, install) : TrainRow{};
    }
    int32_t train_row_charges(int32_t player, const TrainRow& row) const;
    Fixed train_row_cooldown(int32_t player, const TrainRow& row) const;
    bool train_row_ready(int32_t player, const TrainRow& row) const;
    void set_restocks(RestockOrder f) { rules_.restock = std::move(f); }
    bool restock(uint32_t unit, const std::string& ability) { return rules_.restock && rules_.restock(unit, ability, false); }
    bool begin_restock(uint32_t unit, std::uint32_t ability, const TrainRow& row, Fixed time, bool automatic);
    Fixed restock_left(uint32_t unit, std::uint32_t ability) const;
    void add_unit_charge(UnitCharge charge) { rules_.unit_charges.push_back(std::move(charge)); }
    const UnitCharge* unit_charge(std::uint32_t ability) const;
    std::size_t unit_charge_kinds() const { return rules_.unit_charges.size(); }
    static std::string unit_charge_link(const UnitCharge& charge, uint32_t unit);
    int32_t unit_charge_count(uint32_t unit, std::uint32_t ability) const;
    void give_unit_charge(uint32_t unit, std::uint32_t ability, int32_t n);
    void set_death_unload(DeathUnloadOf f) { rules_.death_unload = std::move(f); }
    using RequirementGate = sim::RequirementGate;
    void set_requirement_gate(RequirementGate gate) { rules_.requirement_gate = std::move(gate); }
    bool tech_requirements_met(int32_t player, const std::string& unit_id) const;
    void set_unit_allowed(int32_t player, const std::string& unit_id, bool allowed);
    bool unit_allowed(int32_t player, const std::string& unit_id) const;
    void set_restrictions_enabled(int32_t player, bool enabled);
    bool restrictions_off(int32_t player) const { return player >= 0 && player < 32 && (rules_.restrictions_off_mask >> player & 1u); }
    bool cooldowns_paused(int32_t player) const { return player >= 0 && player < 32 && (rules_.cooldown_paused_mask >> player & 1u); }
    bool charges_paused(int32_t player) const { return player >= 0 && player < 32 && (rules_.charge_paused_mask >> player & 1u); }
    void set_charges_paused(int32_t player, bool paused);
    void set_cooldowns_paused(int32_t player, bool paused);

    static constexpr int32_t kAddonNone = 0, kAddonTechLab = 1, kAddonReactor = 2, kAddonBoth = 3;
    using AddonBodyFactory = sim::AddonBodyFactory;
    void set_addon_body_factory(AddonBodyFactory f) { rules_.addon_body_factory = std::move(f); }
    using UnitRefold = sim::UnitRefold;
    void set_unit_refold(UnitRefold f) { rules_.unit_refold = std::move(f); }
    const UnitRefold& unit_refold() const { return rules_.unit_refold; }
    void set_worker_research(WorkerResearchOf f) { rules_.worker_research = std::move(f); }
    WorkerResearch worker_research(const Unit& u) const;
    void set_innate_behaviors(std::unordered_map<std::string, std::vector<EffectRef>> m) { effect_state_.innate_behaviors = std::move(m); }
    const std::unordered_map<std::string, std::vector<EffectRef>>& innate_behaviors() const { return effect_state_.innate_behaviors; }
    void apply_innate_behaviors(Unit& u);
    BehaviorInstance innate_instance(Unit& u, const EffectNode& n);
    BehaviorInstance behavior_from_node(const EffectNode& n, const EffectContext& ctx) const;
    int cliff_level_at(Fixed x, Fixed y) const;
    void set_weapon_side_fx(std::unordered_map<std::string, EffectRef> m) { combat_.weapon_side_fx = std::move(m); }
    void mark_whole_weapon_tree(EffectRef r) { combat_.whole_weapon_trees.push_back(r); }
    bool whole_weapon_tree(EffectRef r) const {
        return r >= 0 && std::find(combat_.whole_weapon_trees.begin(), combat_.whole_weapon_trees.end(), r) != combat_.whole_weapon_trees.end();
    }
    void assign_weapon_side_fx(Unit& u);
    void set_weapon_delays(const std::unordered_map<std::string, Fixed>& m) { combat_.weapon_delay = m; }
    void set_weapon_strikes(const std::unordered_map<std::string, std::vector<Fixed>>& m);
    void step_strikes(Fixed dt);
    bool innate_enabled(const Unit& u, const BehaviorInstance& b) const;
    bool owner_need_met(const Unit& u, const ValidatorOp& need) const;
    bool owner_needs_met(const Unit& u, const BehaviorInstance& b) const;
    static Fixed behavior_life_regen(const Unit& u);
    void refresh_innate_disabled(Unit& u) const;
    void refresh_morph_behaviors(Unit& u) const;
    static void hold_innate_attack_speed(BehaviorInstance& b);
    static void hold_innate_stats(BehaviorInstance& b);
    static void sync_innate_stats(Unit& u);
    static Fixed held_life(const Unit& u, bool innate_only);
    static Fixed innate_attack_speed(const Unit& u);
    void set_morph_keep_behaviors(bool on) { rules_.morph_keep_behaviors = on; }
    void set_autocast_first(AutocastFirst f) { rules_.autocast_first = std::move(f); }
    void set_autocast_holds(AutocastFirst f) { rules_.autocast_holds = std::move(f); }
    using CastCooldownFold = sim::CastCooldownFold;
    void set_cast_cooldown_fold(CastCooldownFold f) { rules_.cast_cd_fold = std::move(f); }
    Fixed cast_cooldown(const Unit& caster, int32_t ability, Fixed base) const {
        return rules_.cast_cd_fold && base.raw() > 0 ? rules_.cast_cd_fold(caster, ability, base) : base;
    }
    void attach_addon(uint32_t building, int32_t kind);
    static void addon_slot(const Unit& host, Fixed x, Fixed y, Fixed& ax, Fixed& ay) {
        ax = x + host.addon_dx;
        ay = y + host.addon_dy;
    }
    void spawn_addon_body(uint32_t building);
    bool take_free_addon(uint32_t building);
    void adopt_placed_addons(const std::function<int32_t(const std::string&)>& kind_of);
    int32_t queue_depth(uint32_t building) const;
    int32_t addon_of(uint32_t building) const {
        return building < units_.size() ? units_[building].addon : kAddonNone;
    }
    bool build_addon(uint32_t building, int32_t kind, Fixed build_time);
    void spawn_addon_site(uint32_t building, int32_t kind, Fixed build_time);
    void require_attached_techlab(std::string unit_id) { rules_.techlab_gated.insert(std::move(unit_id)); }

    bool issue_worker_build(uint32_t builder, Fixed x, Fixed y, const Unit& proto,
                            int32_t mineral_cost, int32_t gas_cost, Fixed build_time,
                            Fixed arrive = Fixed::from_int(2),
                            BuildVerb verb = BuildVerb::Committed);
    bool worker_build_fits(uint32_t builder, Fixed x, Fixed y, const Unit& proto);
    bool build_site_fits(uint32_t builder, Fixed x, Fixed y, const Unit& proto, CmdError& why) const;
    bool has_worker_build(uint32_t builder) const;

    template <class F>
    void for_each_pending_build(F&& f) const {
        for (const auto& wb : production_.worker_builds) f(wb.proto, wb.x, wb.y);
    }
    bool worker_committed(uint32_t id) const;

    bool assign_builder(uint32_t worker, uint32_t building);
    int builder_places(uint32_t id) const;
    bool wants_builder(uint32_t id) const { return builder_places(id) > 0; }
    bool is_halted(uint32_t id) const {
        return id < units_.size() && units_[id].constructing && units_[id].needs_builder &&
               units_[id].builder == kNoTarget;
    }

    bool cast_chrono(uint32_t producer, uint32_t caster, Fixed energy_cost, Fixed duration);

    bool spend_build_charge(uint32_t id);
    bool build_charge_ready(uint32_t id) const {
        return id < units_.size() && units_[id].build_charges > 0 && units_[id].build_cd.raw() <= 0;
    }
    uint32_t found_charged_build(uint32_t caster, const Unit& proto, Fixed x, Fixed y, Fixed build_time);

    void start_construction(uint32_t id, Fixed build_time, Fixed start_hp);
    bool lift_off(uint32_t id, Fixed lock = Fixed(), Fixed rise_delay = Fixed(), Fixed rise = Fixed());
    uint32_t free_addon_at_slot(uint32_t id, Fixed x, Fixed y) const;
    bool can_land(uint32_t id, Fixed x, Fixed y) const;
    bool morph_site_ok(const Unit& proto, Fixed x, Fixed y, uint32_t body) const {
        return creep_placement_ok(proto, x, y) && !site_blocked(proto, x, y, body);
    }
    bool order_land(uint32_t id, Fixed x, Fixed y);
    bool addon_slot_clear(uint32_t id, Fixed x, Fixed y, int32_t kind) const;
    bool order_land_addon(uint32_t id, Fixed x, Fixed y, int32_t kind, Fixed build_time, int32_t minerals,
                          int32_t gas);
    bool relocate_for_addon(uint32_t id, int32_t kind, Fixed build_time, int32_t minerals, int32_t gas, Fixed lock,
                            Fixed rise_delay, Fixed rise, Fixed tx, Fixed ty);
    void step_relocate_addon(Unit& u);
    void set_track_creations(bool on) { events_.track_creations = on; }
    std::vector<uint32_t> take_created() { return EventLog::take(events_.created); }
    void set_track_landings(bool on) { events_.track_landings = on; }
    std::vector<uint32_t> take_landed() { return EventLog::take(events_.landed); }
    bool land(uint32_t id, Fixed x, Fixed y, bool finish = true);
    void finish_land(uint32_t id);
    bool lower(uint32_t id);
    bool raise(uint32_t id);
    bool is_constructing(uint32_t id) const {
        return id < units_.size() && units_[id].constructing;
    }
    Fixed build_progress(uint32_t id) const {
        return id < units_.size() ? units_[id].build_progress : Fixed();
    }

    bool add_behavior(uint32_t id, const BehaviorInstance& b);
    bool add_script_behavior(uint32_t id, EffectRef r);
    int remove_script_behavior(uint32_t id, EffectRef r);
    int remove_linked_behavior(uint32_t id, std::uint32_t tag, int32_t count);

    bool spend_energy(uint32_t id, Fixed amount);
    bool spend_life(uint32_t id, Fixed amount);
    Fixed energy(uint32_t id) const {
        return id < units_.size() ? units_[id].energy : Fixed();
    }

    Fixed ability_cooldown_left(uint32_t caster, int32_t slot) const;
    static bool defer_cooldown_old() {
        static const bool kOld = std::getenv("OMC_DEFER_COOLDOWN_OLD") != nullptr;
        return kOld;
    }
    void arm_cast_cooldown(Unit& u, uint32_t abil_ix, Fixed dur);
    void release_deferred_cooldowns(Unit& u);
    void arm_ability_cooldown(uint32_t caster, int32_t slot, Fixed dur);

    bool begin_salvage(uint32_t structure, Fixed delay, int32_t refund_minerals, int32_t refund_gas);

    bool set_cloak(uint32_t id, bool engage);

    bool set_weapon_toggle(uint32_t id, bool engage, bool needs_energy = true);

    bool set_creep_generation(uint32_t id, bool engage);

    int32_t add_persistent(PersistentInstance p);
    const std::vector<PersistentInstance>& persistents() const { return effect_state_.persistents; }
    const std::vector<ForceFieldInstance>& force_fields() const { return combat_.force_fields; }
    static constexpr std::size_t kPresentationLogCap = 2048;
    void set_presentation_log(bool on);
    bool presentation_log() const { return events_.presentation_log; }
    const std::vector<PresentationEvent>& presentation_events() const { return events_.presentation_events; }

    bool start_heal(std::uint32_t caster, std::uint32_t target, Fixed heal_rate, Fixed drain_factor,
                    Fixed range, HealVital vital = HealVital::Life);
    bool stop_heal(std::uint32_t caster);
    bool is_healing(std::uint32_t caster) const;
    const std::vector<HealerInstance>& healers() const { return effect_state_.healers; }
    const std::vector<PendingEffect>& pending_effects() const { return combat_.pending_effects; }

    int32_t add_force_field(Fixed x, Fixed y, Fixed radius, Fixed duration, std::uint32_t unit_tag = 0);
    void displace_from_force_field(const ForceFieldInstance& ff);

    void apply_stat_mod(uint32_t target, StatKind stat, Fixed delta, Fixed duration);

    void apply_knockback_to(uint32_t target, Fixed tx, Fixed ty, Fixed distance, Fixed duration) {
        if (target >= units_.size()) return;
        add_knockback(target, tx - units_[target].x, ty - units_[target].y, distance, duration);
    }

    const Unit* spawn_proto(int32_t index) const {
        return index >= 0 && std::size_t(index) < spawn_protos_.size() ? &spawn_protos_[std::size_t(index)] : nullptr;
    }
    int32_t add_spawn_proto(Unit proto) {
        spawn_protos_.push_back(proto);
        return int32_t(spawn_protos_.size()) - 1;
    }

    uint32_t nearest_mineral_node(Fixed x, Fixed y) const;

    void begin_morph(uint32_t id, int32_t proto, Fixed time, uint32_t finish_behavior = 0,
                     std::vector<MorphStep> steps = {}) {
        begin_morph(id, proto, time, finish_behavior, std::move(steps), MorphExtras{});
    }
    void begin_morph(uint32_t id, int32_t proto, Fixed time, uint32_t finish_behavior,
                     std::vector<MorphStep> steps, MorphExtras extras);
    void drop_morph_behaviors(Unit& u);
    bool is_morph_delayed(uint32_t id) const { return id < units_.size() && units_[id].morph_proto >= 0 && units_[id].morph_delay.raw() > 0; }
    const Unit* morph_origin(uint32_t id) const {
        if (id >= units_.size() || units_[id].morph_proto < 0) return nullptr;
        auto it = production_.morph_origin.find(id);
        return it != production_.morph_origin.end() ? &it->second : nullptr;
    }
    const std::string& morph_shown_id(uint32_t id) const;
    bool begin_burrow(uint32_t id, bool down, Fixed flag_at, Fixed total);
    bool begin_burrow(uint32_t id, bool down, Fixed flag_at, Fixed total, Fixed delay_min, Fixed delay_max);
    bool is_burrowing(uint32_t id) const { return id < units_.size() && units_[id].burrow_timer.raw() > 0; }
    bool begin_depot_morph(uint32_t id, bool down, Fixed flag_at, Fixed total);
    bool is_depot_morphing(uint32_t id) const { return id < units_.size() && units_[id].depot_timer.raw() > 0; }
    bool depot_shown_lowered(const Unit& u) const { return u.depot_timer.raw() > 0 ? u.depot_to : u.lowered; }
    bool cancel_depot_morph(uint32_t id);
    bool queue_depot_morph(uint32_t id, bool down, Fixed flag_at, Fixed total);
    bool cancel_morph(uint32_t id);
    std::string morph_target_id(uint32_t id) const {
        if (id >= units_.size()) return std::string();
        const int32_t p = units_[id].morph_proto;
        return (p >= 0 && p < int32_t(spawn_protos_.size())) ? spawn_protos_[size_t(p)].catalog_id : std::string();
    }
    bool is_morphing(uint32_t id) const {
        return id < units_.size() && units_[id].morph_proto >= 0;
    }

    void set_zone(uint32_t id, Fixed cx, Fixed cy, Fixed radius);
    void clear_zone(uint32_t id) {
        if (id < units_.size()) units_[id].zone_radius = Fixed();
    }
    bool has_zone(uint32_t id) const {
        return id < units_.size() && units_[id].zone_radius.raw() > 0;
    }

    bool merge_units(uint32_t keep, uint32_t absorb, int32_t proto, Fixed time);

    bool phase_cancel(uint32_t adept);
    void end_phase(Unit& a);
    bool is_phasing(uint32_t id) const { return id < units_.size() && units_[id].phase_timer.raw() > 0; }

    void register_spawner_type(const std::string& catalog_id, int32_t proto, int32_t cap, Fixed period, int32_t hard_cap = 0) {
        effect_state_.spawner_type_reg[catalog_id] = SpawnerType{proto, cap, period, hard_cap};
    }
    void set_inject_release(Fixed period) { rules_.inject_release = period; }
    Fixed inject_release() const { return rules_.inject_release; }
    void begin_spawner(uint32_t id, int32_t proto, int32_t cap, Fixed period, int32_t hard_cap = 0);
    void set_spawn_offsets(int32_t proto, std::vector<std::pair<Fixed, Fixed>> offsets);

    void set_larva_egg_proto(int32_t proto);
    int spawner_brood(uint32_t id) const;
    void brood_counts(uint32_t id, int& natural, int& total) const;
    int larva_total(uint32_t id) const;

    bool inject_pending(uint32_t id) const {
        return id < units_.size() && units_[id].inject_proto >= 0;
    }

    bool train_larva(uint32_t larva, const Unit& proto, Fixed build_time,
                     int32_t mineral_cost, int32_t gas_cost);

    bool warp_train(uint32_t gate, const Unit& proto, Fixed tx, Fixed ty, Fixed forming_time,
                    Fixed cooldown, int32_t mineral_cost, int32_t gas_cost, bool needs_field = true);
    bool warp_ready(uint32_t gate) const {
        return gate < units_.size() && units_[gate].alive && units_[gate].warp_cd.raw() <= 0;
    }

    bool field_covers(const Unit& s, Fixed x, Fixed y, int32_t player) const;

    bool powered_at(Fixed x, Fixed y, int32_t player) const {
        for (const Unit& s : units_)
            if (field_covers(s, x, y, player)) return true;
        return false;
    }

    int enabler_level_at(Fixed x, Fixed y, int32_t player) const;

    int field_level(const Unit& s) const {
        const int base = s.power_level > 0 ? s.power_level : 1;
        if (s.power_boost_min <= 0 || s.power_boost_level <= base) return base;
        return enabler_level_at(s.x, s.y, s.player) >= s.power_boost_min ? s.power_boost_level : base;
    }

    int power_level_at(Fixed x, Fixed y, int32_t player) const;

    int cargo_used(uint32_t transport) const;
    bool holds(uint32_t transport, const Unit& u) const;
    bool can_board(uint32_t transport, uint32_t unit) const;
    bool load_unit(uint32_t transport, uint32_t unit);
    int unload_all_at(uint32_t transport, Fixed atx, Fixed aty);
    std::vector<uint32_t> passengers(uint32_t transport) const;
    uint32_t unload_one(uint32_t transport, int slot);
    uint32_t unload_next(uint32_t transport, int ring);
    int unload_all(uint32_t transport);

    uint64_t state_hash() const;
    std::vector<HashMark> state_hash_sections() const;
    uint64_t state_hash_marked(std::vector<HashMark>* marks) const;
    static bool state_hash_wide_old();
    uint64_t state_hash_state(uint64_t h) const;

    const std::vector<Unit>& units() const { return units_; }
    using SelectionHandoff = sim::SelectionHandoff;
    std::vector<SelectionHandoff> take_selection_handoffs() { return EventLog::take(events_.selection_handoffs); }
    int tick() const { return tick_; }
    static constexpr int kScanPeriod = 6;
    void set_scan_phase(bool on) { rules_.scan_phase = on; }
    bool scan_phase() const { return rules_.scan_phase; }
    bool scan_due(uint32_t id, int tick) const {
        return !rules_.scan_phase || (tick + int(id % uint32_t(kScanPeriod))) % kScanPeriod == 0;
    }

    int32_t charge_pool_count(int32_t player, const std::string& link, int32_t start, int32_t max, int start_ticks,
                              int use_ticks) const;
    bool charge_pool_take(int32_t player, const std::string& link, int32_t start, int32_t max, int start_ticks,
                          int use_ticks, int32_t n);
    int alive_count(int player) const;
    int defeat_holders(int player) const;
    bool defeat_rule_authored() const { return rules_.defeat_rule_authored; }

    CreepSystem& creep() { return creep_; }
    const CreepSystem& creep() const { return creep_; }
    void register_creep_mask(std::string catalog_id, std::vector<std::pair<int32_t, int32_t>> mask) {
        creep_masks_[std::move(catalog_id)] = std::move(mask);
    }

    void register_attack_spawn(std::string catalog_id, int32_t proto_idx, int32_t count) {
        effect_state_.attack_spawn_reg[std::move(catalog_id)] = {proto_idx, count};
    }

    void register_interceptor_arm(std::string catalog_id, int32_t proto_idx, int32_t count,
                                  int32_t count_max, Fixed leash, Fixed build_time, Fixed launch_range = Fixed(), Fixed launch_scan = Fixed());
    void register_interceptor_launch(const std::string& catalog_id, std::vector<Fixed> periods, int32_t count,
                                     std::string up_id, std::vector<Fixed> up_periods);
    void register_interceptor_external(const std::string& catalog_id, std::vector<Fixed> angles);
    void register_interceptor_hangar(const std::string& catalog_id, int32_t queue_size, int32_t minerals,
                                     int32_t gas, bool auto_build, bool auto_build_on, bool show_status);
    bool hangar_enqueue(uint32_t carrier);
    bool hangar_cancel_slot(uint32_t carrier, int slot);
    int32_t hangar_queued(uint32_t carrier) const;
    int32_t hangar_stock(uint32_t carrier) const;
    void hangar_fill(uint32_t carrier, int32_t count);
    bool hangar_auto_build(uint32_t carrier) const;
    bool set_hangar_auto_build(uint32_t carrier, bool on, bool by_script = false);
    void hangar_view(uint32_t carrier, std::vector<QueueSlotView>& out) const;
    void step_interceptors(Fixed dt);
    bool attack_target_refused(const Unit& u, const Unit& o) const;
    bool hosts_interceptors(uint32_t id) const {
        for (const auto& c : production_.carriers)
            if (c.carrier == id) return true;
        return false;
    }
    int interceptors_deployed(uint32_t carrier) const;

    void register_nova_launch(std::string catalog_id, Fixed speed, Fixed radius, Fixed damage,
                              Fixed shield_bonus, Fixed duration, Fixed cooldown = Fixed()) {
        production_.nova_launch_reg[std::move(catalog_id)] =
            NovaArm{speed, radius, damage, shield_bonus, duration, cooldown};
    }
    bool launch_nova(uint32_t caster, Fixed tx, Fixed ty);
    static constexpr int32_t nova_cooldown_slot() { return kNovaCooldownSlot; }
    void step_nova(Fixed dt);
    struct NovaBody {
        float x = 0.0f, y = 0.0f, tx = 0.0f, ty = 0.0f, age = 0.0f;
        int32_t owner = -1;
        uint32_t caster = kNoTarget;
    };
    std::vector<NovaBody> nova_bodies() const;
    int novas_active() const;

    void set_gather_dock_footprint(bool on) { rules_.gather_dock_footprint = on; }
    void set_separation_respects_nav(bool on) { rules_.sep_respects_nav = on; }
    void set_pull_with_radius(bool on) { rules_.pull_with_radius = on; }
    void set_acquire_skips_neutral(bool on) { rules_.acquire_skips_neutral = on; }
    void set_raise_evicts(bool on) { rules_.raise_evicts = on; }
    void set_exit_open_spot(bool on) { rules_.exit_open_spot = on; }
    void set_spawn_open_spot(bool on) { rules_.spawn_open_spot = on; }
    void set_return_dock_footprint(bool on) { rules_.return_dock_footprint = on; }
    void set_gather_bounce(bool on) { rules_.gather_bounce = on; }
    void set_cargo_idle_without_dropoff(bool on) { rules_.cargo_idle_without_dropoff = on; }
    void set_unstick_bodies(bool on) { rules_.unstick_bodies = on; }
    void set_disc_slide(bool on) { rules_.disc_slide = on; }
    void set_rest_push_collide(bool on) { rules_.rest_push_collide = on; }
    void set_sep_push_rules(bool on) { rules_.sep_push_rules = on; }
    void set_level_guard(bool on) { rules_.level_guard = on; }
    void set_level_heights(std::vector<Fixed> h) { level_heights_ = std::move(h); }
    const std::vector<Fixed>& level_heights() const { return level_heights_; }
    void set_closed_step_replan(bool on) { rules_.closed_step_replan = on; }
    void set_path_lookahead(bool on) { rules_.path_lookahead = on; }
    void set_wall_minor_slide(bool on) { rules_.wall_minor_slide = on; }
    void set_gather_even(bool on) { rules_.gather_even = on; }
    void set_builder_orphan_cancel(bool on) { rules_.builder_orphan_cancel = on; }
    static bool default_gas_worker_inside();
    void set_research_queue(bool on) { rules_.research_queue = on; }
    bool research_queue() const { return rules_.research_queue; }
    void set_research_dies_with_host(bool on) { rules_.research_dies_with_host = on; }
    bool research_dies_with_host() const { return rules_.research_dies_with_host; }
    using LostResearch = sim::LostResearch;
    void set_gas_worker_inside(bool on) { rules_.gas_worker_inside = on; }
    bool gas_worker_inside() const { return rules_.gas_worker_inside; }
    static bool default_gas_harvest_ordered();
    static bool default_cargo_hidden();
    static bool default_cliff_leap();
    static bool default_morph_vital_fraction();
    static bool default_path_nearest_fallback();
    void set_path_nearest_fallback(bool on) { rules_.path_nearest_fallback = on; }
    void set_stall_unreachable(bool on) { rules_.stall_unreachable = on; }
    void set_stall_path_progress(bool on) { rules_.stall_path_progress = on; }
    void set_stall_engaged_hold(bool on) { rules_.stall_engaged_hold = on; }
    void set_smart_structure_contact(bool on) { rules_.smart_structure_contact = on; }
    void set_smart_lowered_open(bool on) { rules_.smart_lowered_open = on; }
    Fixed footprint_gap(const Unit& t, Fixed x, Fixed y) const;
    bool min_range_by_footprint(const Unit& t) const;
    bool attack_too_close(const Unit& u, const Unit& t) const;
    void set_morph_vital_fraction(bool on) { rules_.morph_vital_fraction = on; }
    void set_cliff_leap(bool on) { rules_.cliff_leap = on; }
    bool cliff_leap() const { return rules_.cliff_leap; }
    void set_cargo_hidden(bool on) { rules_.cargo_hidden = on; }
    bool cargo_hidden() const { return rules_.cargo_hidden; }
    void set_gas_harvest_ordered(bool on) { rules_.gas_harvest_ordered = on; }
    bool gas_harvest_ordered() const { return rules_.gas_harvest_ordered; }
    bool gas_node_harvestable(const Unit& n, int32_t player) const {
        return n.alive && n.is_gas && !n.resource_raw && n.resource_left > 0 && (n.player < 0 || n.player == player);
    }
    void set_exact_build_progress(bool on) { rules_.exact_build_progress = on; }
    void set_accelerating_movers(bool on) { rules_.accelerating_movers = on; }
    void set_turret_aim(bool on) { rules_.turret_aim = on; }
    std::uint32_t turret_aim_target(std::uint32_t unit) const {
        for (const TurretAim& a : combat_.turret_aims)
            if (a.unit == unit) return a.target;
        return kNoTarget;
    }
    void set_death_reveal(bool on) { rules_.death_reveal_enabled = on; }
    bool death_reveal_enabled() const { return rules_.death_reveal_enabled; }

    void enable_building_burndown(bool on = true) { rules_.building_burndown_enabled = on; }
    bool building_burndown_enabled() const { return rules_.building_burndown_enabled; }

    void enable_multi_hit_armor(bool on = true) { rules_.multi_hit_armor = on; }
    bool multi_hit_armor() const { return rules_.multi_hit_armor; }

    void enable_target_priority(bool on = true) { rules_.target_priority = on; }
    bool target_priority() const { return rules_.target_priority; }

    void enable_flee_response(bool on = true) { rules_.flee_response_enabled = on; }
    bool flee_response_enabled() const { return rules_.flee_response_enabled; }
    const DeathReveal& death_reveal() const { return map_.death_reveal; }

    const ScanSweep& scan_sweep() const { return map_.scan_sweep; }

    using ScriptRevealer = sim::ScriptRevealer;
    int add_script_revealer(int32_t player, int w, int h, std::vector<std::uint8_t> cells);
    void set_script_revealer(int id, bool enabled) {
        if (id >= 0 && std::size_t(id) < map_.script_revealers.size()) map_.script_revealers[std::size_t(id)].enabled = enabled;
    }
    void remove_script_revealer(int id);
    const std::vector<ScriptRevealer>& script_revealers() const { return map_.script_revealers; }
    bool script_revealed(int32_t player, Fixed x, Fixed y) const;
    int drop_scan(Fixed x, Fixed y, Fixed radius, Fixed duration, int32_t player = -1, bool detect = false,
                  std::uint32_t follow = kNoTarget) {
        return map_.scan_sweep.drop(x, y, radius, duration, player, detect, follow);
    }
    void follow_scans();
    bool scan_reveals(int32_t player, Fixed x, Fixed y, bool need_detect) const {
        for (const ScanSweep::Scan& s : map_.scan_sweep.all()) {
            if (s.player < 0 || player < 0 || !are_allied(s.player, player)) continue;
            if (need_detect && !s.detect) continue;
            const Fixed dx = x - s.x, dy = y - s.y;
            if (dx * dx + dy * dy <= sq(s.radius)) return true;
        }
        return false;
    }

    NavGrid& nav() { return nav_; }
    const NavGrid& nav() const { return nav_; }
    const std::vector<std::uint16_t>& nav_claims() const { return map_.nav_claims; }

    TerrainMap& placement() { return placement_; }
    const TerrainMap& placement() const { return placement_; }
    bool can_place_past_hidden(const TerrainMap& t, int fx, int fy, int fw, int fh, bool ignore_buildable) const;
    bool repair_target_ok(uint32_t worker, uint32_t target) const;

    void set_separation(bool on) { rules_.separation = on; }
    bool separation() const { return rules_.separation; }

    void set_fog_acquire(bool on) { rules_.fog_acquire = on; }
    bool spatial_grid() const { return grid_on_; }
    bool fog_acquire() const { return rules_.fog_acquire; }
    bool target_sort() const { return rules_.target_sort; }

    void set_attack_windup(bool on) { rules_.attack_windup = on; }
    bool attack_windup() const { return rules_.attack_windup; }
    void set_projectile_travel(bool on) { rules_.projectile_travel = on; }
    bool projectile_travel() const { return rules_.projectile_travel; }
    void enable_point_defense(bool on = true) { rules_.point_defense_enabled = on; }
    bool point_defense_enabled() const { return rules_.point_defense_enabled; }
    void set_train_affordability(bool on) { rules_.train_affordability = on; }
    bool train_affordability() const { return rules_.train_affordability; }
    void set_reserve_supply(bool on) { rules_.reserve_supply = on; }
    bool reserve_supply() const { return rules_.reserve_supply; }
    void set_turn_limit(bool on) { rules_.turn_limit = on; }
    bool turn_limit() const { return rules_.turn_limit; }
    void set_acceleration(bool on) { rules_.acceleration = on; }
    bool acceleration() const { return rules_.acceleration; }
    void set_arc_movement(bool on) { rules_.arc_movement = on; }
    bool arc_movement() const { return rules_.arc_movement; }

    void set_leash(bool on, Fixed radius = Fixed(), Fixed reset = Fixed());
    Fixed leash_radius() const { return rules_.leash_radius; }
    void set_call_for_help(Fixed radius, Fixed period);
    void set_attack_reveal(Fixed seconds) { rules_.attack_reveal_time = seconds; }
    Fixed attack_reveal_time() const { return rules_.attack_reveal_time; }
    int last_progress_tick() const { return last_progress_tick_; }
    bool leash() const { return rules_.leash; }
    void set_backswing(bool on) { rules_.backswing = on; }
    bool backswing() const { return rules_.backswing; }
    void set_fire_while_moving(bool on) { rules_.fwm = on; }
    bool visible_to(int32_t player, const Unit& target, const Unit* first = nullptr) const;

    void register_watchtower(uint32_t tower_id, Fixed capture_radius, bool same_cliff = false,
                             bool skip_uncommandable = false);
    void configure_watchtowers(Fixed capture_radius, bool same_cliff, bool skip_uncommandable);
    void update_watchtowers();

    std::uint16_t* nav_claim_slot(int x, int y);
    bool claim_nav_cell(int x, int y, bool over_ff = false);
    bool release_nav_cell(int x, int y);
    bool wall_corner_old() const { return !rules_.wall_corner; }
    bool wall_fit_radius_old() const { return !rules_.wall_fit; }
    void set_wall_rules(bool corner, bool fit);
    void set_wall_gap_slack(bool on) { rules_.wall_gap_slack = on; }
    void set_wall_fit_tol(bool on) { rules_.wall_fit_tol = on; }
    void arm_spawner(uint32_t id) {
        if (id < units_.size()) arm_spawner_on_completion(units_[id]);
    }
    void set_crowd_chain_wait(int ticks) { rules_.crowd_chain_wait = ticks < 0 ? 0 : ticks; }
    int crowd_chain_wait() const { return rules_.crowd_chain_wait; }
    Fixed wall_gap_slack() const { return rules_.wall_gap_slack ? kNavGapSlack : Fixed(); }
    Fixed wall_fit_radius(const Unit& u) const {
        if (!rules_.wall_fit || u.inner_radius.raw() <= 0 || u.inner_radius >= u.radius) return u.radius;
        return u.inner_radius;
    }
    void mark_footprint_corners(const std::vector<std::pair<int, int>>& cells, Fixed cut);
    void register_destructible(uint32_t unit_id, int cx0, int cy0, int cx1, int cy1);
    void register_destructible_cells(uint32_t unit_id, const std::vector<std::pair<int, int>>& cells);
    void register_footprint_block(uint32_t id);
    void update_destructibles();

    void register_conjoined_group(std::vector<uint32_t> members, int32_t debris_proto = -1) {
        if (members.size() >= 2) map_.conjoined.push_back(Conjoined{std::move(members), false, debris_proto});
    }
    void update_conjoined();

    std::size_t set_conjoined_debris_proto(int32_t proto) {
        for (Conjoined& g : map_.conjoined) g.debris_proto = proto;
        return map_.conjoined.size();
    }
    std::size_t conjoined_count() const { return map_.conjoined.size(); }

    void return_dead_carry();

    void release_dead_creep_sources();
    struct CreepHold {
        int32_t idx = -1;
        int32_t radius = 0;
        bool toggled = false;
        std::string type;
    };
    static CreepHold creep_hold(const Unit& u);
    void creep_follow_type(Unit& u, const CreepHold& was);

    int winner() const;

    int refresh_defeats();
    int32_t alliance_key(int32_t p) const {
        const int32_t t = team_of(p);
        return t >= 0 ? t : -(p + 2);
    }
    int32_t winning_team() const;

private:
    void tap_cast(std::uint32_t id, std::uint32_t ability, std::uint32_t target) { events_.tap_cast(id, ability, target); }
    void tap_death(std::uint32_t victim, std::uint32_t killer) { tap_death(victim, killer, combat_.damage_owner); }
    void tap_death(std::uint32_t victim, std::uint32_t killer, std::int32_t player);
    using ChargePool = sim::ChargePool;
    static bool unit_pool_stays(const ChargePool& p);
    int32_t charge_pool_owner(const ChargePool& p) const;
    const ChargePool* find_charge_pool(int32_t player, const std::string& link) const;
    ChargePool* find_charge_pool_mut(int32_t player, const std::string& link) {
        return const_cast<ChargePool*>(find_charge_pool(player, link));
    }
    void step_restocks(Fixed dt);
    void put_down_survivors();
    void spend_train_row(int32_t player, const TrainRow& row);
    void run_train_effect(EffectRef effect, uint32_t producer, const std::vector<uint32_t>& delivered);
    ChargePool fresh_charge_pool(int32_t player, const std::string& link, int32_t start, int32_t max, int start_ticks,
                                 int use_ticks) const;
    ChargePool& open_charge_pool(int32_t player, const std::string& link, int32_t start, int32_t max, int start_ticks,
                                 int use_ticks);
    int charge_link_birth(const std::string& link) const;
    static void advance_charge_pool(ChargePool& p, int now);
    void emit_death_reveal(const Unit& victim, uint32_t killer);

    void step_hangar(Carrier& c, Fixed dt);
    void step_escorts(Carrier& c);
    void step_staggered_launch(Carrier& c, const Unit& host, uint32_t target, Fixed dt);
    void arm_spawner_on_completion(Unit& u);

    static constexpr int32_t kNovaCooldownSlot = -1000;

 public:
    Fixed site_half_extent(const Unit& proto) const;
    bool site_blocked(const Unit& proto, Fixed x, Fixed y, uint32_t skip) const;
    bool site_reserved(const Unit& proto, Fixed x, Fixed y, int32_t player, uint32_t skip_builder) const;
    void evict_from_site(const Unit& structure, uint32_t builder, const std::vector<std::pair<int, int>>* closed = nullptr);
    void train_exit_point(const Unit& producer, Fixed unit_radius, Fixed& ox, Fixed& oy) const;
    bool body_overlaps_blocked(Fixed cx, Fixed cy, Fixed r) const;
    bool nearest_open_spot(Fixed& x, Fixed& y, Fixed r, bool avoid_nospawn = false) const;
    bool ground_nospawn_at(Fixed x, Fixed y) const;
 private:

    std::vector<Unit> units_;
    std::vector<uint32_t> scan_ids_;
    size_t scan_count() const { return in_step_ ? scan_ids_.size() : units_.size(); }
    uint32_t scan_id(size_t k) const { return in_step_ ? scan_ids_[k] : uint32_t(k); }
    static bool spatial_grid_default();
    bool grid_on_ = spatial_grid_default();
    bool grid_live_ = false;
    bool grid_audit_ = false;
    mutable uint64_t grid_queries_ = 0;
    mutable uint64_t grid_stale_ = 0;
    SpatialGrid grid_;
    Fixed grid_max_radius_, grid_max_sight_, grid_max_detect_;
    mutable std::vector<uint32_t> grid_cands_;
    void grid_build();
    void grid_bounds(const Unit& u) {
        if (u.radius > grid_max_radius_) grid_max_radius_ = u.radius;
        if (const Fixed s = unit_sight(u, u.sight); s > grid_max_sight_) grid_max_sight_ = s;
        if (u.detect_range > grid_max_detect_) grid_max_detect_ = u.detect_range;
    }
    void grid_touch(const Unit& u) {
        if (!grid_live_ || !grid_.contains(u.id)) return;
        grid_.move(u.id, u.x, u.y);
        grid_bounds(u);
    }
    void grid_add(const Unit& u) {
        if (!grid_live_) return;
        grid_.insert(u.id, u.x, u.y);
        grid_bounds(u);
    }
    void grid_audit() const;
    std::vector<Player> players_;
    Player no_bank_;
    std::vector<Fixed> supply_ceiling_;
    void morph_become(Unit& u, int32_t proto, bool vitals);
    void morph_vitals(Unit& u, int32_t proto);
    void morph_finish(Unit& u);
    std::uint64_t log_presentation(std::uint32_t tag, bool stop, std::uint64_t instance, std::uint32_t source,
                                   std::uint32_t target, Fixed sx, Fixed sy, Fixed tx, Fixed ty, std::int32_t player);
    std::uint64_t log_effect_edge(std::uint32_t tag, bool stop, std::uint64_t instance, const EffectContext& ctx);
    void log_cast_start(const Unit& u, const AbilityDef& ab, const EffectContext& ctx);

    void step_research(Fixed dt);
    void add_knockback(uint32_t target, Fixed vx, Fixed vy, Fixed distance, Fixed duration);
    static void apply_stat_delta(Unit& u, StatKind stat, Fixed d);
    static Fixed chrono_dt(const Unit& u, Fixed dt) {
        return u.chrono_timer.raw() > 0 ? dt * u.chrono_mult : dt;
    }
    std::vector<Unit> spawn_protos_;
    int32_t egg_proto_ = -1;
    static bool sep_drifted(const Unit& m, Fixed qx, Fixed qy);
    void sep_grid_fill(const std::vector<uint32_t>& ids, const std::vector<Fixed>& px, const std::vector<Fixed>& py,
                       Fixed& max_r);
    void sep_grid_near(const Unit& m, Fixed half, Fixed& qx, Fixed& qy, bool after, uint32_t last);
    std::array<Stance, 256> stance_{};
    bool stance_any_ = false;
    static bool shield_delay_any_drop() {
        static const bool k = std::getenv("OMC_SHIELD_DELAY_ANY_DROP_OLD") != nullptr;
        return k;
    }
    static void note_shield_hit(Unit& u, Fixed vitals_before) {
        if (!shield_delay_any_drop() && u.shields_max.raw() > 0 && u.hp + u.shields < vitals_before) u.shield_since_hit = Fixed();
    }
    Fixed response_clamp(const Unit& u, Fixed eff, std::uint8_t kind) const;
    void on_unit_damaged(const Unit& u, Fixed vitals_before);
    void answer_fatal(const Unit& u, std::uint8_t kind);
    static bool behavior_end_old();
    static void set_down(Unit& u);
    struct LiftPose {
        Fixed h, up, down, ramp, hold_t;
        bool held = false;
    };
    static LiftPose lift_pose(const Unit& u) { return {u.lift_h, u.lift_up, u.lift_down, u.lift_ramp, u.lift_hold_t, u.lift_held}; }
    static bool carry_lift(Unit& to, const LiftPose& p);
    static bool other_lift(const Unit& u, const BehaviorInstance* but);
    static void lift_expired(Unit& u, const BehaviorInstance& b);
    static bool boost_end_old();
    static void end_boost(Unit& u, BehaviorInstance& b);
    void end_behavior(Unit& u, BehaviorInstance& b, bool moved = false);
    void start_moved_behavior(const Unit& from, Unit& to, BehaviorInstance& b);
    static void behavior_stats_end(Unit& u, BehaviorInstance& b);
    void queue_behavior_final(const Unit& u, const BehaviorInstance& b) {
        if (!owner_needs_met(u, b)) return;
        if (b.fx_final != kNoEffect)
            effect_state_.behavior_fx.push_back(
                {b.fx_final, u.id, b.fx_caster, b.fx_origin, b.fx_px, b.fx_py, b.fx_has_point, b.fx_frame_tag, !u.alive, b.rv_frames[0], b.rv_frames[1]});
    }
    int crew_size(uint32_t building) const;
    bool work_on_site(const Unit& site, Unit& worker, Fixed dt);
    void leave_site(const Unit& site, uint32_t worker);
    CmdError last_error_ = CmdError::None;
    int32_t last_error_player_ = -1;
    void refuse(int32_t player, CmdError e) { last_error_ = e; last_error_player_ = player; }
    bool cancel_pending_at(std::size_t idx);
    bool missile_flying(std::uint32_t id) const;
    void step_turret_aims();
    bool turret_aim_pending(std::uint32_t unit) const;
    static bool regen_off(const Unit& u, bool BehaviorInstance::*flag);
    std::vector<VeterancyDef> vet_defs_;
    std::deque<AbilityDef> abilities_;
    std::vector<EffectNode> effects_;
    EffectRef ensure_weapon_effect();
    CreepSystem creep_;
    std::unordered_map<std::string, std::vector<std::pair<int32_t, int32_t>>> creep_masks_;
    NavGrid nav_;
    std::vector<Fixed> level_heights_;
    TerrainMap placement_;
    Rng rng_;
    std::vector<std::string> deferred_cmds_;
    std::vector<std::pair<uint32_t, Order>> deferred_fired_;
    int order_morph_failures_ = 0;
    uint64_t seed_ = 1;
    int tick_ = 0;
    OrderSink* order_sink_ = nullptr;
    TrainSink* train_sink_ = nullptr;
    StatSink* stat_sink_ = nullptr;
    bool in_step_ = false;
    struct OwnerNeed {
        int32_t player;
        std::string requirement;
        bool met;
    };
    mutable std::vector<OwnerNeed> owner_needs_;
    mutable int owner_needs_tick_ = -1;
    bool reporting() const { return order_sink_ != nullptr && !in_step_; }
    void report_command(uint32_t id, const Command& c) {
        if (reporting()) order_sink_->on_command(tick_, id, c);
    }
    int last_progress_tick_ = 0;

    uint32_t acquire_target(const Unit& u, Fixed max_range = Fixed(), bool leashed = false) const;
    bool search_sees(std::uint8_t mode, int32_t player, const Unit& u) const {
        if (mode == 0 || player < 0) return true;
        bool vis = are_allied(u.player, player) ||
                   (!((u.burrowed || u.cloaked_effective()) && !detected_by(player, u)) && visible_to(player, u));
        return mode == 1 ? vis : !vis;
    }
    bool detected_by(int32_t player, const Unit& target) const {
        if (scan_reveals(player, target.x, target.y, true)) return true;
        if (revealed_by_behavior(player, target, true)) return true;
        auto detects = [&](const Unit& d) {
            if (!d.alive || d.detect_range.raw() <= 0 || !are_allied(d.player, player) || detection_suppressed(d)) return false;
            if (power_disabled(d) || aboard_unseeing(d)) return false;
            const Fixed dx = d.x - target.x, dy = d.y - target.y;
            return dx * dx + dy * dy <= sq(d.detect_range);
        };
        if (grid_live_) {
            if (grid_audit_) grid_audit();
            const Fixed half = grid_max_detect_ + Fixed::from_int(1);
            return grid_.any_in(target.x - half, target.y - half, target.x + half, target.y + half,
                                [&](uint32_t id) { return detects(units_[id]); });
        }
        for (const Unit& d : units_)
            if (detects(d)) return true;
        return false;
    }
    Fixed move_step(Unit& u, Fixed dt, Fixed brake_dist = Fixed::from_raw(-1));
    Fixed top_speed(const Unit& u) const;
    bool move_unit_toward(Unit& u, Fixed gx, Fixed gy, Fixed step);
    bool move_unit_toward_impl(Unit& u, Fixed gx, Fixed gy, Fixed step);
    bool move_unit_direct(Unit& u, Fixed gx, Fixed gy, Fixed step);
    void plan_unit_path(Unit& u, Fixed gx, Fixed gy, int gcx, int gcy);
    PathAsk path_ask(const Unit& u, Fixed gx, Fixed gy) const;
    void solve_paths_ahead();
    struct WallGuard;
    void glide_idle(Unit& u, Fixed step);
    void step_builder_fidget(Fixed dt);
    void release_after_build();
    void refund_land_addon(Unit& u);
    void cancel_glide(Unit& u);
    void cancel_relocation(Unit& u);
    void drop_parked(Unit& u);
    void prune_grounded(const Unit& u, std::vector<Order>& q) const;
    bool wait_to_land(uint32_t id, Fixed x, Fixed y);
    void step_land_wait(Unit& u);
    bool advance_turn(Unit& u, Fixed tx, Fixed ty, Fixed fire_arc_deg = Fixed());
    bool advance_turret(Unit& u, Fixed tx, Fixed ty, Fixed fire_arc_deg);
    void apply_separation();
    void separate_anchors(bool by_grid);
    void separate_walkers(std::vector<uint32_t>& sep_list, std::vector<Fixed>& sep_px, std::vector<Fixed>& sep_py, std::vector<Fixed>& sep_pr, bool by_grid);
    void separate_arrivals(std::vector<uint32_t>& sep_list, bool by_grid);
    void release_pushed();
    void separate_idle(std::vector<uint32_t>& sep_list, bool by_grid);
    void separate_flyers(std::vector<uint32_t>& sep_list);
    void separate_from_idle(std::vector<uint32_t>& sep_list, std::vector<Fixed>& sep_px, std::vector<Fixed>& sep_py, std::vector<Fixed>& sep_pr);
    void limit_separation();
    void step_gather(Unit& u, Fixed dt);
    struct Harvest;
    void unstick_bodies();
    struct Cast;
    void step_cast(Unit& u, Fixed dt);
    static bool unit_timers_old();
    void step_unit_timers(Unit& u, Fixed dt);
    bool step_unit_life(Unit& u, Fixed dt);
    bool step_unit_morph(Unit& u, Fixed dt);
    bool step_unit_behaviors(Unit& u, Fixed dt);
    struct UnitOrders;
    void step_unit_queue(Unit& u, Fixed dt);
    struct Engage;
    void step_unit_engage(Unit& u, Fixed dt);
    void step_pending_spawns();
    struct FxStop;
    void execute_effect(EffectRef ref, const EffectContext& ctx, int depth = 0);
    void effect_enum_area(const EffectNode& n, const EffectContext& ctx, int depth);
    void effect_random_point_in_circle(const EffectNode& n, const EffectContext& ctx, int depth);
    void effect_issue_order(const EffectNode& n, const EffectContext& ctx, int depth);
    void effect_teleport(const EffectNode& n, const EffectContext& ctx);
    void effect_launch_missile(const EffectNode& n, const EffectContext& ctx, int depth);
    void effect_create_persistent(const EffectNode& n, const EffectContext& ctx, int depth);
    void effect_create_unit(const EffectNode& n, const EffectContext& ctx, int depth);
    void effect_reveal(const EffectNode& n, const EffectContext& ctx, FxStop& fx_stop);
    void effect_force(const EffectNode& n, const EffectContext& ctx);
    void effect_phase_shift(const EffectNode& n, const EffectContext& ctx);
    void effect_inject(const EffectNode& n, const EffectContext& ctx);
    void effect_damage(const EffectNode& n, const EffectContext& ctx);
    void effect_redirect_passengers(const EffectNode& n, const EffectContext& ctx, int depth);
    void effect_modify_vitals(const EffectNode& n, const EffectContext& ctx);
    void effect_apply_behavior(const EffectNode& n, const EffectContext& ctx, int depth, FxStop& fx_stop);
    void effect_destroy_persistent(const EffectNode& n, const EffectContext& ctx, int depth, bool with_waiting = false);
    void effect_cancel_order(const EffectNode& n, const EffectContext& ctx);
    void effect_modify_unit_flags(const EffectNode& n, const EffectContext& ctx);
    void effect_transfer_behavior(const EffectNode& n, const EffectContext& ctx);
    void effect_remove_behavior(const EffectNode& n, const EffectContext& ctx);
    struct EffectRun;
    static constexpr int kMaxEffectDepth = 32;
    bool root_is_point_cast(EffectRef root, int depth = 0) const;
    void step_production(Fixed dt);
    void step_worker_builds();
    bool give_back_orders(const WorkerBuild& wb);
    void forget_orders(uint32_t builder);
    void step_construction(Unit& u, Fixed dt);
    static constexpr std::size_t kAllPersistents = std::size_t(-1);
    struct Tick;
    struct Persisting;
    void step_persistents(Fixed dt, std::size_t only = kAllPersistents);
    void step_healers(Fixed dt);
    void step_charge();
    void step_bunker_fire(Fixed dt);
    void fire_from_hold(uint32_t passenger, uint32_t transport, int only = -1);
    void fire_free_slot(Unit& u, std::uint8_t slot);
    void step_auras();
    void step_power();
    void step_cloak_field();
    static Fixed behavior_speed_mult(const Unit& u);
    static Fixed behavior_weapon_bonus(const Unit& u, std::uint32_t target_attrs);
    static bool behavior_stunned(const Unit& u);
    static bool behavior_rooted(const Unit& u);
    void award_kill_xp(Unit& killer, int64_t victim_xp);
    static Fixed dist2(const Unit& a, const Unit& b) {
        return sq_sum(a.x - b.x, a.y - b.y);
    }
    MoveScratch scratch_;
    EventLog events_;
    static WorldRules start_rules();
    WorldRules rules_ = start_rules();
    CombatState combat_;
    EffectState effect_state_;
    ProductionState production_;
    MapObjects map_;
};

}
