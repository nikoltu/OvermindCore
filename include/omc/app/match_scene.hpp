#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "omc/rules/ability.hpp"
#include "omc/app/creep_engulf.hpp"
#include "omc/app/effect_actor_host.hpp"
#include "omc/app/flyer_helper.hpp"
#include "omc/app/ground_cut.hpp"
#include "omc/app/shield_flare.hpp"
#include "omc/app/water_heights.hpp"
#include "omc/data/actor_catalog.hpp"
#include "omc/data/catalog.hpp"
#include "omc/formats/m3.hpp"
#include "omc/formats/placed_objects.hpp"
#include "omc/render/actor.hpp"
#include "omc/render/actor_rules.hpp"
#include "omc/render/clip_memory.hpp"
#include "omc/render/cloak_look.hpp"
#include "omc/render/fog_field.hpp"
#include "omc/render/scene.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

struct CameraRig;
struct FogView;
struct MatchContext;
struct MatchSound;
struct MeleeLayout;
struct OrderRules;

struct MatchScene {
    struct WaterLook {
        bool resolved = false, has = false, receive_shadows = false;
        float color_falloff = 0, specularity = 0, specular_scaler = 0, reflectivity_power = 0, min_reflection = 0;
        float reflection_distortion = 0, refraction_distortion = 0, uv_rotate = 0;
        float tiling[2] = {0.125f, 0.125f};
        float scroll[4] = {0.03f, 0.03f, -0.03f, -0.03f};
        float caustics_falloff = 0, caustics_tiling = 0, caustics_fps = 0;
    };

    struct WaterBody {
        const formats::Model* source = nullptr;
        formats::Model fx;
        std::vector<formats::Model> caustics;
    };

    struct WaterPart {
        std::string type;
        float z = 0.0f;
        WaterLevel start;
        formats::Model model;
        WaterBody body;
    };

    struct PickPose {
        const formats::Model* model = nullptr;
        render::Mat4 world;
        int seq = -1;
        float time_ms = 0.0f;
        std::uint64_t frame = 0;
        std::array<float, 3> tint = {1.0f, 1.0f, 1.0f};
        float opacity = 1.0f;
    };

    struct Corpse {
        const formats::Model* model = nullptr;
        int seq = -1;
        float time_ms = 0.0f;
        int turns = 0;
        float length_ms = 0.0f;
        float x = 0.0f, y = 0.0f, z = 0.0f;
        std::array<float, 3> scale = {1.0f, 1.0f, 1.0f};
        int player = -1;
        int fog_visibility = 0;
        render::Mat4 orient = render::Mat4::identity();
        bool dead = false;
        bool hold = false;
    };

    struct DeathSplat {
        formats::Model mesh;
        std::uint64_t mesh_key = 0;
        float x = 0.0f, y = 0.0f;
        float age_ms = 0.0f, attack_ms = 0.0f, hold_ms = 0.0f, decay_ms = 0.0f;
        int seq = -1;
        float length_ms = 0.0f;
        int player = -1;
        int fog_visibility = 0;
        float opacity() const;
    };

    struct DoodadDraw {
        bool ready = false;
        formats::PlacedDoodad src;
        const formats::Model* model = nullptr;
        render::Mat4 world;
        std::uint64_t seed = 0;
        int seq = -1;
        const render::VariationTakes* takes = nullptr;
        render::VariationWalk walk;
        std::uint8_t thin_at = 0;
    };

    struct FxDecal {
        formats::Model mesh;
        std::uint64_t key = 0;
        std::vector<float> sig;
        std::uint64_t frame = 0;
        int seq = -1;
        float attack_ms = 0.0f, hold_ms = 0.0f, decay_ms = 0.0f;
    };

    struct ImpactFx {
        const formats::Model* model = nullptr;
        int seq = -1;
        float time_ms = 0.0f, length_ms = 0.0f;
        float x = 0.0f, y = 0.0f, z = 0.0f;
        float yaw = 0.0f;
        float scale = 1.0f;
        int player = -1;
        std::uint64_t serial = 0;
        std::uint32_t host = 0xffffffffu;
        float host_dyaw = 0.0f;
    };

    struct EffectDoodad {
        const formats::Model* model = nullptr;
        std::string model_id;
        int seq[3] = {-1, -1, -1};
        int phase = 0;
        float time_ms = 0.0f;
        int turns = 0;
        float blend_ms = 0.0f;
        std::uint64_t serial = 0;
        float x = 0.0f, y = 0.0f, z = 0.0f, yaw = 0.0f;
        int player = -1;
    };

