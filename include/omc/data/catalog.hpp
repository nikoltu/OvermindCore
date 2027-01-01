#pragma once

#include "omc/core/env_once.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "omc/core/xml.hpp"
#include "omc/data/authored.hpp"
#include "omc/data/ability_records.hpp"
#include "omc/data/actor_records.hpp"
#include "omc/data/behavior_records.hpp"
#include "omc/data/effect_records.hpp"
#include "omc/data/morph_records.hpp"
#include "omc/data/production_records.hpp"
#include "omc/data/strings.hpp"
#include "omc/data/unit_records.hpp"
#include "omc/data/weapon_records.hpp"

namespace omc::casc {
class Storage;
}

namespace omc::data {

struct CatalogShare {
    CatalogShare();
    ~CatalogShare();
    CatalogShare(const CatalogShare&) = delete;
    CatalogShare& operator=(const CatalogShare&) = delete;
};

bool unload_card_old();

class Catalog {
public:
    struct Entry {
        std::string tag;
        std::string id;
        std::string parent;
        bool is_default = false;
        std::vector<core::XmlNode> own;
        std::vector<std::uint16_t> own_decl;
        std::uint16_t decl_seen = 0;
        std::vector<std::pair<std::string, std::string>> attrs;

        const std::string* attr(const std::string& key) const {
            for (const auto& [k, v] : attrs)
                if (k == key) return &v;
            return nullptr;
        }
    };

    void load_melee(const casc::Storage& store);

    void load_files(const casc::Storage& store,
                    const std::vector<std::string>& basenames);

    const std::vector<std::string>& load_skips() const { return load_skips_; }

    static const std::vector<std::string>& unlisted_families() { return unlisted_families_; }
    static void clear_unlisted_families() { unlisted_families_.clear(); }

    void load_strings(const casc::Storage& store);

    void load_root_files(const casc::Storage& store,
                         const std::vector<std::string>& roots,
                         const std::vector<std::string>& basenames);

    static std::optional<std::unordered_set<std::string>> ids_in_roots(const casc::Storage& store, const std::vector<std::string>& roots);

    void load_campaign(const casc::Storage& store,
                       const std::vector<std::string>& campaign_roots,
                       const std::string& mission_local_root = "");

    void load_missing_only(const casc::Storage& store, const std::vector<std::string>& roots);

    static std::vector<std::string> dependency_data_roots(const casc::Storage& store,
                                                          const std::vector<std::string>& dependencies,
                                                          std::vector<std::string>* base_mods = nullptr);
    const std::vector<std::string>& mission_roots() const { return mission_roots_; }
    std::uint64_t data_stamp() const { return data_stamp_; }

    static std::unique_ptr<Catalog> layer_over(const Catalog& base);
    const Catalog* layered_on() const { return under_; }
    void write_over(const std::string& family, const std::string& id, const std::string& path, const std::string& value);
    std::string value_at(const std::string& family, const std::string& id, const std::string& path) const;
    std::size_t load_dependencies(const casc::Storage& store, const std::vector<std::string>& dependencies, bool mission = false,
                                  const std::string& map_folder = {});
    std::size_t unload_dependencies();

    void load_strings_text(const std::string& text) { strings_.load_text(text); }

    void load_ai_scripts(const casc::Storage& store);
    const std::string* ai_script(const std::string& path) const {
        if (under_) return under_->ai_script(path);
        const auto it = ai_scripts_.find(path);
        return it == ai_scripts_.end() ? nullptr : &it->second;
    }
    const StringTable& strings() const { return under_ ? under_->strings() : strings_; }

    void load_assets(const casc::Storage& store);
    std::string resolve_asset(const std::string& ref) const { return under_ ? under_->resolve_asset(ref) : assets_.resolve(ref); }
    std::string resolve_asset(const std::string& ref, const std::string& race,
                              const std::string& skin = std::string()) const {
        return under_ ? under_->resolve_asset(ref, race, skin) : assets_.resolve(ref, race, skin);
    }

    using ConsoleSkinModels = data::ConsoleSkinModels;
    std::string expand_entry_tokens(const std::string& family, const std::string& id,
                                    std::string v) const;
    ConsoleSkinModels console_skin_models(const std::string& skin_id, const std::string& race = std::string()) const;

    std::optional<std::string> console_skin_featured_image(const std::string& skin_id) const;

    std::optional<std::string> button_display_name(const std::string& button_id) const;
    std::optional<std::string> button_hotkey(const std::string& button_id, int row = -1, int col = -1) const;
    void set_hotkey_profile(std::string suffix, bool grid) {
        hotkey_suffix_ = std::move(suffix);
        hotkey_grid_ = grid;
    }
    const std::string& hotkey_suffix() const { return hotkey_suffix_; }
    bool hotkey_grid() const { return hotkey_grid_; }
    void load_hotkeys(const casc::Storage& store, const std::vector<std::string>& roots);
    void load_hotkeys_text(const std::string& text) { hotkeys_.load_text(text); }
    const StringTable& hotkeys() const { return under_ ? under_->hotkeys() : hotkeys_; }
    std::optional<std::string> unit_display_name(const std::string& unit_id) const;
    std::optional<std::string> button_tooltip(const std::string& button_id) const;
    std::optional<std::string> unit_life_armor_name(const std::string& unit_id) const;
    std::optional<std::string> ability_display_name(const std::string& ability_id) const;

    void ingest(const std::vector<uint8_t>& xml);
    void merge(core::XmlNode root);
    void ingest_named(const casc::Storage& store, const std::vector<std::string>& names);

    const Entry* find(const std::string& family, const std::string& id) const;

