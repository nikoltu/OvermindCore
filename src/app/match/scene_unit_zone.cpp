#include "scene_emitter.hpp"

#include "omc/render/clip_clock.hpp"

namespace omc::app {

void SceneEmitter::emit_zone_marker(UnitFrame& uf, const std::string& actor) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    const auto zm = scene_.zone_marker.find(u.id);
    float zsc[3] = {1.0f, 1.0f, 1.0f};
    if (const formats::Model* mm = actor.empty() ? nullptr : models_->scaffold_model(*ui_store_, actor, zsc)) {
        render::SceneInstance zi;
        zi.model = mm;
        zi.source_id = render::source_id(render::SourceKind::Zone, u.id);
        const float zx = float(u.zone_x.to_double()), zy = float(u.zone_y.to_double());
        zi.world = render::translation(zx, zy, ground_z_at(zx, zy)) * render::scaling(zsc[0], zsc[1], zsc[2]);
        zi.team = inst.team;
        const double run_ms = zm != scene_.zone_marker.end()
            ? double(world_.tick() - zm->second.second) * 1000.0 /
                                                             double(sim::World::kTicksPerSecond)
                                                       : 1.0e6;
        const int birth = render::select_sequence(*mm, {"Birth"}, 0);
        const int stand = render::select_sequence(*mm, {"Stand"}, 0);
        const float blen = birth >= 0 ? float(mm->sequences[std::size_t(birth)].length_ms()) : 0.0f;
        if (birth >= 0 && run_ms < double(blen)) {
            zi.seq = birth;
            zi.time_ms = float(run_ms);
        } else if (stand >= 0) {
            zi.seq = stand;
            const float sl = float(mm->sequences[std::size_t(stand)].length_ms());
            if (sl > 0.0f) render::show_clip(zi, render::clip_clock(run_ms - double(blen), double(sl)), double(blen));
        } else {
            zi.seq = -1;
        }
        scene.push_back(zi);
    }
}

void SceneEmitter::build_zone_bed(MatchScene::ZoneBed& zb, const formats::Model* pm, const std::string& actor,
                                  const float (&psc)[3], float zx, float zy) {
    static const bool kZoneBoxOld = std::getenv("OMC_ZONE_BOX_OLD") != nullptr;
    static const bool kZoneAnimOld = std::getenv("OMC_ZONE_ANIM_OLD") != nullptr;
    formats::PlacedDoodad d{};
    d.sx = psc[0];
    d.sy = psc[1];
    d.sz = psc[2];
    zb.actor = actor;
    zb.x = zx;
    zb.y = zy;
    std::vector<float> zk(pm->projectors.size(), 1.0f);
    if (!kZoneBoxOld && kZoneAnimOld)
        for (std::size_t pi = 0; pi < pm->projectors.size(); ++pi) {
            const formats::M3Projector& pj = pm->projectors[pi];
            if (pj.material_type != 1 || pj.material_index >= pm->materials.size()) continue;
            for (const formats::M3Layer& ly : pm->materials[pj.material_index].layers) {
                if (ly.usage != "Diffuse") continue;
                if ((ly.word36 & 0xcu) != 0) break;
                const float til = ly.anim.uv_tiling[0];
                if (std::isfinite(til) && til > 1e-3f) zk[pi] = 1.0f / til;
                break;
            }
        }
    const std::function<float(std::size_t)> zscale = [&zk](std::size_t pi) { return pi < zk.size() ? zk[pi] : 1.0f; };
    if (kZoneBoxOld || !kZoneAnimOld) {
        zb.bed = build_projector_items(std::vector<ProjectorItem>{{pm, d}}, 100.0f, [&](float x,
            float y) { return ground_z_at(zx + x, zy + y); });
    } else {
        zb.bed = build_projector_items(std::vector<ProjectorItem>{{pm, d}}, 100.0f, [&](float x,
            float y) { return ground_z_at(zx + x, zy + y); }, 1.0f, nullptr, nullptr, &zscale);
        for (formats::M3Material& mt : zb.bed.materials)
            for (formats::M3Layer& ly : mt.layers)
                if (ly.usage == "Diffuse" && (ly.word36 & 0xcu) == 0) {
                    ly.anim.uv_tiling[0] = ly.anim.uv_tiling[1] = 1.0f;
                    ly.anim.uv_tiling_flags = 0;
                }
    }
}