    struct BeamFx {
        const formats::Model* model = nullptr;
        std::uint32_t attacker = 0xFFFFFFFFu, target = 0xFFFFFFFFu;
        std::uint8_t slot = 0;
        bool continuous = false, heal = false;
        float scale = 1.0f;
        int seq[3] = {-1, -1, -1};
        int phase = 0;
        float time_ms = 0.0f;
        int turns = 0;
        float idle_ms = 0.0f;
        float keep_ms = 1000.0f;
        int beam_bone = -1;
        int player = -1;
        float to[3] = {0, 0, 0};
        const char* site = nullptr;
        bool held = false;
        bool point = false;
    };

    struct BurnFx {
        int state = -1;
        std::vector<int> points;
        double start_ms = 0.0;
    };

    struct SeenShot { render::SceneInstance inst; double last_ms = 0.0; float trail_s = 0.0f; };

    struct SpentFx { render::SceneInstance inst; double start_ms = 0.0; float life_ms = 0.0f; };

    struct MorphShow {
        const formats::Model* model = nullptr;
        int seq = -1;
        float len_ms = 0.0f;
        double delay_s = 0.0;
        int stand_seq = -1;
        float stand_ms = 0.0f;
    };

    struct ZoneBed {
        std::string actor;
        float x = 0.0f, y = 0.0f;
        formats::Model bed;
    };

    struct BlobShadowSpec {
        float alpha = 0.0f;
        float peak = 1.0f;
        float radius_pct = 0.0f;
        float fade_in_s = 0.0f;
        bool ok = false;
    };
    struct MissileLook {
        int seq = -1;
        bool forever = false;
        int then_seq = -1;
        float blend_ms = 0.0f;
        std::array<float, 3> scale = {1.0f, 1.0f, 1.0f};
    };
    static constexpr std::uint32_t kNoFxHost = 0xffffffffu;

    MatchScene() = default;
    MatchScene(const MatchScene&) = delete;
    MatchScene& operator=(const MatchScene&) = delete;