    std::vector<std::string> ids(const std::string& family) const;

    using FieldReadLog = std::set<std::pair<std::string, std::string>>;
    void set_field_read_log(FieldReadLog* log) const { field_read_log_ = log; }
    void set_field_touch_log(FieldReadLog* log) const { field_touch_log_ = log; }
    FieldReadLog authored_field_pairs() const;

    const core::XmlNodeList& resolved(const std::string& family, const std::string& id) const;
    std::size_t memory_bytes(std::size_t* entries, std::size_t* resolved_cache) const;

    std::optional<std::string> scalar(const std::string& family,
                                      const std::string& id,
                                      const std::string& field) const;
    std::optional<double> scalar_num(const std::string& family,
                                     const std::string& id,
                                     const std::string& field) const;

    std::vector<std::string> array_links(const std::string& family,
                                         const std::string& id,
                                         const std::string& field) const;

    int own_declaration_count(const std::string& family, const std::string& id) const {
        const Entry* e = find(family, id);
        return e ? int(e->decl_seen) : 0;
    }

    const std::string* first_own_value(const std::string& family, const std::string& id, const std::string& field) const {
        const Entry* e = find(family, id);
        if (!e) return nullptr;
        for (const core::XmlNode& n : e->own)
            if (n.name == field) return n.attr("value");
        return nullptr;
    }

    static std::string family_of(const std::string& tag);

    const std::string* const_value(const std::string& id) const;

    std::string expand_actor_tokens(const std::string& in, const std::string& unit_name,
                                    const std::string& self_id) const;

    std::string actor_unit_name(const std::string& actor_id, const std::string& family) const;
    const std::unordered_map<std::string, std::string>& consts() const {
        return under_ ? under_->consts() : consts_;
    }

    using UnitStats = data::UnitStats;
    UnitStats unit_stats(const std::string& unit_id) const;

    std::optional<int> weapon_damage(const std::string& weapon_id) const;

    std::optional<double> weapon_radius_split_no_splash(const std::string& weapon_id) const;

    using PointDefense = data::PointDefense;
    std::optional<PointDefense> point_defense_of(const std::string& unit_id) const;

    std::optional<int> weapon_hit_count(const std::string& weapon_id) const;

    bool ability_flag(const std::string& abil_id, const std::string& flag) const;

    std::string ability_command_requirement(const std::string& abil_id,
                                            const std::string& cmd_index) const;

    std::string button_requirement(const std::string& abil_id,
                                   const std::string& cmd_index) const;

    using CommandCardSlot = data::CommandCardSlot;
    using CommandCardLayout = data::CommandCardLayout;
    std::vector<CommandCardLayout> unit_command_cards(const std::string& unit_id) const;

    std::vector<std::pair<std::string, std::string>>
    unit_ability_commands(const std::string& unit_id) const;

    std::string cabil_effect_link(const std::string& abil_id) const;

    std::optional<std::string> button_icon(const std::string& button_id) const;
    std::optional<std::string> ability_set_id(const std::string& abil_id) const;
    std::optional<std::string> ability_redirect_target(const std::string& abil_id) const;
    std::optional<std::string> behavior_info_icon(const std::string& behavior_id) const;
    using CursorLook = data::CursorLook;
    std::optional<CursorLook> cursor_look(const std::string& cursor_id) const;

    using AbilityCardButton = data::AbilityCardButton;
    std::vector<AbilityCardButton> unit_ability_card_buttons(const std::string& unit_id) const;

    using AbilityAutocast = data::AbilityAutocast;
    AbilityAutocast ability_autocast(const std::string& abil_id) const;
    bool ability_automatic(const std::string& abil_id) const;
    std::vector<std::string> morph_finish_autocast_off(const std::string& abil_id) const;

    std::map<std::string, int> weapon_attribute_bonus(const std::string& weapon_id) const;

    std::string weapon_effect_id(const std::string& weapon_id) const;

    std::optional<std::string> weapon_damage_effect_id(const std::string& weapon_id) const;

    double weapon_armor_reduction(const std::string& weapon_id) const;

    std::pair<double, double> weapon_random_delay(const std::string& weapon_id) const;

    bool unit_has_worker_rally(const std::string& unit_id) const;
    bool rally_command_serves_workers(const std::string& abil_id, const std::string& command) const;

    bool mover_placement_bit(const std::string& mover_id, const char* slot, const char* bit) const;

    bool unit_type_validator_rejects(const std::string& validator_id, const std::string& unit_id) const;

    bool unit_rally_exempt(const std::string& unit_id) const;

    double weapon_range_slop(const std::string& weapon_id) const {
        return scalar_num("CWeapon", weapon_id, "RangeSlop").value_or(1.0);
    }

    double weapon_fire_arc_deg(const std::string& weapon_id) const;

    bool effect_damage_hidden(const std::string& effect_id) const {
        auto v = scalar("CEffect", effect_id, "Visibility");
        return v && *v == "Hidden";
    }
    double effect_armor_reduction(const std::string& effect_id) const;

    std::optional<int> effect_damage(const std::string& effect_id) const {
        return effect_damage(effect_id, 0);
    }

    std::optional<double> effect_damage_f(const std::string& effect_id) const {
        if (auto id = damage_effect_id(effect_id, 0)) return effect_amount(*id);
        return std::nullopt;
    }

    std::string effect_subclass(const std::string& effect_id) const;

    std::vector<std::string> effect_set_children(const std::string& effect_id) const {
        return array_links("CEffect", effect_id, "EffectArray");
    }

    bool ability_transfers_selection(const std::string& abil_id) const;