static void animate_zone_layer(const formats::Model& pm, std::uint32_t zs, float ztime, const formats::M3Layer& from,
    formats::M3Layer& bl) {
    const formats::M3Layer::AnimRefs& a = from.anim;
    formats::M3Layer::AnimRefs& o = bl.anim;
    float v[3] = {0.0f, 0.0f, 0.0f};
    render::animated_layer_field(pm, zs, a.bright_mult_interp, a.bright_mult_flags, a.bright_mult_id, ztime, 1,
        &a.bright_mult, v);
    o.bright_mult = v[0];
    o.bright_mult_flags = 0;
    render::animated_layer_field(pm, zs, a.midtone_interp, a.midtone_flags, a.midtone_id, ztime, 1, &a.midtone_offset,
        v);
    o.midtone_offset = v[0];
    o.midtone_flags = 0;
    render::animated_layer_field(pm, zs, a.brightness_interp, a.brightness_flags, a.brightness_id, ztime, 1,
        &a.brightness, v);
    o.brightness = v[0];
    o.brightness_flags = 0;
    float til[2] = {a.uv_tiling[0], a.uv_tiling[1]};
    float ang[3] = {a.uv_angle[0], a.uv_angle[1], a.uv_angle[2]};
    float off[2] = {a.uv_offset[0], a.uv_offset[1]};
    render::animated_layer_field(pm, zs, a.uv_tiling_interp, a.uv_tiling_flags, a.uv_tiling_id, ztime, 2, a.uv_tiling,
        til);
    render::animated_layer_field(pm, zs, a.uv_angle_interp, a.uv_angle_flags, a.uv_angle_id, ztime, 3, a.uv_angle, ang);
    render::animated_layer_field(pm, zs, a.uv_offset_interp, a.uv_offset_flags, a.uv_offset_id, ztime, 2, a.uv_offset,
        off);
    if (bl.usage == "AlphaMask") return;
    o.uv_tiling[0] = til[0];
    o.uv_tiling[1] = til[1];
    o.uv_angle[2] = ang[2];
    o.uv_offset[0] = off[0];
    o.uv_offset[1] = off[1];
    o.uv_tiling_flags = o.uv_angle_flags = o.uv_offset_flags = 0;
    if (bl.usage == "Diffuse" && std::isfinite(til[0]) && std::isfinite(til[1]) && std::isfinite(ang[2])) {
        const float ca = std::cos(ang[2]), sa = std::sin(ang[2]);
        const float tx = 0.5f * til[0], ty = 0.5f * til[1];
        o.uv_offset[0] = off[0] + 0.5f - (ca * tx - sa * ty);
        o.uv_offset[1] = off[1] + 0.5f - (sa * tx + ca * ty);
    }
}

static void animate_zone_bed(formats::Model& bed, const formats::Model& pm, std::uint32_t zs, float ztime) {
    for (formats::M3Material& bm : bed.materials) {
        const formats::M3Material* sm = nullptr;
        for (const formats::M3Material& cand : pm.materials)
            if (cand.name == bm.name) { sm = &cand; break; }
        if (!sm) continue;
        for (formats::M3Layer& bl : bm.layers) {
            const formats::M3Layer* sl = nullptr;
            for (const formats::M3Layer& cl : sm->layers)
                if (cl.usage == bl.usage) { sl = &cl; break; }
            if (!sl) continue;
            animate_zone_layer(pm, zs, ztime, *sl, bl);
        }
    }
}

static float zone_bed_opacity(const formats::Model* pm, double zone_age_ms, double kZoneLifeMs) {
    static const bool kZoneTimingOld = std::getenv("OMC_ZONE_TIMING_OLD") != nullptr;
    float att = 0.0f, dec = 0.0f;
    for (const formats::M3Projector& pj : pm->projectors)
        if (pj.type == 1) {
            att = std::max(att, pj.life_attack);
            dec = std::max(dec, pj.life_decay);
        }
    const double age_s = zone_age_ms * 0.001;
    float op = att > 0.0f && age_s < double(att) ? float(age_s / double(att)) : 1.0f;
    if (dec > 0.0f && kZoneLifeMs > 0.0) {
        const double rem = kZoneLifeMs * 0.001 - age_s;
        if (kZoneTimingOld) {
            if (rem < double(dec)) op = std::min(op, float(std::max(0.0, rem / double(dec))));
        } else if (rem < 0.0) {
            op = std::min(op, float(std::max(0.0, 1.0 + rem / double(dec))));
        }
    }
    return std::max(op, 0.02f);
}

