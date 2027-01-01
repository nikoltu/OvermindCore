#include "scene_emitter.hpp"

namespace omc::app {

SceneEmitter::SceneEmitter(const MatchContext& ctx, MatchScene& match_scene, FogView& fog_view,
                           ScriptActors& script_actors,
    const CameraRig& camera, ArmedCommand& armed, const PointerInput& pointer, const OrderRules& order_rules,
    const MissionView& mission_view, float accum_ms, std::vector<render::SceneInstance>& out)
    : scene(out), ctx_(ctx), scene_(match_scene), fog_view_(fog_view), script_actors_(script_actors), camera_(camera),
      armed_(armed), pointer_(pointer), order_rules_(order_rules), mission_view_(mission_view), cfg_(ctx.cfg),
      world_(ctx.world), cat_(ctx.cat), models_(ctx.models), ui_store_(ctx.store), selection_(ctx.selection),
      clock_ms_(ctx.clock_ms) {
    sel_look = cat_ ? cat_->selection_look() : data::Catalog::SelectionLook{};
    env_sel_line_003 = OMC_ENV_ONCE("OMC_SELECTION_LINE_003") != nullptr;
    env_sel_width_ratio = OMC_ENV_ONCE("OMC_SELECTION_WIDTH_RATIO") != nullptr;
    env_sel_rim_uniform = OMC_ENV_ONCE("OMC_SELECTION_RIM_UNIFORM") != nullptr;
    env_sel_band_flat = OMC_ENV_ONCE("OMC_SELECTION_BAND_FLAT") != nullptr;
    env_sel_band_radial = OMC_ENV_ONCE("OMC_SELECTION_BAND_RADIAL") != nullptr;
    pass_tags = render::gpu_prof_switch() || render::render_quality().shadows == render::ShadowQuality::Units;
    splat_fog_ready = cfg_.human_player >= 0 && fog_view_.vision.width() > 0;
    static const bool kFogLeakOld = std::getenv("OMC_FOG_LEAK_OLD") != nullptr;
    static const bool kSnapshotOldEarly = std::getenv("OMC_FOG_SNAPSHOT_OLD") != nullptr;
    fog_leak_guard = !kFogLeakOld && !kSnapshotOldEarly && !fog_view_.reveal && fog_view_.ground_on && splat_fog_ready;
    const float tick_ms =
        (1000.0f / float(sim::World::kTicksPerSecond)) / float(ctx_.clock.multiplier(ctx_.clock.speed()));
    alpha = tick_fraction(accum_ms, tick_ms);
    fog_ready = fog_view_.ground_on && cfg_.human_player >= 0 && fog_view_.vision.width() > 0;
    static const bool kFogSnapshotOld = std::getenv("OMC_FOG_SNAPSHOT_OLD") != nullptr;
    fog_snapshots = fog_ready && !kFogSnapshotOld && !fog_view_.reveal;
}

void MeleeGame::emit_fog_snapshots(bool kept, std::vector<render::SceneInstance>& scene) {
    if (!kept) {
        fog_view_.snapshots.clear();
        fog_view_.seen.clear();
    } else {
        if (fog_view_.seen.size() < world_.units().size()) fog_view_.seen.resize(world_.units().size(), 0);
        for (auto it = fog_view_.snapshots.begin(); it != fog_view_.snapshots.end();) {
            FogSnapshot& s = it->second;
            if (fog_view_.vision.state_at(sim::Fixed::from_double(s.x), sim::Fixed::from_double(s.y)) == sim::Visibility::Visible) {
                if (s.has_splat &&
                    (it->first >= world_.units().size() ||
                        !world_.units()[it->first].alive)) scene_.splat_quads.erase(it->first);
                it = fog_view_.snapshots.erase(it);
                continue;
            }
            if (s.late && !scene_.model_can_wait(ctx_, camera_, mission_view_.story_view, s.catalog_id, s.x, s.y)) {
                s.inst = render::SceneInstance{};
                pose_replay_snapshot(it->first, *std::exchange(s.late, nullptr), s);
            }
            if (!s.late) scene.push_back(s.inst);
            ++it;
        }
    }
}

static void run_on(render::SceneInstance& inst, double clock_ms) {
    if (!inst.model || (inst.model->particles.empty() && inst.model->ribbons.empty())) return;
    if (inst.fx_clock_ms < 0.0) inst.fx_clock_ms = clock_ms;
    if (inst.looped < 0) inst.looped = clock_ms > double(inst.time_ms) + 1.0 ? 1 : 0;
}

void MeleeGame::emit_scene(std::vector<render::SceneInstance>& scene) {
    OMC_PROF_SCOPE("emit_scene");
    rebuild_subgroups();
    ++scene_.pick_frame;
    scene_.pick_parts.clear();
    scene.clear();
    SceneEmitter out(ctx_, scene_, fog_view_, script_actors_, camera_, armed_, pointer_, order_rules_, mission_view_,
        accum_ms_, scene);
    out.emit_ground();
    out.emit_water();
    out.tag_pass(0, render::PassGroup::Terrain);
    out.emit_actor_splats();
    out.emit_snapshot_splats();
    out.emit_power_quads();
    out.emit_warp_ghost();
    out.emit_creep();
    const std::size_t units_from = scene.size();
    emit_fog_snapshots(out.fog_snapshots, scene);
    out.begin_engulf();
    out.begin_units();
    for (const Unit& u : world_.units()) out.emit_unit(u);
    const std::size_t fx_from = out.tag_pass(units_from, render::PassGroup::Units);
    out.emit_healer_beams();
    out.emit_rally_flags();
    out.emit_placement_ranges();
    out.emit_placement_ghost();
    emit_order_cues(scene);
    out.emit_corpses();
    out.emit_death_splats();
    out.add_nova_blasts();
    out.emit_nova_bodies();
    out.emit_impacts();
    out.emit_effect_doodads();
    out.emit_effect_actors();
    out.emit_addons();
    out.emit_beams();
    out.emit_missiles();
    const std::size_t fluff_from = out.tag_pass(fx_from, render::PassGroup::Effects);
    const std::size_t scenery_from = scene.size();
    out.emit_fluff();
    const std::size_t doodads_from = out.tag_pass(fluff_from, render::PassGroup::Foliage);
    out.emit_doodads();
    const std::size_t cliffs_from = out.tag_pass(doodads_from, render::PassGroup::Doodads);
    out.emit_cliffs();
    out.tag_pass(cliffs_from, render::PassGroup::Terrain);
    for (std::size_t i = scenery_from; i < scene.size(); ++i) scene[i].scenery = true;
    static const bool kWallClockOld = std::getenv("OMC_PARTICLE_WALL_CLOCK_OLD") != nullptr;
    const double run_ms = kWallClockOld ? clock_ms_ : scene_.cloak_clock_ms;
    for (render::SceneInstance& inst : scene) run_on(inst, run_ms);
    scene_.clips.follow(scene, run_ms);
}

}