    std::optional<double> effect_amount(const std::string& effect_id) const;
    using EnumAreaSpec = data::EnumAreaSpec;
    std::optional<EnumAreaSpec> effect_enum_area(const std::string& effect_id) const;

    using BounceSpec = data::BounceSpec;
    std::optional<BounceSpec> weapon_bounce(const std::string& weapon_id) const;

    std::uint8_t effect_search_affiliation(const std::string& effect_id) const;

    std::uint8_t effect_search_planes(const std::string& effect_id) const;

    using SplashFilters = data::SplashFilters;
    SplashFilters weapon_splash_filters(const std::string& weapon_id) const;

    bool effect_search_same_cliff(const std::string& effect_id) const;

    bool effect_search_offset_by_radius(const std::string& effect_id) const;

    bool effect_search_excludes_structure(const std::string& effect_id) const;
    std::uint8_t effect_search_rocks(const std::string& effect_id) const;

    std::optional<double> effect_life_change(const std::string& effect_id) const {
        return effect_life_change(effect_id, 0);
    }

    std::optional<double> effect_energy_fraction(const std::string& effect_id) const {
        return effect_energy_fraction(effect_id, 0);
    }

    std::optional<double> effect_flat_energy_change(const std::string& effect_id) const;
    using VitalChange = data::VitalChange;
    VitalChange effect_vital_change(const std::string& effect_id) const;
    std::optional<VitalChange> effect_energy_vital_change(const std::string& effect_id) const;

    using BehaviorBuff = data::BehaviorBuff;
    std::optional<BehaviorBuff> behavior_buff(const std::string& behavior_id) const;

    std::optional<std::string> effect_control_transfer_behavior(const std::string& effect_id) const;

    using DamageResponse = data::DamageResponse;
    DamageResponse behavior_damage_response(const std::string& behavior_id) const;

    using DeathResponse = data::DeathResponse;
    DeathResponse behavior_death_response(const std::string& behavior_id) const;
    bool behavior_buff_flag(const std::string& behavior_id, const std::string& flag) const;

    std::vector<std::string> effect_apply_behaviors(const std::string& effect_id) const;

    bool behavior_no_damage_dealt(const std::string& behavior_id) const;

    std::optional<double> effect_apply_duration(const std::string& effect_id) const;

    std::optional<std::string> effect_apply_behavior(const std::string& effect_id) const {
        return effect_apply_behavior(effect_id, 0);
    }

    std::optional<std::string> effect_movement_slow_behavior(const std::string& effect_id) const;

    using PlacedObstacleSpec = data::PlacedObstacleSpec;
    std::optional<PlacedObstacleSpec> placed_obstacle_spec(const std::string& abil_id) const;

    using SpawnOwner = data::SpawnOwner;
    using CreateUnitSpec = data::CreateUnitSpec;

    std::optional<CreateUnitSpec> effect_create_unit(const std::string& effect_id) const {
        return effect_create_unit(effect_id, 0);
    }

    using AttackSpawnSpec = data::AttackSpawnSpec;
    std::optional<AttackSpawnSpec> attack_spawn_of(const std::string& unit_id) const;

    using InterceptorMagSpec = data::InterceptorMagSpec;
    std::optional<InterceptorMagSpec> interceptor_magazine_of(const std::string& unit_id) const;
    std::vector<double> effect_launch_periods(const std::string& effect_id) const;

    using NovaLaunchSpec = data::NovaLaunchSpec;
    std::optional<NovaLaunchSpec> nova_launch_of(const std::string& unit_id) const;

    using PersistentSpec = data::PersistentSpec;
    std::optional<PersistentSpec> effect_persistent(const std::string& effect_id) const {
        return effect_persistent(effect_id, 0);
    }

    using MorphSpec = data::MorphSpec;
    std::optional<MorphSpec> morph_spec(const std::string& abil_id) const;
    std::vector<std::string> next_forms(const std::string& unit_id) const;
    using MorphFieldFold = std::function<double(const std::string& field, double base)>;
    std::optional<MorphSpec> morph_spec(const std::string& abil_id, const MorphFieldFold& fold) const;

    using MergeSpec = data::MergeSpec;
    std::optional<MergeSpec> merge_spec(const std::string& abil_id) const;

    using BuildSpec = data::BuildSpec;
    std::optional<BuildSpec> build_spec(const std::string& abil_id) const;

    int footprint_place_cells(const std::string& footprint_id) const;

    using SpawnBehavior = data::SpawnBehavior;
    std::optional<SpawnBehavior> spawn_behavior(const std::string& behavior_id) const;

    std::optional<SpawnBehavior> unit_spawn_behavior(const std::string& unit_id) const;

    std::optional<double> effect_vital_fraction(const std::string& effect_id,
                                                const std::string& vital) const;

    std::optional<double> repair_time(const std::string& unit_id) const {
        if (auto v = scalar_num("CUnit", unit_id, "RepairTime")) return *v;
        return std::nullopt;
    }

    float unit_display_height(const std::string& unit_id) const {
        if (auto v = scalar_num("CUnit", unit_id, "Height")) return float(*v);
        return 0.0f;
    }

    std::optional<std::string> unit_wireframe_image(const std::string& unit_id) const;
    std::optional<std::string> unit_hero_icon(const std::string& unit_id) const;

    struct ActorRule {
        std::string head, subject, sub;
        std::vector<std::pair<std::string, std::string>> filters;
        std::string verb;
        std::vector<std::string> args;
        std::string target;
    };

    std::vector<ActorRule> actor_rules(const std::string& actor_id,
                                       const std::string& family = "CActorUnit", bool with_macros = true) const;

