#pragma once

#include "match_internal.hpp"

#include "omc/render/source_id.hpp"

namespace omc::app {

bool self_lit_model(std::unordered_map<std::uint64_t, bool>& cache, const formats::Model* m);
int timed_ladder_stage(const formats::Model& model, const std::vector<std::vector<std::string>>& ladder, double p,
    double total_ms, int fallback);

struct UnitFrame {
    explicit UnitFrame(const sim::Unit& unit) : u(unit) {}

    const sim::Unit& u;
    render::SceneInstance inst;
    const formats::Model* m = nullptr;
    const std::string* shown_id = nullptr;
    std::array<float, 3> ms = {1.0f, 1.0f, 1.0f};
    float wx = 0.0f, wy = 0.0f, wz = 0.0f;
    float visual_r = 0.0f;
    float footprint_scale = 1.0f;
    float body_opacity = 1.0f;
    bool shown_flying = false;
    bool lifted_draw = false;
    bool selected = false;
    bool in_active_subgroup = false;
    bool snapshot_capture = false;
    bool cloak_fx = false;
    bool cloak_enemy = false;
    bool fx_hidden = false;
    bool pushed = false;
    render::CloakView cloak_view = render::CloakView::None;
    render::CloakTransitions::Out cloak_state;
    const UnitLook* fx_look = nullptr;
    std::array<float, 4> ring_rc{};
    std::vector<render::SceneInstance> burn_flames;
};

class SceneEmitter {
public:
    SceneEmitter(const MatchContext& ctx, MatchScene& match_scene, FogView& fog_view, ScriptActors& script_actors,
        const CameraRig& camera, ArmedCommand& armed, const PointerInput& pointer, const OrderRules& order_rules,
        const MissionView& mission_view, float accum_ms, std::vector<render::SceneInstance>& out);
    SceneEmitter(const SceneEmitter&) = delete;
    SceneEmitter& operator=(const SceneEmitter&) = delete;

    std::vector<render::SceneInstance>& scene;
    bool fog_snapshots = false;

    std::size_t tag_pass(std::size_t from, render::PassGroup g);
    void emit_ground();
    void emit_water();
    void emit_actor_splats();
    void emit_snapshot_splats();
    void emit_power_quads();
    void emit_warp_ghost();
    void emit_creep();
    void begin_engulf();
    void begin_units();
    void emit_unit(const Unit& u);
    void emit_healer_beams();
    void emit_rally_flags();
    void emit_placement_ranges();
    void emit_placement_ghost();
    void emit_corpses();
    void emit_death_splats();
    void add_nova_blasts();
    void emit_nova_bodies();
    void emit_impacts();
    void emit_effect_doodads();
    void emit_effect_actors();
    void emit_addons();
    void emit_beams();
    void emit_missiles();
    void emit_fluff();
    void emit_doodads();
    void emit_cliffs();

private:
    struct DecalPose;
    struct DoodadSwitches {
        const char* var;
        const char* skip;
        const char* xform;
        const char* seq;
    };

    float ground_z_at(float x, float y) const { return camera_.ground_z_at(ctx_, x, y); }
    float vertex_ground_at(float x, float y) const { return camera_.vertex_ground_at(ctx_, x, y); }
    float air_z_at(float x, float y) const { return camera_.air_z_at(ctx_, x, y); }

    void resolve_water_look();
    void water_caustics(render::SceneInstance& w, MatchScene::WaterBody& body);
    void water_look(render::SceneInstance& w, MatchScene::WaterBody& body, const formats::Model& model);
    void emit_water_body(MatchScene::WaterBody& body, const formats::Model& model, const std::array<float, 4>& rgba, float lift);
    void build_water_parts();
    bool fog_hides_enemy(int player, float x, float y, int fv) const;

    void build_creep(const sim::CreepGrid& cg);
    void creep_look(render::SceneInstance& c, const sim::CreepGrid& cg);

