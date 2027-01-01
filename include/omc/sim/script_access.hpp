#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "omc/sim/world.hpp"

namespace omc::sim {

inline constexpr std::uint8_t kTurnInPlace = 1;

struct HeldBehavior {
    std::int32_t applied = 0;
    std::int32_t innate = 0;
    std::int32_t max_stack = 1;
    bool built = false;
};

struct QueuedUnit {
    std::size_t at = 0;
    std::uint32_t producer = kNoTarget;
    std::int32_t player = 0;
    std::string type;
    std::int32_t count = 1;
    std::int64_t ticks = 0;
};

struct ScriptAccess {
    static HeldBehavior behavior(const World& world, std::uint32_t unit, std::uint32_t tag);
    static void credit_behavior(World& world, std::uint32_t unit, EffectRef ref, std::uint32_t caster, std::int32_t player);
    static void give_launchers(World& world, Unit& u);
    static void drop_hangar_switch(World& world, std::uint32_t carrier);
    static void own_wing(World& world, const Carrier& c);
    static void set_hangar_limits(World& world, const std::string& catalog_id, const std::vector<std::pair<std::string, int>>& upgrades);
    static void limit_hangar(World& world, Carrier& c);
    static void recall_wing(World& world, const Carrier& c);
    static uint32_t wing_target(const World& world, const Carrier& c);
    static void give_placed_launchers(World& world);
    static void hold_ground(World& world, std::uint32_t unit);
    static void change_owner(World& world, Unit& u, std::int32_t to, bool take_upgrades);
    static bool turn_in_place(World& world, Unit& u, Fixed x, Fixed y);
    static bool turning_in_place(World& world, Unit& u);
    static bool leave_ground(World& world, std::uint32_t unit);
    static bool leave_ground_to_move(World& world, std::uint32_t unit);
    static bool leave_ground_to_change(World& world, const Unit& u, const Unit& next);
    static int remove_innate(World& world, std::uint32_t unit, std::uint32_t tag);
    static Fixed ability_cooldown(const World& world, std::uint32_t caster, std::uint32_t tag);
    static std::int64_t queue_left(const World& world, std::uint32_t producer);
    static Fixed group_cooldown(const World& world, std::uint32_t caster, std::uint32_t group);
    static Fixed shared_cooldown(const World& world, std::uint32_t caster, std::int32_t slot);
    static void set_ability_cooldown(World& world, std::uint32_t caster, std::uint32_t tag, Fixed left);
    static void set_ability_enabled(World& world, std::uint32_t unit, std::uint32_t tag, std::uint32_t orders, bool on);
    static void tap_stage(World& world, const TapStage& s);
    static void set_value(Unit& u, ScriptValue which, Fixed value);
    static void change_form(World& w, Unit& u, std::int32_t proto, bool type, bool vitals);
    static void tap_morph(World& world, const Unit& u, std::int32_t stage);
    static std::size_t forms_begun(const World& world, std::uint32_t unit);
    static void tap_burrow_end(World& world, std::uint32_t unit);
    static void name_form(World& world, std::uint32_t unit, const std::string& ability);
    static std::vector<TapStage> take_stages(World& world);
    static void set_shot_tap(World& world, bool on);
    static std::vector<TapShot> take_shots(World& world);
    static void set_carry_behaviors(World& world, std::map<std::uint32_t, EffectRef> m);
    static void take_custom_load(World& world, Unit& u, const Unit& node);
    static void drop_custom_load(World& world, Unit& u);
    static bool cargo_stays_in_hold(World& w, Unit& u);
    static void die_with_carrier(World& w, Unit& u);
    static void note_death(World& w, const Unit& u) { w.tap_death(u.id, kNoTarget, -1); }
    static void add_charges_used(World& world, std::int32_t player, const CastChargeSpec& spec, std::int64_t used);
    static void spend_energy(World& world, std::uint32_t unit, Fixed amount);
    static bool set_queue_progress(World& world, std::uint32_t producer, std::int32_t index, std::int32_t percent);
    static void set_building_progress(World& world, std::uint32_t unit, std::int32_t percent);
    static void run_effect(World& world, EffectRef ref, const EffectContext& ctx);
    static void destroy_effects(World& world, std::uint32_t src, Fixed x, Fixed y, Fixed radius, std::int32_t max_count);
    static bool created_through(const World& world, EffectRef node, std::uint32_t ability, std::uint32_t behavior);
    static void carry_along(World& world);
    static std::uint32_t target_in_reach(const World& world, const Unit& body);
    static void set_workers_last(World& world, std::uint32_t players);
    static std::vector<QueuedUnit> queued_units(const World& world);
    static std::int64_t train_ticks(const World& world, std::uint32_t producer, Fixed time, bool apart);
    static void cancel_queued(World& world, std::size_t at);
    static std::string queued_type(const World& world, std::uint32_t producer, std::int32_t index);
};

}