    using ActorSubscription = data::ActorSubscription;
    const std::vector<ActorSubscription>& actors_on(const std::string& head, const std::string& subject,
                                                    const std::string& sub) const;

    std::vector<std::pair<std::string, const std::vector<ActorSubscription>*>> actors_by_mark() const;

    using MorphTransition = data::MorphTransition;
    std::optional<MorphTransition> morph_transition(const std::string& to_unit) const;
    std::pair<double, double> morph_actor_section(const std::string& abil_id) const;
    std::string ability_point_marker(const std::string& abil_id) const;

    std::optional<std::array<int, 3>> ability_rally_color(const std::string& ability_id) const;

    std::string unit_rally_ability(const std::string& unit_id) const;

    std::array<float, 3> unit_render_scale(const std::string& unit_id) const;

    std::optional<int> cargo_size(const std::string& unit_id) const {
        if (auto v = scalar_num("CUnit", unit_id, "CargoSize")) return int(*v);
        return std::nullopt;
    }

    std::string unit_subgroup_alias(const std::string& unit_id) const {
        auto a = scalar("CUnit", unit_id, "SubgroupAlias");
        return a && !a->empty() ? *a : unit_id;
    }
    std::string unit_select_alias(const std::string& unit_id) const {
        auto a = scalar("CUnit", unit_id, "SelectAlias");
        return a && !a->empty() ? *a : unit_id;
    }
    std::optional<int> unit_subgroup_priority(const std::string& unit_id) const {
        if (auto v = scalar_num("CUnit", unit_id, "SubgroupPriority")) return int(*v);
        return std::nullopt;
    }

    double watchtower_capture_range() const {
        return scalar_num("CAbil", "TowerCapture", "Range").value_or(0.0);
    }

    bool watchtower_same_cliff() const;

    double detector_range(const std::string& unit_id) const;

    double footprint_place_radius(const std::string& fp_id) const;

    double creep_source_radius(const std::string& unit_id) const;

    std::string creep_source_footprint(const std::string& unit_id, const char* field) const;

    std::string unit_toggled_creep_source(const std::string& unit_id) const;

    double toggled_creep_radius(const std::string& unit_id) const;
    double toggled_creep_period(const std::string& unit_id) const;
    std::vector<std::pair<int, int>> toggled_creep_footprint_offsets(const std::string& unit_id) const;

    static int footprint_row_y(int miny, int maxy, int r) {
        const int h = maxy - miny;
        return h > 0 ? miny + (h - 1 - r) : miny + r;
    }

    std::vector<std::pair<int, int>> footprint_place_offsets(const std::string& fp_id) const;

    std::vector<std::pair<int, int>> creep_source_footprint_offsets(const std::string& unit_id) const;

    std::vector<std::pair<int, int>> unit_pathing_footprint_offsets(const std::string& unit_id) const;

    std::vector<std::pair<int, int>> doodad_pathing_footprint_offsets(const std::string& doodad_type) const;

    bool footprint_has_layer(const std::string& fp_id, const char* layer_name) const;

    std::vector<std::vector<std::pair<double, double>>> footprint_shape_rings(
        const std::string& fp_id, std::vector<int>* border_weights_out = nullptr,
        double* shape_radius_out = nullptr) const;

    bool footprint_has_shape(const std::string& fp_id) const {
        return !footprint_shape_rings(fp_id).empty();
    }

    double footprint_shape_radius(const std::string& fp_id) const;

    double footprint_corner_cut(const std::string& fp_id) const;
    double footprint_inset(const std::string& fp_id) const;

    std::vector<std::uint32_t> footprint_corner_cuts4(const std::string& fp_id) const;

    std::vector<std::uint32_t> unit_footprint_corner_cuts4(const std::string& unit_id) const {
        const std::optional<std::string> fp = scalar("CUnit", unit_id, "Footprint");
        return fp ? footprint_corner_cuts4(*fp) : std::vector<std::uint32_t>{};
    }

    std::vector<std::pair<double, double>> unit_board_ring(const std::string& unit_id) const;

    double unit_footprint_corner_cut(const std::string& unit_id) const {
        const std::optional<std::string> fp = scalar("CUnit", unit_id, "Footprint");
        return fp ? footprint_corner_cut(*fp) : 0;
    }

    double unit_body_radius(const std::string& unit_id, double authored_radius) const;

    int footprint_min_border_weight(const std::string& fp_id) const;

    bool unit_placement_grid_phase(const std::string& unit_id, double& fx, double& fy) const;

    void footprint_grid_phase(const std::string& fp_id, double minx, double miny, double maxx,
                              double maxy, double& fx, double& fy) const;

    std::vector<std::pair<int, int>> footprint_shape_offsets(const std::string& fp_id) const;

    bool footprint_shape_bitmap_disjoint(const std::string& fp_id) const;

    std::vector<std::pair<int, int>> footprint_shape_occupancy(const std::string& fp_id) const;

    std::vector<std::pair<int, int>> doodad_shape_footprint_offsets(
        const std::string& doodad_type) const;

    std::vector<std::pair<int, int>> doodad_nav_footprint_offsets(const std::string& doodad_type) const;

    std::vector<std::pair<int, int>> footprint_body_offsets(const std::string& fp_id, bool nav) const;

    std::vector<std::pair<int, int>> unit_shape_footprint_offsets(const std::string& unit_id) const;

    std::vector<std::pair<int, int>> unit_nav_footprint_offsets(const std::string& unit_id) const;

    std::vector<std::pair<int, int>> pathing_footprint_offsets(const std::string& footprint_id,
                                                              const char* layer_name = "Place",
                                                              bool include_aux = false,
                                                              const std::string* only_chars = nullptr) const;