    void begin_blobs();
    bool unit_passes_fog(const Unit& u, bool& snapshot_capture);
    bool unit_in_sight(UnitFrame& uf);
    void unit_height(UnitFrame& uf);
    void unit_place(UnitFrame& uf);

    void unit_construction(UnitFrame& uf, render::ActorInstance& a);
    void unit_base_layers(UnitFrame& uf, render::ActorInstance& a);
    void unit_animate(UnitFrame& uf);
    void unit_selection(UnitFrame& uf);
    void unit_blend(UnitFrame& uf, render::ActorInstance& ba);
    void bind_turret(UnitFrame& uf, render::ActorInstance& ba);
    void aim_turret(UnitFrame& uf, render::ActorInstance& ba);
    void aim_looks(UnitFrame& uf, render::ActorInstance& ba);
    void script_looks(UnitFrame& uf);
    bool look_place(const campaign::LookTarget& target, float out[3]) const;
    void bind_reach(UnitFrame& uf, render::ActorInstance& ba);
    void begin_retract(UnitFrame& uf, render::ActorInstance& ba, float gt);
    bool retract_reach(UnitFrame& uf, render::ActorInstance& ba, float gt, float& hx, float& hy);
    void move_reach(UnitFrame& uf, render::ActorInstance& ba);
    void unit_rig(UnitFrame& uf);

    void unit_illusion(UnitFrame& uf);
    void unit_colour(UnitFrame& uf);
    int burn_state(UnitFrame& uf, const std::vector<MeleeModels::BurnState>& bstates);
    MatchScene::BurnFx start_burning(UnitFrame& uf, int want);
    void unit_flames(UnitFrame& uf);
    void cloak_energy(UnitFrame& uf);
    void cloak_sections(UnitFrame& uf);
    void unit_effect(UnitFrame& uf);
    void unit_highlights(UnitFrame& uf);
    void unit_morph_show(UnitFrame& uf);
    const formats::Model* dressed(render::ActorInstance& actor, const Unit& u, const formats::Model& body);
    void emit_unit_body(UnitFrame& uf);
    void emit_unit_blob(UnitFrame& uf);
    void emit_unit_glazes(UnitFrame& uf);
    void emit_unit_creep(UnitFrame& uf);
    void keep_unit_snapshot(UnitFrame& uf);

    void emit_zone_marker(UnitFrame& uf, const std::string& actor);
    void build_zone_bed(MatchScene::ZoneBed& zb, const formats::Model* pm, const std::string& actor,
        const float (&psc)[3], float zx, float zy);
    void zone_bed_look(UnitFrame& uf, render::SceneInstance& zi, formats::Model& bed, const formats::Model* pm,
        double zone_age_ms);
    void emit_zone_bed(UnitFrame& uf, const std::string& actor, double zone_age_ms);
    void emit_zone_arrows(UnitFrame& uf);
    void emit_unit_zone(UnitFrame& uf);

    void start_child_clip(UnitFrame& uf, render::ActorChild& ch, const formats::Model* sm);
    void start_child_addition(UnitFrame& uf, render::ActorChild& ch);
    void start_plain_child(UnitFrame& uf, render::ActorChild& ch);
    void start_host_owned(render::ActorChild& ch);
    void start_child_bracket(UnitFrame& uf, render::ActorChild& ch, const formats::Model* sm);
    bool start_child(UnitFrame& uf, render::ActorChild& ch);
    render::Mat4 site_child(UnitFrame& uf, render::ActorChild& ch, float scale);
    bool emit_child_addition(UnitFrame& uf, render::ActorChild& ch);
    bool advance_child(UnitFrame& uf, render::ActorChild& ch);
    void emit_child(UnitFrame& uf, render::ActorChild& ch);
    void emit_unit_children(UnitFrame& uf);
    bool emit_unit_carry(UnitFrame& uf);