    std::unordered_map<std::string, std::vector<std::vector<std::string>>> construction_ladders;
    render::CloakModelLook cloak_look;
    render::CloakTransitions cloak_tx;
    int cloak_look_bound = 0;
    double cloak_clock_ms = 0.0;
    mutable int cloak_enemy_look = -1;
    render::FogField creep_coverage;
    formats::Model creep_model;
    std::uint64_t creep_drawn_checksum = 0;
    bool creep_model_built = false;
    std::uint64_t creep_model_gen = 0;
    std::vector<float> creep_engulf_level;
    double creep_engulf_clock_ms = -1.0;
    int creep_engulf_ready = -1;
    render::ActorDriver driver;
    std::unique_ptr<data::ActorCatalog> actors;
    mutable std::map<std::string, std::vector<std::pair<std::string, std::string>>> model_swaps;
    std::map<std::string, render::ActorRules> rules;
    DeathValidatorCache death_validators;
    std::unordered_map<std::string, std::string> nova_ability_by_unit;
    std::unordered_map<std::string, std::string> nova_body_by_unit;
    std::unordered_map<std::string, std::string> nova_blast_by_unit;
    std::vector<sim::World::NovaBody> nova_prev;
    const formats::Model* ground = nullptr;
    std::uint32_t ground_piece_region = 0xffffffffu;
    const formats::Model* water = nullptr;
    const formats::Model* roads = nullptr;
    std::array<float, 4> water_rgba = {1.0f, 1.0f, 1.0f, 1.0f};
    WaterLook water_look;
    WaterBody water_body;
    std::vector<std::string> water_types;
    float water_z_offset = 0.0f;
    std::vector<std::unique_ptr<WaterPart>> water_parts;
    WaterStates water_states;
    campaign::GroundState script_ground;
    double script_ground_tick = 0.0;
    GroundCuts* ground_cuts = nullptr;
    std::vector<render::SceneInstance> cliffs_shown;
    std::vector<std::uint8_t> map_water_xml;
    std::vector<render::Vec3> prev_pos;
    std::vector<render::Vec3> curr_pos;
    const formats::Model* producer_model = nullptr;
    std::vector<const formats::Model*> spawn_worker_model;
    std::vector<const formats::Model*> spawn_army_model;
    std::vector<const formats::Model*> spawn_producer_model;
    const std::vector<formats::PlacedDoodad>* doodads = nullptr;
    const std::vector<formats::PlacedDoodad>* fluff = nullptr;
    const std::vector<render::SceneInstance>* cliffs = nullptr;
    std::vector<PickPose> pick_pose;
    std::function<float(const sim::Unit& unit, float x, float y)> floor_height;
    std::uint64_t pick_frame = 0;
    struct PickPart {
        std::uint32_t unit = 0;
        PickPose pose;
    };
    std::vector<PickPart> pick_parts;
    void note_part(std::uint32_t unit, const render::SceneInstance& inst);
    std::unordered_map<std::string, float> display_h_cache;
    std::unordered_map<std::uint64_t, float> model_diam_cache;
    std::unordered_map<std::uint32_t, double> blob_born_ms;
    std::unordered_map<std::string, bool> blob_allowed_cache;
    std::unordered_map<std::uint64_t, bool> self_lit_cache;
    std::size_t bound_count = 0;
    std::vector<std::string> bound_cat;
    std::vector<std::uint8_t> bound_building;
    std::vector<std::uint8_t> death_seen;
    std::map<std::uint32_t, formats::Model> splat_quads;
    std::set<std::uint32_t> splat_none;
    std::map<std::uint32_t, formats::Model> power_quads;
    std::set<std::uint32_t> power_quad_none;
    std::map<std::uint32_t, std::array<float, 2>> power_quad_at;
    mutable std::map<std::string, std::string> power_visual_cache;
    std::vector<std::uint8_t> constructing_seen;
    std::unordered_map<std::string, std::optional<std::array<float, 3>>> tint_cache;
    std::unordered_map<std::string, float> flying_height_cache;
    std::vector<DoodadDraw> doodad_draw;
    std::vector<DoodadDraw> fluff_draw;
    std::unordered_map<std::uint64_t, render::VariationTakes> stand_takes;
    std::optional<data::Catalog::HallucinationLook> halluc_look;
    bool halluc_look_resolved = false;
    std::uint32_t halluc_tag = 0;
    std::vector<double> halluc_since_ms;
    std::vector<Corpse> corpses;
    std::vector<DeathSplat> death_splats;
    std::uint64_t splats_asked = 0;
    std::unordered_map<std::string, FxDecal> fx_decals;
    std::uint64_t fx_decal_frame = 0;
    std::uint64_t fx_serial = 0;
    std::vector<ImpactFx> impacts;
    std::vector<EffectDoodad> effect_doodads;
    EffectActorHost fx_host;
    std::int64_t loose_cleared = 0;
    void clear_loose_effects(std::int64_t asked) {
        if (asked > loose_cleared) impacts.clear(), fx_host.clear_loose();
        loose_cleared = asked;
    }
    std::unordered_map<std::string, std::string> addon_ids;
    std::vector<float> addon_total_ms;
    std::vector<BeamFx> beams;
    std::unordered_map<std::string, std::string> recharge_beam;
    std::unordered_map<std::uint32_t, std::string> effect_tag_names;
    std::unordered_map<std::uint32_t, BurnFx> burning;
    std::unordered_map<std::string, bool> volume_impacts;
    std::vector<std::size_t> upg_seen;
    std::vector<float> upg_flash_s;
    std::map<std::string, SeenShot> shots_seen;
    std::vector<SpentFx> spent_fx;
    render::ClipMemory clips;
    bool morph_transition_models = false;
    bool morph_cocoon_models = false;
    bool zone_markers = false;
    bool actor_game_clock = false;
    std::unordered_map<std::uint32_t, std::pair<std::string, int>> zone_marker;
    std::unordered_map<std::uint32_t, ZoneBed> zone_beds;
    bool construction_child_team = true;
    std::unordered_map<std::string, MorphShow> morph_shows;
    mutable std::unordered_map<std::string, std::string> zone_marker_names;
    std::map<std::string, std::string> option_swaps;
    std::unordered_map<std::string, float> authored_radius;
    FlyerHelper flyer;
    std::map<std::pair<const data::Catalog*, std::string>, BlobShadowSpec> blob_specs;
    const data::Catalog* engulf_cat = nullptr;
    CreepEngulfSpec engulf_spec;
    std::unordered_map<std::string, CreepEngulfUnit> engulf_units;
    std::optional<double> zone_life_ms;
    std::optional<std::array<double, 2>> zone_arrows;
    std::unordered_map<std::string, std::array<float, 3>> host_fit;
    std::unordered_map<std::string, bool> hardpoint_binds;
    std::map<std::pair<std::uint64_t, std::string>, MissileLook> missile_looks;
    const data::Catalog* flare_cat = nullptr;
    ShieldFlareSpec flare;
    const data::Catalog* surface_cat = nullptr;
    std::unordered_map<std::string, std::string> squib_types;
    std::unordered_map<std::string, std::string> impact_reactions;