    bool unit_can_build_addon(const std::string& unit_id) const;

    std::string merge_ability(const std::string& unit_id) const;

    bool structure_requires_vespene(const std::string& unit_id) const;

    std::string burrow_ability(const std::string& unit_id) const;

    std::string unburrow_ability(const std::string& unit_id) const;

    std::string burrowed_variant(const std::string& unit_id) const;

    const std::string& burrowed_form(const std::string& unit_id) const;

    using LiftSpec = data::LiftSpec;
    std::optional<LiftSpec> liftoff_spec(const std::string& abil_id) const;
    std::optional<std::pair<float, float>> actor_host_forward(const std::string& actor_id,
                                                              const std::string& family = "CActorModel") const;
    using HostAttach = data::HostAttach;
    std::optional<HostAttach> actor_host_attach(const std::string& actor_id, const std::string& family = "CActorModel") const;
    std::string liftoff_ability(const std::string& unit_id) const;

    std::string land_ability(const std::string& unit_id) const;
    std::string landed_form(const std::string& unit_id) const;

    std::string liftoff_target(const std::string& unit_id) const;

    int race_food_ceiling(const std::string& race_id) const;
    int race_starting_resource(const std::string& race_id, const char* resource) const;
    using StartSlot = data::StartSlot;
    std::vector<StartSlot> race_start_roster(const std::string& race_id) const;
    int race_starting_unit_count(const std::string& race_id, const std::string& unit_id) const;
    bool unit_flag(const std::string& unit_id, const char* name) const;
    std::string depot_lower_ability(const std::string& unit_id) const {
        return morph_button_ability(unit_id, "Lower");
    }
    std::string morph_button_ability(const std::string& unit_id, const std::string& face) const;

    using PhaseShiftInfo = data::PhaseShiftInfo;
    std::vector<std::string> walk_effect_set(const std::string& start) const;
    using PhaseShiftSpec = data::PhaseShiftSpec;
    PhaseShiftSpec phase_shift_spec(const std::string& abil_id) const;
    PhaseShiftInfo phase_shift_ability(const std::string& unit_id) const;

    using MassRecallInfo = data::MassRecallInfo;
    MassRecallInfo mass_recall_ability(const std::string& unit_id) const;

    using RecallSpec = data::RecallSpec;
    std::optional<RecallSpec> recall_spec(const std::string& abil_id) const;

    bool effect_flag_set(const std::string& id, const char* name) const;
    bool weapon_hidden(const std::string& id) const;

    std::vector<std::string> equipped_weapons(const std::string& unit_id,
                                              bool include_disabled = false) const;

    struct WeaponSwitch {
        std::string behavior;
        std::string requirement;
        std::vector<std::string> enable, disable;
        bool conditional = false;
    };
    const std::vector<WeaponSwitch>& weapon_switches(const std::string& unit_id) const;
    std::vector<std::string> equipped_weapons(const std::string& unit_id, const std::vector<WeaponSwitch>& active) const;
    bool weapon_links_cooldown(const std::string& id) const;

    bool hidden_sibling_covers_min_range(const std::string& unit_id, const std::string& weapon) const;

    std::string unit_toggled_weapon(const std::string& unit_id) const;

    bool weapon_disabled(const std::string& id) const;

    bool behavior_has_state(const std::string& beh, const char* name) const;
    bool persistent_applies_stun(const std::string& root) const;
    bool behavior_raises_air(const std::string& beh) const;
    using AirLift = data::AirLift;
    AirLift persistent_airlift(const std::string& root) const;
    bool persistent_applies_airlift(const std::string& root) const;

    using RevelationInfo = data::RevelationInfo;
    RevelationInfo reveal_ability(const std::string& abil_id) const;

    RevelationInfo oracle_revelation_ability(const std::string& unit_id) const;

    using GravitonBeamInfo = data::GravitonBeamInfo;
    GravitonBeamInfo graviton_beam_ability(const std::string& unit_id) const;

    std::optional<double> yankback_mover_flighttime(const std::string& mover_id) const;

    std::optional<double> yank_pull_of_ability(const std::string& ab) const;

    using AbductInfo = data::AbductInfo;
    AbductInfo abduct_ability(const std::string& unit_id) const;

    std::optional<double> abduct_pull_time(const std::string& abil_id) const;

    using InjectInfo = data::InjectInfo;
    using InjectSpec = data::InjectSpec;
    InjectSpec inject_spec(const std::string& abil_id) const;
    InjectInfo inject_ability(const std::string& unit_id) const;

    using MuleCalldownSpec = data::MuleCalldownSpec;
    MuleCalldownSpec mule_calldown_spec(const std::string& abil_id) const;

    using CreepTumorInfo = data::CreepTumorInfo;
    CreepTumorInfo creep_tumor_ability(const std::string& unit_id) const;

    using AutoTurretInfo = data::AutoTurretInfo;
    AutoTurretInfo auto_turret_ability(const std::string& unit_id) const;

    using InfestedTerranInfo = data::InfestedTerranInfo;
    InfestedTerranInfo infested_terran_spec(const std::string& abil_id) const;
    InfestedTerranInfo infested_terran_ability(const std::string& unit_id) const;

    using AbilInfoRow = data::AbilInfoRow;
    std::vector<AbilInfoRow> ability_info_rows(const std::string& abil_id) const;
    std::optional<AbilInfoRow> ability_info_row(const std::string& abil_id,
                                                const std::string& index) const;

    using TrainProduct = data::TrainProduct;
    bool unit_carries_ability(const std::string& unit_id, const std::string& abil_id) const;

