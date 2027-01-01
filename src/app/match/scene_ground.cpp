#include "scene_emitter.hpp"

#include "omc/render/clip_clock.hpp"

namespace omc::app {

std::size_t SceneEmitter::tag_pass(std::size_t from, render::PassGroup g) {
    if (!pass_tags) return scene.size();
    for (std::size_t i = from; i < scene.size(); ++i) scene[i].pass_group = std::uint8_t(g);
    return scene.size();
}

void SceneEmitter::emit_ground() {
    if (!scene_.script_ground.shows(campaign::GroundState::kTerrain)) return;
    const GroundCuts* cuts = scene_.ground_cuts;
    if (scene_.ground) {
        render::SceneInstance g;
        g.model = scene_.ground;
        g.world = render::Mat4::identity();
        g.team = {0, 0, 0, -1.0f};
        g.seq = -1;
        if (cuts && cuts->ground == scene_.ground) g.mesh_version = cuts->ground_cut.version();
        scene.push_back(g);
    }
    if (scene_.roads && !scene_.roads->regions.empty() && scene_.roads->vertex_count) {
        render::SceneInstance r;
        r.model = scene_.roads;
        r.world = render::Mat4::identity();
        r.team = {0.0f, 0.0f, 0.0f, -1.0f};
        r.seq = -1;
        if (cuts && cuts->roads == scene_.roads) r.mesh_version = cuts->roads_cut.version();
        scene.push_back(r);
    }
}

void SceneEmitter::resolve_water_look() {
    scene_.water_look.resolved = true;
    for (const auto& kv : water_type_materials(*ui_store_, scene_.map_water_xml.empty()
        ? nullptr : &scene_.map_water_xml)) {
        const WaterMaterial& wm = kv.second;
        if (!wm.has || std::fabs(wm.color[0] - scene_.water_rgba[0]) > 1e-4f ||
            std::fabs(wm.color[1] - scene_.water_rgba[1]) > 1e-4f ||
            std::fabs(wm.color[2] - scene_.water_rgba[2]) > 1e-4f)
            continue;
        scene_.water_look.has = true;
        scene_.water_look.color_falloff = wm.color_falloff;
        scene_.water_look.specularity = wm.specularity;
        scene_.water_look.specular_scaler = wm.specular_scaler;
        scene_.water_look.reflectivity_power = wm.reflectivity_power;
        scene_.water_look.min_reflection = wm.min_reflection;
        scene_.water_look.reflection_distortion = wm.reflection_distortion;
        scene_.water_look.refraction_distortion = wm.refraction_distortion;
        scene_.water_look.uv_rotate = wm.uv_rotate;
        scene_.water_look.receive_shadows = wm.receive_shadows;
        scene_.water_look.caustics_falloff = wm.caustics_falloff;
        scene_.water_look.caustics_tiling = wm.caustics_tiling[0];
        scene_.water_look.caustics_fps = wm.caustics_fps;
        break;
    }
}

void SceneEmitter::water_caustics(render::SceneInstance& w, MatchScene::WaterBody& body) {
    static const bool kCaustics = std::getenv("OMC_NO_WATER_CAUSTICS") == nullptr;
    if (kCaustics && OMC_ENV_ONCE("OMC_WATER_CAUSTICS_TRACE")) {
        static bool once = false;
        if (!once) {
            once = true;
            std::fprintf(stderr, "[caustics] falloff %.3f tiling %.3f fps %.1f has %d\n",
                double(scene_.water_look.caustics_falloff),
                         double(scene_.water_look.caustics_tiling), double(scene_.water_look.caustics_fps),
                             int(scene_.water_look.has));
        }
    }
    if (kCaustics && scene_.water_look.caustics_falloff > 0.0f && scene_.water_look.caustics_tiling > 0.0f) {
        if (body.caustics.empty()) {
            for (int k = 1; k <= 32; ++k) {
                formats::Model fm = body.fx;
                formats::M3Layer dl;
                static const bool caus_srgb = std::getenv("OMC_WATER_CAUSTICS_SRGB") != nullptr;
                dl.usage = caus_srgb ? "Diffuse" : "AlphaMask";
                char nm[96];
                std::snprintf(nm, sizeof nm, "Assets/Textures/DefaultWaterCaustics_%03d.dds", k);
                dl.image_path = nm;
                fm.materials[0].layers.push_back(dl);
                body.caustics.push_back(std::move(fm));
            }
        }
        const float fps = scene_.water_look.caustics_fps > 0.0f ? scene_.water_look.caustics_fps : 15.0f;
        const std::size_t frame = std::size_t(std::floor(clock_ms_ * 0.001 * fps)) % body.caustics.size();
        w.model = &body.caustics[frame];
        w.fx.emis_uv[0] = scene_.water_look.caustics_tiling;
        w.fx.emis_uv[1] = scene_.water_look.caustics_falloff;
        w.fx.emis_uv[2] = OMC_ENV_ONCE("OMC_WATER_CAUSTICS_SRGB") ? 0.0f : 1.0f;
    }
}

void SceneEmitter::water_look(render::SceneInstance& w, MatchScene::WaterBody& body, const formats::Model& model) {
    if (body.source != &model) {
        body.source = &model;
        body.fx = model;
        formats::M3Material mat;
        mat.name = "CWater";
        formats::M3Layer nl;
        nl.usage = "Normal";
        nl.image_path = "Assets/Textures/DefaultWater.dds";
        mat.layers.push_back(nl);
        body.fx.materials.assign(1, mat);
        body.fx.region_material.assign(body.fx.regions.size(), 0);
    }
    w.model = &body.fx;
    water_caustics(w, body);
    static const bool shadow_always = std::getenv("OMC_WATER_SHADOW_ALWAYS") != nullptr;
    w.team = {((scene_.water_look.receive_shadows && render::render_quality().water_shadows()) || shadow_always) ? 1.0f : 0.0f, 0.0f, 0.0f, -1.0f};
    w.fx.kind = render::FxKind::Water;
    w.fx.t = float(clock_ms_ * 0.001);
    for (int k = 0; k < 4; ++k) w.fx.p0[k] = scene_.water_rgba[std::size_t(k)];
    w.fx.p1[0] = scene_.water_look.specularity;
    w.fx.p1[1] = scene_.water_look.specular_scaler;
    w.fx.p1[2] = scene_.water_look.reflectivity_power;
    w.fx.p1[3] = scene_.water_look.min_reflection;
    w.fx.aux = scene_.water_look.color_falloff;
    w.fx.uv_tiling[0] = scene_.water_look.tiling[0];
    w.fx.uv_tiling[1] = scene_.water_look.tiling[1];
    w.fx.ext[0] = scene_.water_look.refraction_distortion;
    w.fx.ext[1] = scene_.water_look.reflection_distortion;
    w.fx.uv_angle = scene_.water_look.uv_rotate;
    for (int k = 0; k < 4; ++k) w.fx.team_emissive[k] = scene_.water_look.scroll[k];
}

void SceneEmitter::emit_water_body(MatchScene::WaterBody& body, const formats::Model& model, const std::array<float, 4>& rgba, float lift) {
    render::SceneInstance w;
    w.model = &model;
    w.world = lift == 0.0f ? render::Mat4::identity() : render::translation(0.0f, 0.0f, lift);
    w.team = {rgba[0], rgba[1], rgba[2], 2.0f};
    w.seq = -1;
    if (ui_store_ && !scene_.water_look.resolved) resolve_water_look();
    if (scene_.water_look.has) {
        water_look(w, body, model);
        for (int k = 0; k < 4; ++k) w.fx.p0[k] = rgba[std::size_t(k)];
    }
    scene.push_back(w);
}

void SceneEmitter::build_water_parts() {
    const formats::Model& whole = *scene_.water;
    if (ui_store_) scene_.water_states = water_type_states(*ui_store_, scene_.map_water_xml.empty() ? nullptr : &scene_.map_water_xml);
    for (std::size_t r = 0; r < whole.regions.size(); ++r) {
        const formats::M3Region& region = whole.regions[r];
        const std::string& type = scene_.water_types[r];
        const float z = whole.positions[std::size_t(region.first_vertex) * 3 + 2];
        MatchScene::WaterPart* part = nullptr;
        for (const auto& p : scene_.water_parts)
            if (p->type == type && p->z == z) part = p.get();
        if (!part) {
            scene_.water_parts.push_back(std::make_unique<MatchScene::WaterPart>());
            part = scene_.water_parts.back().get();
            part->type = type;
            part->z = z;
            part->start = {z + scene_.water_z_offset, scene_.water_rgba};
            const auto it = scene_.water_states.find(type);
            if (it != scene_.water_states.end() && !it->second.empty()) {
                if (it->second.front().has_height) part->start.height = it->second.front().height;
                if (it->second.front().has_color) part->start.color = it->second.front().color;
            }
            part->model = whole;
            part->model.regions.clear();
            part->model.region_material.clear();
        }
        part->model.regions.push_back(region);
        part->model.region_material.push_back(r < whole.region_material.size() ? whole.region_material[r] : -1);
    }
}

void SceneEmitter::emit_water() {
    if (!scene_.water || scene_.water->regions.empty() || !scene_.water->vertex_count) return;
    const campaign::GroundState& ground = scene_.script_ground;
    if (!ground.shows(campaign::GroundState::kWater)) return;
    if (ground.water.empty() || scene_.water_types.size() != scene_.water->regions.size())
        return emit_water_body(scene_.water_body, *scene_.water, scene_.water_rgba, 0.0f);
    if (scene_.water_parts.empty()) build_water_parts();
    for (const auto& p : scene_.water_parts) {
        const auto run = ground.water.find(p->type);
        const auto states = scene_.water_states.find(p->type);
        if (run == ground.water.end() || states == scene_.water_states.end()) {
            emit_water_body(p->body, p->model, scene_.water_rgba, 0.0f);
            continue;
        }
        const WaterLevel level = water_level_at(states->second, p->start, run->second, scene_.script_ground_tick - 1.0 + double(alpha));
        emit_water_body(p->body, p->model, level.color, level.height - scene_.water_z_offset - p->z);
    }
}

void MeleeGame::set_air_floor(float z) {
    camera_.air_floor = z;
    rebuild_air_layer();
}

void MeleeGame::set_water(const formats::Model* water, const std::array<float, 4>& rgba) {
    scene_.water = water;
    scene_.water_rgba = rgba;
}

void MeleeGame::set_script_ground_target(GroundCuts* cuts, std::vector<std::string> water_types, float z_offset) {
    scene_.ground_cuts = cuts;
    scene_.water_types = std::move(water_types);
    scene_.water_z_offset = z_offset;
}

void MeleeGame::set_map_water_xml(const std::vector<std::uint8_t>& xml) {
    scene_.map_water_xml = xml;
    scene_.water_look = MatchScene::WaterLook{};
}

void MeleeGame::set_script_ground(const campaign::GroundState& state) {
    const bool cells = state.hidden_cells != scene_.script_ground.hidden_cells;
    scene_.script_ground = state;
    if (!cells) return;
    if (scene_.ground_cuts) scene_.ground_cuts->apply(state);
    scene_.cliffs_shown.clear();
    if (scene_.cliffs) scene_.cliffs_shown = cliffs_left(*scene_.cliffs, state);
}

bool SceneEmitter::fog_hides_enemy(int player, float x, float y, int fv) const {
    return fog_leak_guard && player >= 0 && player != cfg_.human_player &&
        !world_.are_allied(player, cfg_.human_player) &&
           FogVisibility(fv) != FogVisibility::Visible &&
           fog_view_.vision.state_at(sim::Fixed::from_double(x),
               sim::Fixed::from_double(y)) != sim::Visibility::Visible;
}

void SceneEmitter::emit_actor_splats() {
    fog_view_.splat_frame.clear();
    if (models_ && ui_store_)
        for (const Unit& u : world_.units()) {
            static const bool kNeutralSplats = std::getenv("OMC_NO_ACTOR_SPLAT") == nullptr;
            static const bool kBurrowSplat = std::getenv("OMC_NO_BIRTH_SPLAT") == nullptr;
            const bool dug = kBurrowSplat && u.burrowed && cat_;
            if (!dug) scene_.splat_quads.erase(u.id | 0x80000000u);
            if (!u.alive || (u.player < 0 && !kNeutralSplats) || (u.speed.raw() != 0 && !dug) || u.flying) continue;
            static const bool kWarpPadKept = std::getenv("OMC_WARP_PAD_OLD") != nullptr;
            if (!kWarpPadKept && u.constructing && cat_ && cat_->unit_race_index(u.catalog_id) == 1) continue;
            if (splat_fog_ready && u.player != cfg_.human_player &&
                !hud_fog_body_drawn(fog_body_state(u.player, int(fog_view_.vision.state_at(u.x, u.y)),
                    fog_view_.hidden_black), FogVisibility(u.fog_visibility)))
                continue;
            if (fog_hides_enemy(u.player, float(u.x.to_double()), float(u.y.to_double()), int(u.fog_visibility)) &&
                !(u.id < fog_view_.seen.size() && fog_view_.seen[u.id]))
                continue;
            const formats::Model* q = nullptr;
            if (dug) {
                sim::Unit v = u;
                v.catalog_id = cat_->burrowed_variant(u.catalog_id);
                v.id = u.id | 0x80000000u;
                if (!v.catalog_id.empty()) q = scene_.splat_quad_for(ctx_, camera_, v);
            } else {
                q = scene_.splat_quad_for(ctx_, camera_, u);
            }
            if (!q) continue;
            render::SceneInstance inst;
            inst.model = q;
            inst.world = render::translation(float(u.x.to_double()), float(u.y.to_double()), 0.03f);
            inst.team = {0.0f, 0.0f, 0.0f, -1.0f};
            static const bool kSplatTeam = std::getenv("OMC_SPLAT_NO_TEAM") == nullptr;
            if (kSplatTeam && u.player >= 0 &&
                (u.attributes & sim::kAttrStructure) != 0) inst.team = team_colour_for(cat_, u.player, false);
            inst.seq = -1;
            scene.push_back(inst);
            if (fog_leak_guard && !dug && u.player >= 0 && u.player != cfg_.human_player &&
                FogVisibility(u.fog_visibility) != FogVisibility::Visible)
                fog_view_.splat_frame[u.id] = inst;
        }
}

void SceneEmitter::emit_snapshot_splats() {
    if (fog_leak_guard)
        for (const auto& kv : fog_view_.snapshots)
            if (kv.second.has_splat &&
                fog_view_.vision.state_at(sim::Fixed::from_double(kv.second.x),
                    sim::Fixed::from_double(kv.second.y)) != sim::Visibility::Visible)
                scene.push_back(kv.second.splat);
}

void SceneEmitter::emit_power_quads() {
    if (models_ && ui_store_ && cfg_.human_player >= 0) {
        bool show = armed_.build && cat_ && !armed_.proto.catalog_id.empty() &&
                    cat_->unit_race_index(armed_.proto.catalog_id) == 1;
        static const bool kWarpPresentOld = std::getenv("OMC_WARPIN_PRESENT_OLD") != nullptr;
        if (!show && !kWarpPresentOld && armed_.warp) show = true;
        if (!show)
            for (uint32_t s : selection_)
                if (s < world_.units().size() && world_.units()[s].power_radius.raw() > 0) { show = true; break; }
        if (show)
            for (const Unit& u : world_.units()) {
                if (!u.alive || u.constructing || u.player != cfg_.human_player || u.speed.raw() != 0 ||
                    u.power_radius.raw() <= 0)
                    continue;
                const formats::Model* q = scene_.power_quad_for(ctx_, camera_, u);
                if (!q) continue;
                render::SceneInstance inst;
                inst.model = q;
                inst.world = render::translation(float(u.x.to_double()), float(u.y.to_double()), 0.04f);
                inst.team = {0.0f, 0.0f, 0.0f, -1.0f};
                inst.seq = -1;
                scene.push_back(inst);
            }
    }
}

void SceneEmitter::emit_warp_ghost() {
    if (const formats::Model* wgm = armed_.warp_model(ctx_)) {
        const float gx = armed_.warp_ghost.x, gy = armed_.warp_ghost.y;
        const std::array<float, 3> gs = data::resolve_unit_model_scale(*cat_, data::unit_actor_id(*cat_,
            armed_.warp_ghost.unit_id));
        render::SceneInstance inst;
        inst.model = wgm;
        inst.world = render::translation(gx, gy, ground_z_at(gx, gy)) *
                     render::rotation_z(cat_->unit_facing_radians(armed_.warp_ghost.unit_id) + 1.5707963f) *
                     render::scaling(gs[0], gs[1], gs[2]);
        inst.seq = render::select_sequence(*wgm, {"Stand"}, 0);
        if (inst.seq >= 0 && std::size_t(inst.seq) < wgm->sequences.size()) {
            render::show_clip(inst, render::clip_clock(clock_ms_, double(wgm->sequences[std::size_t(inst.seq)].length_ms())));
        }
        inst.team = team_colour_for(cat_, cfg_.human_player, false);
        inst.team_emissive = team_emissive_for(cat_, cfg_.human_player);
        inst.opacity = 0.5f;
        inst.tint = armed_.warp_ghost.ok
            ? std::array<float, 3>{0.6f, 1.0f, 0.6f} : std::array<float, 3>{1.0f, 0.45f, 0.45f};
        scene.push_back(inst);
    }
}

}