    std::string zone_marker_of(const MatchContext& ctx, const std::string& unit_id) const;
    const std::vector<std::pair<std::string, std::string>>& upgrade_model_swaps(const std::string& unit_id) const;
    const std::vector<std::vector<std::string>>& construction_ladder(const MatchContext& ctx,
        const std::string& catalog_id);
    const formats::Model* splat_quad_for(const MatchContext& ctx, const CameraRig& camera, const sim::Unit& u);
    std::string power_visual_actor(const MatchContext& ctx, const std::string& unit_id) const;
    const formats::Model* power_quad_for(const MatchContext& ctx, const CameraRig& camera, const sim::Unit& u);
    static bool advance_corpse(Corpse& c, float dt_ms, bool dead_phase);
    void spawn_corpse(const MatchContext& ctx, const CameraRig& camera, const MeleeLayout& layout, MatchSound& sound,
        const sim::Unit& u);
    const render::ActorRules* rules_for(const std::string& catalog_id);
    float display_height(const MatchContext& ctx, const std::string& id, bool flying_variant = false);
    static float lift_air_height(const sim::Unit& u);
    bool unit_attach_world(const MatchContext& ctx, const CameraRig& camera, const sim::Unit& u, const char* first,
        const char* second, float out[3], bool scaled = false);
    void place_launch_fx(const MatchContext& ctx, const CameraRig& camera, float accum_ms, const sim::Unit& shooter,
        ImpactFx& fx);
    void beam_refresh(const MatchContext& ctx, std::uint32_t attacker, std::uint32_t target, std::uint8_t slot,
        const std::string& key, bool heal, float keep_ms);
    bool cloak_enemy_drawn(const MatchContext& ctx, const sim::Unit& u) const;
    void bind_cloak_look(const MatchContext& ctx);
    bool model_can_wait(const MatchContext& ctx, const CameraRig& camera, bool story_view, const std::string& id,
        float x, float y) const;
    bool impact_volume_point(const MatchContext& ctx, const CameraRig& camera, const sim::Unit& victim, float from_x,
        float from_y, std::uint64_t seed, float out[3]);
    const MorphShow* morph_show(const MatchContext& ctx, const OrderRules& order_rules, const sim::Unit& u);
    void advance_upgrade_flash(const MatchContext& ctx, std::size_t np, float dt_s);
    void bind_new_units(const MatchContext& ctx);
    void bind_shown_models(const MatchContext& ctx, const CameraRig& camera, bool story_view,
        const std::vector<int>& unit_variation);
    void see_deaths(const MatchContext& ctx, const CameraRig& camera, const MeleeLayout& layout, MatchSound& sound,
        const FogView& fog);
    void show_hits(const MatchContext& ctx, const CameraRig& camera);
    void show_launches(const MatchContext& ctx, const CameraRig& camera, float accum_ms);
    void show_landings(const MatchContext& ctx, const CameraRig& camera);
    void keep_heal_beams(const MatchContext& ctx);
    void keep_recharge_beams(const MatchContext& ctx);
    void advance_beams(const MatchContext& ctx, float dt_s);
    void advance_effect_doodads(float fx_dt_ms);
    void show_reactions(const MatchContext& ctx, const CameraRig& camera);
    void bind_swapped_models(const MatchContext& ctx);
    void keep_actor_beams(const MatchContext& ctx, const CameraRig& camera);
    void advance_impacts(const MatchContext& ctx, const CameraRig& camera, float accum_ms, float fx_dt_ms);
    void advance_corpses(float fx_dt_ms);
    void advance_death_splats(float fx_dt_ms);
    void clear_model_caches() {
        model_diam_cache.clear();
        blob_allowed_cache.clear();
        self_lit_cache.clear();
    }

private:
    bool bind_upgraded_model(const MatchContext& ctx, std::size_t id, const sim::Unit& u);
    bool bind_catalog_model(const MatchContext& ctx, std::size_t id, const sim::Unit& u);
    void bind_new_unit(const MatchContext& ctx, std::size_t id);
    void add_impact(const ImpactFx& f);
    void add_shield_ripple(const MatchContext& ctx, const ImpactFx& sf, std::uint32_t target, float ax, float ay,
        float an);
    void add_shield_flare(const MatchContext& ctx, const CameraRig& camera,
        const sim::World::HitEvent& h, const sim::Unit& shooter, const sim::Unit& victim,
        bool flare_data);
    void impact_point(const MatchContext& ctx, const CameraRig& camera,
        const sim::World::HitEvent& h, const sim::Unit& shooter, const sim::Unit& victim,
        const std::string& wid, ImpactFx& f);
    void add_surface_impact(const MatchContext& ctx, const CameraRig& camera,
        const sim::World::HitEvent& h, const sim::Unit& shooter, const sim::Unit& victim,
        const std::string& wid);
    void show_hit(const MatchContext& ctx, const CameraRig& camera, const sim::World::HitEvent& h);
};

}
