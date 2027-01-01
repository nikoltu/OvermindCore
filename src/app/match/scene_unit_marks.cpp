#include "scene_emitter.hpp"

#include "omc/render/clip_clock.hpp"
#include "omc/sim/set_down.hpp"

namespace omc::app {

static float selection_ring_radius(std::unordered_map<std::string, float>& authored, const data::Catalog* cat,
    const std::string& id, float body_radius) {
    static const bool kBodyRadius = std::getenv("OMC_SELECTION_BODY_RADIUS") != nullptr;
    if (!cat || kBodyRadius) return body_radius;
    auto it = authored.find(id);
    if (it == authored.end()) it = authored.emplace(id, float(cat->scalar_num("CUnit", id,
        "Radius").value_or(0.0))).first;
    return (it->second > 1e-3f ? it->second : body_radius) + 0.03f;
}

void SceneEmitter::emit_range_ring(float x, float y, float z, float radius) {
    if (radius <= 0.0f) return;
    const float band = 0.09f;
    const float inner = radius > band ? (radius - band) / radius : 0.0f;
    const int key = int(inner * 2000.0f + 0.5f);
    static std::map<int, formats::Model> ring_cache;
    auto it = ring_cache.find(key);
    if (it == ring_cache.end()) it = ring_cache.emplace(key, render::make_ring_model(inner, 128)).first;
    render::SceneInstance ring;
    ring.model = &it->second;
    ring.world = render::translation(x, y, z + 0.05f) * render::scaling(radius, radius, 1.0f);
    ring.team = {1.0f, 1.0f, 1.0f, 2.0f};
    ring.seq = -1;
    scene.push_back(ring);
}

void SceneEmitter::emit_beam(const float a[3], const float b[3], float width) {
    static formats::Model quad = render::make_beam_model();
    render::SceneInstance s;
    s.model = &quad;
    s.world = render::beam_transform(a[0], a[1], a[2], b[0], b[1], b[2], width);
    s.team = {1.0f, 1.0f, 1.0f, 2.0f};
    s.seq = -1;
    scene.push_back(s);
}

void SceneEmitter::unit_ring_colour(UnitFrame& uf) {
    const Unit& u = uf.u;
    constexpr std::array<float, 3> kSelectedRingRgb = {0.0f, 168.0f / 255.0f, 90.0f / 255.0f};
    constexpr std::array<float, 3> kSubgroupRingRgb = {0.0f, 250.0f / 255.0f, 25.0f / 255.0f};
    constexpr std::array<float, 3> kEnemyRingRgb = {230.0f / 255.0f, 0.0f, 0.0f};
    constexpr std::array<float, 3> kAllyRingRgb = {1.0f, 1.0f, 0.0f};
    std::array<float, 3> sel_rgb = kSelectedRingRgb, sub_rgb = kSubgroupRingRgb;
    std::array<float, 3> ally_rgb = kAllyRingRgb, foe_rgb = kEnemyRingRgb;
    if (cat_) {
        auto to_f = [](const std::array<std::uint8_t, 3>& c) {
            return std::array<float, 3>{float(c[0]) / 255.0f, float(c[1]) / 255.0f,
                                        float(c[2]) / 255.0f};
        };
        sel_rgb = to_f(sel_look.selected);
        sub_rgb = to_f(sel_look.subgroup);
        ally_rgb = to_f(sel_look.ally);
        foe_rgb = to_f(sel_look.enemy);
    }
    const std::array<float, 3>& own = uf.in_active_subgroup ? sub_rgb : sel_rgb;
    const std::array<float, 3>& foreign =
        world_.are_allied(u.player, cfg_.human_player) ? ally_rgb : foe_rgb;
    const std::array<float, 3>& rel = u.player == cfg_.human_player ? own : foreign;
    uf.ring_rc = u.player >= 0
                                  ? std::array<float, 4>{rel[0], rel[1], rel[2], 1.0f}
                                  : std::array<float, 4>{0.9f, 0.85f, 0.30f, 1.0f};
    uf.ring_rc[3] = 2.0f;
}

static std::map<int, formats::Model>& selection_ring_cache() {
    static std::map<int, formats::Model> cache;
    return cache;
}

void SceneEmitter::selection_rim(UnitFrame& uf, const formats::Model* rm, int key, float rr, float inner) {
    const float kInnerBoundary = sel_look.inner_boundary;
    const std::array<float, 4>& rc = uf.ring_rc;
    std::map<int, formats::Model>& ring_cache = selection_ring_cache();
    if (env_sel_rim_uniform || env_sel_band_flat || env_sel_band_radial) {
        render::SceneInstance ring;
        ring.model = rm;
        ring.world = render::translation(uf.wx, uf.wy, uf.wz + 0.05f) * render::scaling(rr, rr, 1.0f);
        ring.team = rc;
        ring.seq = -1;
        scene.push_back(ring);
    } else {
        const int kRimLayers = 6;
        const float d = 1.0f - kInnerBoundary, rad = kInnerBoundary;
        const float layer_alpha = 1.0f - std::pow(1.0f - 0.50f, 1.0f / float(kRimLayers));
        for (int li = 0; li < kRimLayers; ++li) {
            const float want = 2.0f * d * (float(li) + 0.5f) / float(kRimLayers);
            float lo_a = 0.0f, hi_a = 3.14159265f;
            for (int it = 0; it < 24; ++it) {
                const float mid = 0.5f * (lo_a + hi_a);
                const float th = 1.0f - (-d * std::cos(mid) + std::sqrt(rad * rad - d * d * std::sin(mid) * std::sin(mid)));
                (th > want ? lo_a : hi_a) = mid;
            }
            const float half = lo_a;
            const int akey = 300000 + key * 8 + li;
            auto ait = ring_cache.find(akey);
            if (ait == ring_cache.end())
                ait = ring_cache.emplace(akey, render::make_arc_ring_model(inner, 1, half / 3.14159265f, 64)).first;
            render::SceneInstance arc;
            arc.model = &ait->second;
            arc.world = render::translation(uf.wx, uf.wy,
                uf.wz + 0.05f) * render::rotation_z(-1.57079633f - half) * render::scaling(rr, rr, 1.0f);
            arc.team = rc;
            arc.seq = -1;
            arc.opacity = layer_alpha;
            scene.push_back(arc);
        }
    }
}

void SceneEmitter::selection_band(UnitFrame& uf, float rr, float inner) {
    const float kOuterWidth = sel_look.width;
    const float kInnerBoundary = sel_look.inner_boundary;
    const float kInnerFallOff = sel_look.inner_falloff;
    const std::array<float, 4>& rc = uf.ring_rc;
    std::map<int, formats::Model>& ring_cache = selection_ring_cache();
    if (env_sel_band_flat) {
        const float band_outer = rr * (1.0f - kOuterWidth);
        const float band_inner = kInnerBoundary / (1.0f - kOuterWidth);
        const int bkey = int(band_inner * 200.0f + 0.5f);
        auto bit = ring_cache.find(bkey);
        if (bit == ring_cache.end()) bit = ring_cache.emplace(bkey, render::make_ring_model(band_inner)).first;
        render::SceneInstance band;
        band.model = &bit->second;
        band.world = render::translation(uf.wx, uf.wy, uf.wz + 0.05f) * render::scaling(band_outer, band_outer, 1.0f);
        band.team = rc;
        band.seq = -1;
        band.opacity = kInnerFallOff;
        scene.push_back(band);
    } else if (!env_sel_band_radial) {
        const int kLayers = 8;
        const float max_off = 1.0f - kInnerBoundary;
        const float peak = 0.30f;
        for (int st = 0; st < kLayers; ++st) {
            const float shrink = 2.0f * max_off * float(st) / float(kLayers);
            const int ckey = 200000 + int(max_off * 1000.0f + 0.5f) * 100 + st;
            auto bit = ring_cache.find(ckey);
            if (bit == ring_cache.end()) bit = ring_cache.emplace(ckey, render::make_crescent_model(max_off,
                shrink)).first;
            render::SceneInstance band;
            band.model = &bit->second;
            band.world = render::translation(uf.wx, uf.wy, uf.wz + 0.05f) * render::scaling(rr * inner, rr * inner,
                1.0f);
            band.team = rc;
            band.seq = -1;
            band.opacity = peak / float(kLayers);
            scene.push_back(band);
        }
    } else {
        const int kSteps = 4;
        const float lo = kInnerBoundary, hi = std::max(kInnerBoundary + 0.01f, inner);
        for (int st = 0; st < kSteps; ++st) {
            const float r0 = lo + (hi - lo) * float(st) / float(kSteps),
                r1 = lo + (hi - lo) * float(st + 1) / float(kSteps);
            const float hole = r0 / r1;
            const int bkey = 100000 + int(hole * 2000.0f + 0.5f);
            auto bit = ring_cache.find(bkey);
            if (bit == ring_cache.end()) bit = ring_cache.emplace(bkey, render::make_ring_model(hole)).first;
            render::SceneInstance band;
            band.model = &bit->second;
            band.world = render::translation(uf.wx, uf.wy, uf.wz + 0.05f) * render::scaling(rr * r1, rr * r1, 1.0f);
            band.team = rc;
            band.seq = -1;
            band.opacity = 0.16f * (float(st) + 0.5f) / float(kSteps);
            scene.push_back(band);
        }
    }
}

void SceneEmitter::emit_selection_ring(UnitFrame& uf) {
    const Unit& u = uf.u;
    const float kOuterWidth = sel_look.width;
    const float ring_r = selection_ring_radius(scene_.authored_radius, cat_, u.catalog_id,
        float(u.radius.to_double()));
    const float rr = ring_r > 1e-3f ? ring_r : uf.visual_r;
    const float kLineWorld = env_sel_line_003 ? kOuterWidth : 0.05f;
    const float line_frac = env_sel_width_ratio ? kOuterWidth : std::min(0.5f, kLineWorld / std::max(rr, 1e-3f));
    const float inner = 1.0f - line_frac;
    const int key = int(inner * 2000.0f + 0.5f);
    std::map<int, formats::Model>& ring_cache = selection_ring_cache();
    auto rit = ring_cache.find(key);
    if (rit == ring_cache.end()) rit = ring_cache.emplace(key, render::make_ring_model(inner)).first;
    const formats::Model* rm = &rit->second;
    selection_rim(uf, rm, key, rr, inner);
    selection_band(uf, rr, inner);
}

void SceneEmitter::emit_hover_ring(UnitFrame& uf) {
    const Unit& u = uf.u;
    const float kPreOuterWidth = sel_look.width;
    constexpr float kPreInnerWidth = 0.09f;
    const int kPreSegments = sel_look.pre_segments;
    const float kPreSolid = sel_look.pre_solid;
    const float kPreAlpha = sel_look.pre_alpha;
    const float kPreRotPerSec = sel_look.pre_rotation;
    const float hole = 1.0f - (kPreOuterWidth + kPreInnerWidth);
    const int pkey = int(hole * 1000.0f) * 10000 + kPreSegments * 100 + int(kPreSolid * 99.0f);
    static std::map<int, formats::Model> pre_cache;
    auto pit = pre_cache.find(pkey);
    if (pit == pre_cache.end())
        pit = pre_cache.emplace(pkey, render::make_arc_ring_model(hole, kPreSegments, kPreSolid)).first;
    const formats::Model& pre_ring = pit->second;
    const float ring_r = selection_ring_radius(scene_.authored_radius, cat_, u.catalog_id,
        float(u.radius.to_double()));
    const float rr = ring_r > 1e-3f ? ring_r : uf.visual_r;
    const float spin = float(clock_ms_ * 0.001) * kPreRotPerSec * 6.2831853071795864f;
    render::SceneInstance hov;
    hov.model = &pre_ring;
    hov.world = render::translation(uf.wx, uf.wy, uf.wz + 0.05f) * render::rotation_z(spin) *
                render::scaling(rr, rr, 1.0f);
    hov.team = uf.ring_rc;
    hov.seq = -1;
    hov.opacity = kPreAlpha;
    scene.push_back(hov);
}

void SceneEmitter::emit_unit_ranges(UnitFrame& uf) {
    const Unit& u = uf.u;
    if (uf.selected && cat_ && u.player == cfg_.human_player && !u.catalog_id.empty()) {
        std::vector<double> radii;
        for (const data::Catalog::RangeRing& rr : cat_->unit_range_rings(u.catalog_id))
            if (rr.on_selection) radii.push_back(rr.radius);
        if (!armed_.cast_abil.empty())
            if (const auto r = (ctx_.casts ? ctx_.casts->catalog_of(world_, u.player, armed_.cast_abil) : *cat_).ability_range_ring(armed_.cast_abil)) radii.push_back(*r);
        for (double rad : radii) emit_range_ring(uf.wx, uf.wy, uf.wz, float(rad) + float(u.radius.to_double()));
    }
}

void SceneEmitter::emit_lift_tethers(UnitFrame& uf) {
    const Unit& u = uf.u;
    for (const sim::BehaviorInstance& bi : u.behaviors) {
        if (!bi.lift || bi.caster == sim::kNoTarget) continue;
        if (bi.caster >= world_.units().size()) continue;
        const sim::Unit& src = world_.units()[bi.caster];
        if (!src.alive) continue;
        static const bool kLiftTetherOld = std::getenv("OMC_LIFT_TETHER_OLD") != nullptr;
        if (!kLiftTetherOld &&
            std::any_of(scene_.beams.begin(), scene_.beams.end(), [&](const MatchScene::BeamFx& b) {
                return b.model && b.attacker == bi.caster && b.target == u.id && b.phase < 2;
            }))
            continue;
        float pa[3], pb[3];
        scene_.unit_attach_world(ctx_, camera_, src, nullptr, nullptr, pa);
        scene_.unit_attach_world(ctx_, camera_, u, nullptr, nullptr, pb);
        emit_beam(pa, pb, 0.25f);
    }
}

void SceneEmitter::emit_unit_marks(UnitFrame& uf) {
    const Unit& u = uf.u;
    unit_ring_colour(uf);
    if (mission_view_.hooks.ring_shown(u.id, uf.selected, mission_view_.hooks.room_tick + double(alpha))) emit_selection_ring(uf);
    if (!mission_view_.hooks.rings_hidden) {
        if (!uf.selected && ((u.id == pointer_.hover_unit && u.player >= 0) || mission_view_.hooks.speaking.count(u.id))) emit_hover_ring(uf);
        emit_unit_ranges(uf);
    }
    emit_flyer_helper(uf);
    emit_lift_tethers(uf);
}

void SceneEmitter::emit_healer_beams() {
    for (const sim::HealerInstance& h : world_.healers()) {
        if (h.caster >= world_.units().size() || h.target >= world_.units().size()) continue;
        const sim::Unit& src = world_.units()[h.caster];
        const sim::Unit& dst = world_.units()[h.target];
        if (!src.alive || !dst.alive) continue;
        static const bool kHealBeamOld = std::getenv("OMC_HEAL_BEAM_OLD") != nullptr;
        if (!kHealBeamOld && std::any_of(scene_.beams.begin(), scene_.beams.end(), [&](const MatchScene::BeamFx& b) {
                return b.heal && b.model && b.attacker == h.caster && b.target == h.target && b.phase < 2;
            }))
            continue;
        float pa[3], pb[3];
        scene_.unit_attach_world(ctx_, camera_, src, nullptr, nullptr, pa);
        scene_.unit_attach_world(ctx_, camera_, dst, nullptr, nullptr, pb);
        emit_beam(pa, pb, 0.18f);
    }
}

void SceneEmitter::emit_rally_flags() {
    if (models_ && ui_store_ && cat_ && cfg_.human_player >= 0)
        for (uint32_t sid : selection_) {
            if (sid >= world_.units().size()) continue;
            const Unit& su = world_.units()[sid];
            if (!su.alive || su.player != cfg_.human_player || su.catalog_id.empty()) continue;
            const int race = cat_->unit_race_index(su.catalog_id);
            const char* rid = race == 1 ? "CommandUIHarnessRallyProtoss" : race == 2
                ? "CommandUIHarnessRallyZerg" : "CommandUIHarnessRallyTerran";
            const formats::Model* rm = models_->cmodel(*ui_store_, rid);
            if (!rm) continue;
            std::uint32_t point = 0;
            for (const sim::SetDown::Leg& leg : sim::SetDown::rally_legs(su)) {
                const float rx = float(leg.x1.to_double()), ry = float(leg.y1.to_double());
                render::SceneInstance ri;
                ri.model = rm;
                ri.source_id = point == 0 ? render::source_id(render::SourceKind::Rally, sid) : render::source_id(render::SourceKind::Rally, sid, point);
                ++point;
                ri.world = render::translation(rx, ry, ground_z_at(rx, ry));
                ri.seq = render::select_sequence(*rm, {"Stand"}, sid);
                if (ri.seq >= 0 && std::size_t(ri.seq) < rm->sequences.size()) {
                    const float len = float(rm->sequences[std::size_t(ri.seq)].length_ms());
                    render::show_clip(ri, render::clip_clock(clock_ms_, double(len)));
                }
                ri.team = team_colour_for(cat_, su.player, false);
                ri.team_emissive = team_emissive_for(cat_, su.player);
                scene.push_back(ri);
            }
        }
}

void SceneEmitter::emit_placement_ranges() {
    if ((armed_.build || armed_.refinery) && cat_ && !armed_.proto.catalog_id.empty()) {
        const float gx = float(armed_.site_x.to_double()), gy = float(armed_.site_y.to_double());
        for (const data::Catalog::RangeRing& rr : cat_->unit_range_rings(armed_.proto.catalog_id))
            if (rr.on_placement)
                emit_range_ring(gx, gy, ground_z_at(gx, gy),
                    float(rr.radius) + float(armed_.proto.radius.to_double()));
    }
}

void SceneEmitter::emit_placement_ghost() {
    if (const formats::Model* gm = armed_.ghost_model(ctx_)) {
        bool all = true;
        for (char c : armed_.ghost.cell_ok) all = all && c != 0;
        if (armed_.ghost.cell_ok.empty()) all = armed_.ghost.ok;
        const float gx = armed_.ghost.x, gy = armed_.ghost.y;
        const std::array<float, 3> gs = data::resolve_unit_model_scale(*cat_, data::unit_actor_id(*cat_,
            armed_.ghost.unit_id));
        const float face = cat_->unit_facing_radians(armed_.ghost.unit_id);
        render::SceneInstance inst;
        inst.model = gm;
        inst.world = render::translation(gx, gy, ground_z_at(gx, gy)) * render::rotation_z(face + 1.5707963f) *
                     render::scaling(gs[0], gs[1], gs[2]);
        inst.seq = render::select_sequence(*gm, {"Stand"}, 0);
        inst.time_ms = 0.0f;
        inst.team = team_colour_for(cat_, cfg_.human_player, false);
        inst.team_emissive = team_emissive_for(cat_, cfg_.human_player);
        inst.opacity = 0.5f;
        inst.tint = all ? std::array<float, 3>{0.6f, 1.0f, 0.6f} : std::array<float, 3>{1.0f, 0.45f, 0.45f};
        static const bool kHoloOld = std::getenv("OMC_PLACEMENT_HOLO_OLD") != nullptr;
        if (!kHoloOld && gm != models_->cmodel(*ui_store_, armed_.ghost.unit_id)) {
            inst.opacity = 1.0f;
            if (all) inst.tint = {1.0f, 1.0f, 1.0f};
            if (inst.seq >= 0 && std::size_t(inst.seq) < gm->sequences.size()) {
                const float len = float(gm->sequences[std::size_t(inst.seq)].length_ms());
                render::show_clip(inst, render::clip_clock(clock_ms_, double(len)));
            }
        }
        scene.push_back(inst);
    }
}

}