void SceneEmitter::zone_bed_look(UnitFrame& uf, render::SceneInstance& zi, formats::Model& bed,
                                 const formats::Model* pm, double zone_age_ms) {
    const Unit& u = uf.u;
    const int zbirth = render::select_sequence(*pm, {"Birth"}, -1);
    const int zstand = render::select_sequence(*pm, {"Stand"}, -1);
    const double blen = zbirth >= 0 ? double(pm->sequences[std::size_t(zbirth)].length_ms()) : 0.0;
    int zseq = -1;
    float ztime = 0.0f;
    if (zbirth >= 0 && zone_age_ms < blen) {
        zseq = zbirth;
        ztime = float(zone_age_ms);
    } else if (zstand >= 0) {
        zseq = zstand;
        const double sl = double(pm->sequences[std::size_t(zstand)].length_ms());
        ztime = sl > 0.0 ? float(std::fmod(zone_age_ms - blen, sl)) : 0.0f;
    }
    if (zseq >= 0) animate_zone_bed(bed, *pm, std::uint32_t(zseq), ztime);
    zi.opacity = zone_bed_opacity(pm, zone_age_ms, *scene_.zone_life_ms);
    zi.fx.uv_clamp[2] = 1.0f;
    static const bool kZoneColourOld = std::getenv("OMC_ZONE_COLOUR_OLD") != nullptr;
    if (!kZoneColourOld) {
        static const bool kZoneCurveOld = std::getenv("OMC_ZONE_CURVE_OLD") != nullptr;
        zi.fx.cloak_e_f[0] = kZoneCurveOld ? 2.0f : 1.0f;
        zi.fx.cloak_env_f[0] = kZoneCurveOld ? 0.72f : 0.55f;
        zi.fx.cloak_env_f[1] = 0.2f;
    }
    zi.team = team_colour_for(cat_, u.player, false);
    zi.team_emissive = team_emissive_for(cat_, u.player);
}

void SceneEmitter::emit_zone_bed(UnitFrame& uf, const std::string& actor, double zone_age_ms) {
    const Unit& u = uf.u;
    render::SceneInstance& inst = uf.inst;
    static const bool kZoneBoxOld = std::getenv("OMC_ZONE_BOX_OLD") != nullptr;
    static const bool kZoneAnimOld = std::getenv("OMC_ZONE_ANIM_OLD") != nullptr;
    float psc[3] = {1.0f, 1.0f, 1.0f};
    const formats::Model* pm = models_->scaffold_projector(*ui_store_, actor, psc);
    if (!pm) return;
    const float zx = float(u.zone_x.to_double()), zy = float(u.zone_y.to_double());
    MatchScene::ZoneBed& zb = scene_.zone_beds[u.id];
    if (zb.actor != actor || zb.x != zx || zb.y != zy)
        build_zone_bed(zb, pm, actor, psc, zx, zy);
    if (!zb.bed.vertex_count) return;
    render::SceneInstance zi;
    zi.model = &zb.bed;
    zi.world = render::translation(zx, zy, 0.03f);
    zi.team = inst.team;
    zi.seq = -1;
    if (!kZoneAnimOld && !kZoneBoxOld) zone_bed_look(uf, zi, zb.bed, pm, zone_age_ms);
    scene.push_back(zi);
}