    bool trained_by_spawner(const std::string& unit_id) const;
    bool calldown_magazine(const std::string& ability_id) const {
        const Entry* e = find("CAbil", ability_id);
        return e && e->tag == "CAbilArmMagazine" && !scalar("CAbil", ability_id, "CalldownEffect").value_or("").empty();
    }
    using RangeRing = data::RangeRing;
    const std::vector<RangeRing>& unit_range_rings(const std::string& unit_id) const;
    const std::vector<double>& minimap_range_rings(const std::string& unit_id) const;
    std::optional<double> ability_range_ring(const std::string& abil_id) const;
    bool calldown_ammo_unit(const std::string& unit_id) const;
    bool hangar_fighter(const std::string& unit_id) const;
    std::vector<TrainProduct> unit_train_products(const std::string& producer_id) const;

    std::vector<TrainProduct> unit_warp_products(const std::string& producer_id) const;

    std::string morph_finish_behavior(const std::string& abil_id) const;

    using MorphAbilityCost = data::MorphAbilityCost;
    MorphAbilityCost morph_ability_cost(const std::string& abil_id) const;

    bool behavior_is_permanent(const std::string& beh_id) const;

    std::string warpable_power_behavior(const std::string& unit_id) const;

    using BuildProduct = data::BuildProduct;
    std::vector<BuildProduct> unit_build_products(const std::string& worker_id) const;

    using ResearchInfo = data::ResearchInfo;
    std::vector<std::string> research_slots(const std::string& abil_id) const;
    std::string research_slot_upgrade(const std::string& abil_id, const std::string& index) const {
        if (auto r = ability_info_row(abil_id, index)) return r->upgrade;
        return {};
    }
    double research_slot_time(const std::string& abil_id, const std::string& index) const {
        if (auto r = ability_info_row(abil_id, index)) return r->time;
        return 0;
    }
    float unit_facing_radians(const std::string& unit_id) const;

    ResearchInfo research_slot_info(const std::string& abil_id, const std::string& index) const;

    ResearchInfo research_info(const std::string& upgrade_id) const;

    const std::set<std::string>& carded_ability_commands() const;

    std::optional<int> resource_ideal_harvesters(const std::string& unit_id) const;

    std::optional<double> resource_return_delay(const std::string& unit_id) const;

    int resource_harvest_amount(const std::string& unit_id) const;

    std::optional<double> resource_harvest_time(const std::string& unit_id) const;

    int resource_content(const std::string& unit_id) const;
    std::string resource_carry_behavior(const std::string& unit_id) const;

    std::string resource_exhausted_alert(const std::string& unit_id) const;

    std::string transport_ability(const std::string& unit_id) const;

    using LoadRule = data::LoadRule;
    LoadRule transport_load_rule(const std::string& unit_id) const;

    bool transport_flag(const std::string& unit_id, const char* name) const;
    bool transport_player_hold(const std::string& unit_id) const { return transport_flag(unit_id, "PlayerHold"); }
    bool transport_unload_targeted(const std::string& unit_id) const;
    double transport_field(const std::string& unit_id, const char* field) const;
    double transport_load_range(const std::string& unit_id) const;
    using TurretSpec = data::TurretSpec;
    std::optional<TurretSpec> turret(const std::string& turret_id) const;
    std::string weapon_turret(const std::string& unit_id, const std::string& weapon_id) const;
    int transport_capacity(const std::string& unit_id, const char* limit = "TotalCargoSpace") const;

    int unit_fog_visibility(const std::string& unit_id) const;

    bool is_harvest_ability(const std::string& ability_id) const {
        const Entry* e = find("CAbil", ability_id);
        return e && e->tag == "CAbilHarvest";
    }

    using PeonBuildMode = data::PeonBuildMode;
    PeonBuildMode worker_build_mode(const std::string& unit_id) const;

    std::optional<std::string> train_morph_unit(const std::string& unit_id) const;

    bool unit_commandable(const std::string& unit_id) const;

    bool footprint_layer_flag(const std::string& footprint_id, const char* layer_name, const char* sign,
                              const char* flag) const;
    std::vector<std::pair<int, int>> near_resources_offsets(const std::string& unit_id) const;
    std::vector<std::pair<int, int>> near_resources_check_offsets(const std::string& unit_id) const;

    bool requires_creep(const std::string& unit_id) const;

    std::vector<std::pair<int, int>> creep_check_offsets(const std::string& unit_id) const;

    std::string footprint_set_chars(const std::string& footprint_id, const char* layer_name, const char* sign,
                                    const char* flag) const;

    std::vector<std::pair<int, int>> creep_forbidden_offsets(const std::string& unit_id) const;

    std::vector<std::pair<int, int>> placement_nospawn_offsets(const std::string& unit_id) const;

    std::vector<std::pair<int, int>> placement_nobuild_offsets(const std::string& unit_id) const;

    using UnitPower = data::UnitPower;

    std::string power_link(const std::string& beh) const;
    int power_source_level(const std::string& beh) const;
    bool power_field_link(const std::string& link) const;
    UnitPower unit_power(const std::string& unit_id) const;
    double warp_progress_rate(const std::string& unit_id, int power_level) const;

    bool power_source_reaches_higher(const std::string& unit_id) const;

    double power_source_radius(const std::string& unit_id) const { return unit_power(unit_id).radius; }

    bool requires_power(const std::string& unit_id) const;

    std::vector<std::string> unpowered_enabled_abilities(const std::string& unit_id) const;

    bool disables_abils_unpowered(const std::string& unit_id) const;

    double creep_source_period(const std::string& unit_id) const;

