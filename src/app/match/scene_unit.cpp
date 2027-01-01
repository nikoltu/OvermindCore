#include "scene_emitter.hpp"

namespace omc::app {

static float model_diameter(const formats::Model& m) {
    if (!m.vertex_count || m.positions.size() < size_t(m.vertex_count) * 3) return 0.0f;
    float mn = 1e30f, mx = -1e30f;
    for (uint32_t i = 0; i < m.vertex_count; ++i)
        for (int a = 0; a < 2; ++a) {
            float v = m.positions[i * 3 + a];
            mn = v < mn ? v : mn;
            mx = v > mx ? v : mx;
        }
    return mx - mn;
}

static float cached_diameter(std::unordered_map<std::uint64_t, float>& c, const formats::Model* m) {
    if (!m) return 0.0f;
    auto it = c.find(model_cache_key(m));
    if (it != c.end()) return it->second;
    float d = model_diameter(*m);
    c[model_cache_key(m)] = d;
    return d;
}

using BlobShadowSpec = MatchScene::BlobShadowSpec;

static BlobShadowSpec blob_shadow_spec_read(const data::Catalog& cat, const std::string& actor) {
    BlobShadowSpec s;
    for (const core::XmlNode& n : cat.resolved("CActorShadow", actor)) {
        const std::string v = n.attr_or("value", "");
        if (n.name == "Color") {
            s.alpha = float(std::atof(v.c_str())) / 255.0f;
            s.ok = true;
        } else if (n.name == "HostRadiusPercent") {
            s.radius_pct = float(std::atof(v.c_str()));
        } else if (n.name == "FadeIn") {
            s.fade_in_s = float(std::atof(v.c_str()));
        } else if (n.name == "Alpha") {
            const std::size_t a = v.find(',');
            if (a != std::string::npos) s.peak = float(std::atof(v.c_str() + a + 1));
        }
    }
    bool have_fade = false, have_alpha = false;
    for (const core::XmlNode& n : cat.resolved("CActorShadow", actor)) {
        have_fade = have_fade || n.name == "FadeIn";
        have_alpha = have_alpha || n.name == "Alpha";
    }
    if (!have_fade)
        if (auto d = cat.tag_default_scalar("CActorShadow", "FadeIn")) s.fade_in_s = float(std::atof(d->c_str()));
    if (!have_alpha)
        if (auto d = cat.tag_default_scalar("CActorShadow", "Alpha")) {
            const std::size_t a = d->find(',');
            if (a != std::string::npos) s.peak = float(std::atof(d->c_str() + a + 1));
        }
    return s;
}

static const BlobShadowSpec& blob_shadow_spec(decltype(MatchScene::blob_specs)& cache, const data::Catalog& cat,
    const std::string& actor) {
    const auto key = std::make_pair(&cat, actor);
    auto it = cache.find(key);
    if (it == cache.end()) it = cache.emplace(key, blob_shadow_spec_read(cat, actor)).first;
    return it->second;
}

void SceneEmitter::begin_blobs() {
    if (!render::blob_shadow_old() && render::render_quality().blob_shadows &&
        render::render_quality().shadows == render::ShadowQuality::Off &&
        cat_ && models_ && ui_store_) {
        blob_model = models_->actor_splat(*ui_store_, "BlobShadow");
        blob_ground = blob_shadow_spec(scene_.blob_specs, *cat_, "GroundShadow");
        blob_flyer = blob_shadow_spec(scene_.blob_specs, *cat_, "FlyerShadow");
        if (!blob_ground.ok || !blob_flyer.ok) blob_model = nullptr;
    }
    blob_span = blob_model ? (blob_model->splat_extent_x > 1e-3f ? blob_model->splat_extent_x : 1.0f) : 0.0f;
}

bool SceneEmitter::unit_passes_fog(const Unit& u, bool& snapshot_capture) {
    if (!u.alive) {
        if (!scene_.blob_born_ms.empty()) scene_.blob_born_ms.erase(u.id);
        return false;
    }
    if (u.constructing && u.addon_host < world_.units().size() &&
        world_.units()[u.addon_host].addon_body == u.id && world_.units()[u.addon_host].addon_building != 0)
        return false;
    if (fog_snapshots && u.player >= 0 && u.player != cfg_.human_player &&
        !world_.are_allied(u.player, cfg_.human_player) &&
        FogVisibility(u.fog_visibility) != FogVisibility::Visible) {
        if (fog_view_.vision.state_at(u.x, u.y) == sim::Visibility::Visible) {
            fog_view_.seen[u.id] = 1;
        } else if (fog_view_.seen[u.id]) {
            fog_view_.seen[u.id] = 0;
            snapshot_capture = true;
        } else {
            return false;
        }
    } else if (fog_ready && u.player != cfg_.human_player &&
               !hud_fog_body_drawn(fog_body_state(u.player, int(fog_view_.vision.state_at(u.x, u.y)),
                   fog_view_.hidden_black),
                                   FogVisibility(u.fog_visibility))) {
        return false;
    }
    return true;
}

bool SceneEmitter::unit_in_sight(UnitFrame& uf) {
    const Unit& u = uf.u;
    if ((u.cloaked_effective() || u.burrowed) && cfg_.human_player >= 0) {
        const bool own_side = u.player == cfg_.human_player || world_.are_allied(u.player, cfg_.human_player);
        if (!own_side && !world_.revealed_to(cfg_.human_player, u.id)) {
            if (!scene_.cloak_enemy_drawn(ctx_, u)) return false;
            uf.cloak_enemy = true;
        }
        static const bool kBurrowShimmer = std::getenv("OMC_BURROW_SHIMMER") != nullptr;
        static const bool kShimmerFormOld = std::getenv("OMC_BURROW_FORM_OLD") != nullptr;
        const bool buried = (!kShimmerFormOld && u.burrow_timer.raw() > 0) ? u.burrow_to : u.burrowed;
        if (u.cloaked_effective() && (kBurrowShimmer || !buried)) {
            uf.cloak_fx = true;
            uf.cloak_view = own_side ? render::CloakView::Ally : uf.cloak_enemy
                ? render::CloakView::Enemy : render::CloakView::Detected;
        }
        static const char* const kBurrowOpacity = std::getenv("OMC_BURROW_OPACITY");
        if (u.burrowed && own_side && kBurrowOpacity) uf.body_opacity = float(std::atof(kBurrowOpacity));
    }
    if (u.in_gas_structure) return false;
    if (u.loaded && world_.cargo_hidden()) return false;
    if (sim::World::not_drawn(u)) return false;
    if (u.hidden) return false;
    if (geyser_covered(world_, u)) return false;
    if (u.gathers_gas && u.mine_cd.raw() > 0 && u.gather_target != sim::kNoTarget &&
        u.gather_target < world_.units().size() && world_.units()[u.gather_target].is_gas)
        return false;
    uf.cloak_state = scene_.cloak_tx.update(u.id, uf.cloak_view,
        scene_.cloak_clock_ms);
    uf.cloak_fx = uf.cloak_state.cloak_fx;
    return true;
}

void SceneEmitter::unit_height(UnitFrame& uf) {
    const Unit& u = uf.u;
    uf.wz = scene_.display_height(ctx_, (*uf.shown_id), false);
    if (uf.shown_flying && uf.wz <= 0.0f) {
        const float fh = scene_.display_height(ctx_, (*uf.shown_id), true);
        uf.wz = fh > 0.0f ? fh : 3.25f;
        const float rise = float(u.lift_rise.to_double());
        const float total = float(u.lift_rise_delay.to_double()) + rise;
        if (rise > 0.0f && float(u.lift_t.to_double()) < total) {
            const float t = float(u.lift_t.to_double()) - float(u.lift_rise_delay.to_double());
            uf.wz *= t <= 0.0f ? 0.0f : t / rise;
        }
        if (u.land_pending && u.land_timer.raw() >= 0 && u.land_desc.raw() > 0) {
            const float elapsed = float((u.land_time - u.land_timer).to_double());
            const float t = elapsed - float(u.land_desc_delay.to_double());
            if (t > 0.0f) uf.wz *= std::max(0.0f, 1.0f - t / float(u.land_desc.to_double()));
        }
    }
    if (uf.shown_flying && !u.land_pending) {
        const auto& heights = mission_view_.hooks.room.heights;
        if (const auto own = heights.find(std::int64_t(u.id) + 1); own != heights.end()) uf.wz = float(own->second.at(mission_view_.hooks.room_now()));
    }
    if (const float lh = scene_.lift_air_height(u); lh >= 0.0f) {
        uf.wz = lh;
        uf.lifted_draw = true;
    }
    if (scene_.morph_transition_models && world_.is_morphing(u.id) && !world_.is_morph_delayed(u.id)) {
        const std::string to = world_.morph_target_id(u.id);
        const float th = to.empty() ? uf.wz : scene_.display_height(ctx_, to, false);
        if (!to.empty() && th != uf.wz) {
            const float el = float((u.morph_total - u.morph_timer).to_double());
            const float s = std::min(1.0f, std::max(0.0f, el / 1.0f));
            uf.wz = uf.wz + (th - uf.wz) * s;
        }
    }
}

void SceneEmitter::unit_place(UnitFrame& uf) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    uf.m =
        (u.id < scene_.driver.actors.size()) ? scene_.driver.actors[u.id].model : nullptr;
    inst.model = uf.m;
    const sim::Unit* shown_u = world_.morph_origin(u.id);
    uf.shown_id = shown_u ? &shown_u->catalog_id : &u.catalog_id;
    uf.shown_flying = shown_u ? (shown_u->flying || shown_u->land_early) : (u.flying || u.land_early);
    uf.ms = unit_draw_scale(cat_, (*uf.shown_id));
    uf.footprint_scale = std::max(uf.ms[0], uf.ms[1]);
    const float native_span = cached_diameter(scene_.model_diam_cache, uf.m);
    uf.visual_r =
        (native_span > 1e-3f ? native_span * 0.5f : float(u.radius.to_double())) *
        uf.footprint_scale;
    const std::array<float, 2> at = draw_position(scene_.prev_pos, scene_.curr_pos, u.id, alpha,
        float(u.x.to_double()), float(u.y.to_double()));
    uf.wx = at[0];
    uf.wy = at[1];
    if (cat_) unit_height(uf);
    uf.wz += (!uf.lifted_draw &&
        (uf.shown_flying || uf.wz > 0.0f)) ? air_z_at(uf.wx, uf.wy) : ground_z_at(uf.wx, uf.wy);
    if (scene_.floor_height) uf.wz += scene_.floor_height(u, uf.wx, uf.wy);
    inst.world = render::translation(uf.wx, uf.wy, uf.wz) * render::scaling(uf.ms[0], uf.ms[1], uf.ms[2]);
}

void SceneEmitter::begin_units() {
    scene_.bind_cloak_look(ctx_);
    scene_.cloak_tx.begin_frame();
    begin_blobs();
}

void SceneEmitter::emit_unit(const Unit& u) {
    bool snapshot_capture = false;
    if (!unit_passes_fog(u, snapshot_capture)) return;
    UnitFrame uf(u);
    uf.snapshot_capture = snapshot_capture;
    if (!unit_in_sight(uf)) return;
    unit_place(uf);
    unit_animate(uf);
    unit_selection(uf);
    unit_rig(uf);
    unit_colour(uf);
    unit_flames(uf);
    unit_effect(uf);
    unit_highlights(uf);
    unit_morph_show(uf);
    emit_unit_body(uf);
    emit_unit_blob(uf);
    emit_unit_glazes(uf);
    emit_unit_creep(uf);
    if (uf.snapshot_capture) keep_unit_snapshot(uf);
    if (uf.cloak_enemy) return;
    emit_unit_zone(uf);
    scene.insert(scene.end(), uf.burn_flames.begin(), uf.burn_flames.end());
    emit_unit_children(uf);
    if (!emit_unit_carry(uf)) return;
    emit_unit_marks(uf);
}

}