void SceneEmitter::emit_zone_arrows(UnitFrame& uf) {
    const Unit& u = uf.u;
    if (!scene_.zone_arrows)
        scene_.zone_arrows = std::array<double, 2>{
            cat_->scalar_num("CActorRange", "LiberatorAGSearchRange", "Range").value_or(0.0),
            cat_->scalar_num("CActorRange", "LiberatorAGSearchRange", "IconArcLength").value_or(0.0)};
    const double kRangeR = (*scene_.zone_arrows)[0], kArcLen = (*scene_.zone_arrows)[1];
    if (kRangeR > 0.0 && kArcLen > 0.0) {
        const int arcs = std::max(1, int(6.283185307179586 * kRangeR / kArcLen));
        const float solid = float(std::min(1.0, 0.33 * kArcLen * double(arcs) / (6.283185307179586 * kRangeR)));
        static std::map<int, formats::Model> arc_cache;
        const int akey = arcs * 1000 + int(solid * 100.0f);
        auto ait = arc_cache.find(akey);
        if (ait == arc_cache.end()) ait = arc_cache.emplace(akey,
            render::make_arc_ring_model(1.0f - 0.085f / float(kRangeR), arcs, solid, 6)).first;
        const float zx = float(u.zone_x.to_double()), zy = float(u.zone_y.to_double());
        const float half = 3.14159265f * solid / float(arcs);
        render::SceneInstance ar;
        ar.model = &ait->second;
        ar.world = render::translation(zx, zy, ground_z_at(zx,
            zy) + 0.06f) * render::rotation_z(-half) * render::scaling(float(kRangeR), float(kRangeR), 1.0f);
        ar.team = {0.5f, 0.53f, 0.62f, 2.0f};
        ar.seq = -1;
        scene.push_back(ar);
    }
}

void SceneEmitter::emit_unit_zone(UnitFrame& uf) {
    const Unit& u = uf.u;
    if (!scene_.zone_markers || !world_.has_zone(u.id) || !models_ || !ui_store_) {
        if (!scene_.zone_beds.empty()) scene_.zone_beds.erase(u.id);
        return;
    }
    const auto zm = scene_.zone_marker.find(u.id);
    const std::string actor = zm != scene_.zone_marker.end()
        ? zm->second.first : scene_.zone_marker_of(ctx_, u.catalog_id);
    emit_zone_marker(uf, actor);
    static const bool kZoneSplatOld = std::getenv("OMC_ZONE_SPLAT_OLD") != nullptr;
    static const bool kZoneLifeOld = std::getenv("OMC_ZONE_LIFE_OLD") != nullptr;
    if (!scene_.zone_life_ms) {
        scene_.zone_life_ms = 0.0;
        if (cat_) {
            const std::string eff = "LiberatorTargetMorphDelayPersistent";
            const double count = cat_->scalar_num("CEffect", eff, "PeriodCount").value_or(0.0);
            const std::vector<std::string> per = cat_->array_links("CEffect", eff, "PeriodicPeriodArray");
            const double period = per.empty() ? 0.0 : std::strtod(per[0].c_str(), nullptr);
            scene_.zone_life_ms = count * period * 1000.0;
        }
    }
    const double kZoneLifeMs = *scene_.zone_life_ms;
    static const bool kZoneTimingOld = std::getenv("OMC_ZONE_TIMING_OLD") != nullptr;
    const double zone_raw_ms = zm != scene_.zone_marker.end()
        ? double(world_.tick() - zm->second.second) * 1000.0 / double(sim::World::kTicksPerSecond) : 0.0;
    const double zone_age_ms = kZoneTimingOld ||
        zm == scene_.zone_marker.end()
            ? zone_raw_ms : std::max(0.0, zone_raw_ms - 1000.0 / double(sim::World::kTicksPerSecond));
    const bool zone_expired = !kZoneLifeOld && kZoneLifeMs > 0.0 && zone_age_ms >= kZoneLifeMs;
    double zone_decay_ms = 0.0;
    if (!kZoneTimingOld && !actor.empty()) {
        float dsc[3] = {1.0f, 1.0f, 1.0f};
        if (const formats::Model* dm = models_->scaffold_projector(*ui_store_, actor, dsc))
            for (const formats::M3Projector& pj : dm->projectors)
                if (pj.type == 1) zone_decay_ms = std::max(zone_decay_ms, double(pj.life_decay) * 1000.0);
    }
    const bool zone_gone = !kZoneLifeOld && kZoneLifeMs > 0.0 && zone_age_ms >= kZoneLifeMs + zone_decay_ms;
    if (!kZoneSplatOld && !actor.empty() && !zone_gone) emit_zone_bed(uf, actor, zone_age_ms);
    static const bool kZoneArrowsOld = std::getenv("OMC_ZONE_ARROWS_OLD") != nullptr;
    if (!kZoneArrowsOld && cat_ && zone_expired) emit_zone_arrows(uf);
}

}