    bool radar_disabled_while_constructing(const std::string& unit_id) const;

    double radar_range(const std::string& unit_id) const;

    using ShieldRegen = data::ShieldRegen;
    ShieldRegen shield_regen(const std::string& unit_id) const;

    using SalvageSpec = data::SalvageSpec;
    SalvageSpec salvage_spec(const std::string& abil_id) const;

    std::optional<double> cloak_drain(const std::string& behavior_id) const;

    std::string behavior_weapon_enable(const std::string& behavior_id) const;

    std::vector<std::pair<double, double>> weapon_splash(const std::string& weapon_id) const;

    using ArcSplash = data::ArcSplash;
    std::vector<ArcSplash> weapon_arc_splash(const std::string& weapon_id) const;

    std::optional<double> missile_speed(const std::string& weapon_id) const;
    std::optional<double> effect_missile_speed(const std::string& effect_id) const;
    std::string weapon_missile_effect(const std::string& weapon_id) const;
    using MissileMover = data::MissileMover;
    std::vector<MissileMover> effect_missile_movers(const std::string& effect_id, const char* field = "Movers") const;
    double weapon_turret_yaw_rate(const std::string& unit_id) const;
    double weapon_turret_yaw_start(const std::string& unit_id) const;

    std::optional<std::string> weapon_missile_model_id(const std::string& weapon_id) const;
    std::optional<std::string> weapon_missile_model_id(const std::string& weapon_id, std::string* actor_out) const;
    using MissileAnim = data::MissileAnim;
    std::optional<MissileAnim> weapon_missile_anim(const std::string& weapon_id) const;
    std::optional<std::string> weapon_impact_model_id(const std::string& weapon_id) const;
    std::string weapon_impact_attach_methods(const std::string& weapon_id) const;
    std::optional<std::string> weapon_impact_reaction_id(const std::string& weapon_id, const std::string& surface) const;
    std::optional<std::string> weapon_launch_model_id(const std::string& weapon_id) const;

    const std::vector<core::XmlNode>& singleton_fields(const std::string& family) const;

    const std::vector<core::XmlNode>* tag_default_nodes(const std::string& tag) const {
        if (under_) return under_->tag_default_nodes(tag);
        auto it = tag_defaults_.find(tag);
        return it == tag_defaults_.end() ? nullptr : &it->second;
    }
    bool ability_disables_class(const std::string& abil, const std::string& cls) const;
    const std::vector<core::XmlNode>* tag_default_indexed_nodes(const std::string& tag) const {
        if (under_) return under_->tag_default_indexed_nodes(tag);
        auto it = tag_default_indexed_.find(tag);
        return it == tag_default_indexed_.end() ? nullptr : &it->second;
    }
    std::optional<double> refund_fraction(const std::string& abil_id, const std::string& resource) const;
    using OffCreepDecay = data::OffCreepDecay;
    OffCreepDecay off_creep_decay(const std::string& unit_id) const;
    double death_off_creep_radius(const std::string& unit_id) const;
    bool requires_off_creep(const std::string& req) const;
    int requirement_ceiling(const std::string& req) const;
    int unit_race_index(const std::string& unit_id) const;
    using HarvestSpec = data::HarvestSpec;
    HarvestSpec harvest_spec(const std::string& unit_id, const std::string& resource = "Minerals") const;
    std::vector<std::vector<std::string>> actor_progress_stages(const std::string& id) const;
    std::string progress_actor_for_build(const std::string& build_abil) const;
    using BeamActor = data::BeamActor;
    std::optional<BeamActor> beam_for_effect(const std::string& effect_id) const;
    using WarpBirth = data::WarpBirth;
    std::optional<std::array<float, 3>> actor_tint(const std::string& unit_id, const std::string& terms_prefix,
                                                   const std::string& terms_contains) const;
    std::optional<float> unit_anim_blend_time(const std::string& unit_id) const;
    std::vector<std::string> minimap_priority_order() const;
    using CloakTransition = data::CloakTransition;
    std::optional<CloakTransition> cloak_transition(const std::string& from, const std::string& to) const;
    std::string actor_cloak_model() const;
    std::string minimap_render_priority(const std::string& unit_id) const;
    double unit_damage_flash_ms() const;
    using SelectionLook = data::SelectionLook;
    SelectionLook selection_look() const;
    using OverrideColor = data::OverrideColor;
    OverrideColor override_color(const std::string& index) const;
    using MinimapColors = data::MinimapColors;
    MinimapColors minimap_colors() const;
    using MinimapLook = data::MinimapLook;
    std::optional<MinimapLook> unit_minimap_icon(const std::string& unit_id) const;
    using HallucinationLook = data::HallucinationLook;
    std::optional<HallucinationLook> hallucination_look() const;
    std::string build_ability_of(const std::string& structure) const;
    std::optional<std::string> tag_default_scalar(const std::string& tag,
                                                  const std::string& field) const;

private:
    struct TwoSlot { std::string link; bool present = false; bool dead = false; };
    std::vector<TwoSlot> resolve_array_slots(const std::string& family,
                                             const std::string& id,
                                             const std::string& field,
                                             const std::string& expand_as = std::string()) const;

    struct SlotWrite {
        const core::XmlNode* node;
        std::string self;
    };
    struct NodeSlot { std::vector<SlotWrite> writes; bool dead = false; };
    std::vector<NodeSlot> resolve_node_slots(const std::string& family,
                                             const std::string& id,
                                             const std::string& field,
                                             const std::string& expand_as = std::string()) const;