    void emit_range_ring(float x, float y, float z, float radius);
    void emit_beam(const float a[3], const float b[3], float width);
    void unit_ring_colour(UnitFrame& uf);
    void selection_rim(UnitFrame& uf, const formats::Model* rm, int key, float rr, float inner);
    void selection_band(UnitFrame& uf, float rr, float inner);
    void emit_selection_ring(UnitFrame& uf);
    void emit_hover_ring(UnitFrame& uf);
    void emit_unit_ranges(UnitFrame& uf);
    void emit_lift_tethers(UnitFrame& uf);
    void emit_unit_marks(UnitFrame& uf);
    void emit_flyer_helper(UnitFrame& uf);

    void scale_effect_actor(const EffectActor& a, const Unit& hu, float (&fx_scale)[3]);
    void place_effect_actor(const EffectActor& a, float (&p)[3], float& fx_yaw, float (&fx_scale)[3]);
    void site_clock(render::SiteWorld& site) const;
    render::HostLook host_look(const Unit& u) const;
    void host_site(const Unit& u, render::SiteWorld& site);
    bool site_effect_actor(const EffectActor& a, const float (&p)[3], float yaw, render::SiteFrame& frame);
    void aim_effect_actor(const EffectActor& a, render::SceneInstance& inst, float (&p)[3], float fx_yaw,
        const float (&fx_scale)[3], bool attached);
    void build_effect_decal(const EffectActor& a, DecalPose& pose, MatchScene::FxDecal& fd);
    void emit_effect_decal(const EffectActor& a, DecalPose& pose);
    void emit_effect_actor(const EffectActor& a);

    void emit_addon_body(const Unit& host, const std::string& aid, double p, float total, float fx, float fy, float fz);
    void emit_addon_frame(const Unit& host, const std::string& aid, double p, float total, float fx, float fy,
        float fz);
    void emit_addon(const Unit& host);

    void missile_look(render::SceneInstance& shot, const formats::Model* mm, const std::string& id, float flown_ms);
    void aim_shot(const sim::World::ShotView& sv, float sx, float sy, float& sz, float& yaw);
    float lift_shot(const sim::World::ShotView& sv, const Unit& shooter, float& sz);
    void emit_shot(const sim::World::ShotView& sv);
    void emit_spent_effects();
    void emit_pending_shot(const sim::PendingEffect& pe);

    void bind_doodad(const formats::PlacedDoodad& d, MatchScene::DoodadDraw& dd);
    bool script_doodad(const formats::PlacedDoodad& d, const MatchScene::DoodadDraw& dd, render::SceneInstance& inst);
    void emit_doodad(const formats::PlacedDoodad& d, MatchScene::DoodadDraw& dd, std::uint8_t density);
    void emit_traced_doodad(const formats::PlacedDoodad& d, const DoodadSwitches& env);

    const MatchContext& ctx_;
    MatchScene& scene_;
    FogView& fog_view_;
    ScriptActors& script_actors_;
    const CameraRig& camera_;
    ArmedCommand& armed_;
    const PointerInput& pointer_;
    const OrderRules& order_rules_;
    const MissionView& mission_view_;
    const MeleeGameConfig& cfg_;
    sim::World& world_;
    const data::Catalog* const cat_;
    MeleeModels* const models_;
    casc::Storage* const ui_store_;
    const std::vector<std::uint32_t>& selection_;
    const double clock_ms_;

    data::Catalog::SelectionLook sel_look;
    bool env_sel_line_003 = false;
    bool env_sel_width_ratio = false;
    bool env_sel_rim_uniform = false;
    bool env_sel_band_flat = false;
    bool env_sel_band_radial = false;
    bool pass_tags = false;
    bool fog_leak_guard = false;
    bool splat_fog_ready = false;
    bool fog_ready = false;
    float alpha = 0.0f;
    const sim::CreepGrid* engulf_grid = nullptr;
    render::InstanceFX engulf_fx{};
    bool creep_engulf = false;
    float engulf_dt_s = 0.0f;
    const formats::Model* blob_model = nullptr;
    MatchScene::BlobShadowSpec blob_ground;
    MatchScene::BlobShadowSpec blob_flyer;
    float blob_span = 0.0f;
};

}