    mutable FieldReadLog* field_read_log_ = nullptr;
    mutable FieldReadLog* field_touch_log_ = nullptr;
    const core::XmlNodeList& resolve_chain(const std::string& family, const std::string& id) const;
    std::string sibling_actor_family(const std::string& family, const std::string& id) const;
    std::vector<std::string> load_skips_;
    void forget_derived();
    std::optional<std::string> written_text(const std::string& button_id, const std::string& field) const;
    const Catalog& ground() const { return under_ ? *under_ : *this; }
    static std::uint64_t next_data_stamp();
    std::uint64_t data_stamp_ = next_data_stamp();
    const Catalog* under_ = nullptr;
    bool add_only_ = false;
    std::set<std::string> add_only_new_;
    std::vector<std::string> dependency_roots_loaded_;
    std::vector<std::string> dependency_strings_;
    static std::vector<std::string> unlisted_families_;
    using IdMap = std::unordered_map<std::string, Entry>;
    std::unordered_map<std::string, IdMap> families_;
    std::unordered_map<std::string, std::vector<std::string>> family_order_;
    std::unordered_map<std::string, std::string> consts_;
    std::unordered_map<std::string, std::vector<core::XmlNode>> singletons_;
    std::unordered_map<std::string, std::vector<core::XmlNode>> tag_defaults_;
    std::unordered_map<std::string, std::vector<core::XmlNode>> tag_default_indexed_;
    StringTable strings_;
    struct DataSet {
        std::unordered_map<std::string, IdMap> families;
        std::unordered_map<std::string, std::vector<std::string>> family_order;
        std::unordered_map<std::string, std::string> consts;
        std::unordered_map<std::string, std::vector<core::XmlNode>> singletons, tag_defaults, tag_default_indexed;
        StringTable strings, hotkeys;
    };
    std::vector<std::string> mission_roots_;
    std::shared_ptr<DataSet> melee_data_;
    void swap_data(DataSet& other);
    void fill_from(const DataSet& other);
    void load_campaign_chain(const casc::Storage& store, const std::vector<std::string>& mods, const std::vector<std::string>& roots);
    StringTable hotkeys_;
    std::string hotkey_suffix_;
    bool hotkey_grid_ = false;
    std::map<std::string, std::string> ai_scripts_;
    StringTable assets_;

    mutable std::unordered_map<std::string, core::XmlNodeList> resolved_cache_;
    mutable std::unordered_map<std::string, std::vector<core::XmlNode>> resolved_copies_;
    mutable std::unordered_map<std::string, std::string> burrowed_forms_;
    mutable std::unordered_map<std::string, std::vector<WeaponSwitch>> weapon_switches_;
    std::vector<WeaponSwitch> read_weapon_switches(const std::string& unit_id) const;
    mutable std::unordered_set<std::string> spawner_trained_;
    mutable bool spawner_trained_built_ = false;
    mutable std::unordered_set<std::string> calldown_ammo_;
    mutable bool calldown_ammo_built_ = false;
    mutable std::unordered_set<std::string> hangar_fighters_;
    mutable bool hangar_fighters_built_ = false;
    mutable std::unordered_set<std::string> power_field_links_;
    mutable bool power_field_links_built_ = false;
    mutable std::unordered_map<std::string, std::vector<RangeRing>> range_rings_;
    mutable std::unordered_map<std::string, double> abil_rings_;
    mutable std::unordered_map<std::string, std::vector<double>> minimap_rings_;
    mutable bool range_rings_built_ = false;
    void build_range_rings() const;
    mutable std::unordered_map<std::string, std::vector<ActorSubscription>> actors_on_;
    mutable bool actors_on_built_ = false;

    mutable std::unordered_map<std::string, std::string> actor_by_unit_;
    mutable bool actor_by_unit_built_ = false;
    void ensure_actor_by_unit() const;
    mutable std::set<std::string> carded_cmds_;
    mutable bool carded_cmds_built_ = false;

    template <class T, class Extract>
    std::optional<T> walk_effect_first(
        const std::string& effect_id, int depth, Extract&& extract,
        const std::function<std::optional<T>(const std::string&, int)>& trailing = {}) const;

    template <class T>
    std::optional<T> walk_damage_tree(
        const std::string& effect_id, int depth,
        const std::function<std::optional<T>(const std::string&)>& at_damage,
        const std::function<T(T, const std::string&)>& periodic) const;

    std::optional<int> effect_damage(const std::string& effect_id, int depth) const;
    std::optional<double> effect_life_change(const std::string& effect_id, int depth) const;
    std::optional<double> effect_energy_fraction(const std::string& effect_id, int depth) const;
    std::optional<std::string> effect_apply_behavior(const std::string& effect_id, int depth) const;
    std::optional<CreateUnitSpec> effect_create_unit(const std::string& effect_id, int depth) const;
    std::optional<PersistentSpec> effect_persistent(const std::string& effect_id, int depth) const;
    std::optional<double> apply_behavior_duration(const std::string& effect_id, int depth) const;
    std::optional<std::pair<double, double>> area_damage_radius(const std::string& effect_id,
                                                               int depth) const;
    std::optional<std::string> damage_effect_id(const std::string& effect_id,
                                                int depth) const;
    std::vector<std::string> switch_effects(const std::string& effect_id) const;
    static std::string expand_id(std::string v, const std::string& id);
};

template <class V>
class DataCache {
public:
    std::unordered_map<std::string, V>& of(const Catalog& cat) {
        if (stamp_ != cat.data_stamp()) {
            held_.clear();
            stamp_ = cat.data_stamp();
        }
        return held_;
    }

private:
    std::uint64_t stamp_ = 0;
    std::unordered_map<std::string, V> held_;
};

}
