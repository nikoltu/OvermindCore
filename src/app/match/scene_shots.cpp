#include "scene_emitter.hpp"

#include "omc/render/clip_clock.hpp"

namespace omc::app {

void SceneEmitter::emit_beams() {
    for (MatchScene::BeamFx& b : scene_.beams) {
        if (!b.model || b.attacker >= world_.units().size()) continue;
        const Unit& from = world_.units()[b.attacker];
        if (fog_ready && from.player != cfg_.human_player &&
            fog_view_.vision.state_at(from.x, from.y) != sim::Visibility::Visible)
            continue;
        float a[3];
        scene_.unit_attach_world(ctx_, camera_, from, b.site ? b.site : (b.heal
            ? "Ref_Center" : "Ref_Weapon"), "Ref_Center", a);
        if (b.target < world_.units().size() && world_.units()[b.target].alive)
            scene_.unit_attach_world(ctx_, camera_, world_.units()[b.target], "Ref_Center", nullptr, b.to, true);
        const float dx = b.to[0] - a[0], dy = b.to[1] - a[1];
        const float yaw = (dx != 0.0f || dy != 0.0f) ? std::atan2(dy, dx) : 0.0f;
        render::SceneInstance inst;
        inst.model = b.model;
        inst.source_id = render::source_id(render::SourceKind::Beam, b.attacker, b.slot, b.heal, b.continuous ? 0u : b.target);
        inst.world = render::translation(a[0], a[1], a[2]) * render::rotation_z(yaw + 1.5707963f) *
                     render::scaling(b.scale, b.scale, b.scale);
        inst.seq = b.seq[b.phase];
        inst.time_ms = b.time_ms;
        if (b.phase == 1) render::show_opened(inst, b.seq[0], b.time_ms, b.turns);
        else render::show_turns(inst, 0);
        inst.team = {0, 0, 0, -1.0f};
        inst.beam_bone = b.beam_bone;
        inst.beam_target = {b.to[0], b.to[1], b.to[2]};
        scene.push_back(inst);
    }
}

float model_blend_ms(const data::Catalog& cat, const std::string& model_id) {
    const auto v = cat.scalar("CModel", model_id, "AnimBlendTime");
    const double s = v && !v->empty() ? std::strtod(v->c_str(), nullptr) : 0.0;
    return s > 0.0 ? float(s * 1000.0) : 0.0f;
}

static MatchScene::MissileLook read_missile_look(const data::Catalog& cat, const formats::Model* mm,
                                                 const std::string& id) {
    using MissileLook = MatchScene::MissileLook;
    MissileLook l;
    if (const auto an = cat.weapon_missile_anim(id)) {
        if (!an->props.empty()) {
            l.seq = render::select_sequence(*mm, an->props, 0);
            l.forever = an->forever;
        }
        if (l.seq < 0 && !an->opening.empty()) {
            l.seq = render::select_sequence(*mm, an->opening, 0);
            l.forever = false;
            if (!an->content.empty()) l.then_seq = render::select_sequence(*mm, an->content, 0);
            if (l.seq < 0) {
                l.seq = l.then_seq;
                l.then_seq = -1;
                l.forever = l.seq >= 0;
            }
        }
    }
    if (const auto mid = cat.weapon_missile_model_id(id)) {
        l.scale = data::resolve_model_scale(cat, *mid);
        l.blend_ms = model_blend_ms(cat, *mid);
    }
    return l;
}

void SceneEmitter::missile_look(render::SceneInstance& shot, const formats::Model* mm, const std::string& id,
                                float flown_ms) {
    if (!cat_ || !mm) return;
    using MissileLook = MatchScene::MissileLook;
    std::map<std::pair<std::uint64_t, std::string>, MissileLook>& looks = scene_.missile_looks;
    auto lk = looks.find({model_cache_key(mm), id});
    if (lk == looks.end())
        lk = looks.emplace(std::make_pair(model_cache_key(mm), id), read_missile_look(*cat_, mm, id)).first;
    const MissileLook& l = lk->second;
    shot.world = shot.world * render::scaling(l.scale[0], l.scale[1], l.scale[2]);
    if (l.seq < 0 || std::size_t(l.seq) >= mm->sequences.size()) return;
    shot.seq = l.seq;
    const float len = float(mm->sequences[std::size_t(l.seq)].length_ms());
    float t = std::max(0.0f, flown_ms);
    if (l.then_seq >= 0 && std::size_t(l.then_seq) < mm->sequences.size() && t >= len) {
        shot.seq = l.then_seq;
        const float tl = float(mm->sequences[std::size_t(l.then_seq)].length_ms());
        t -= len;
        render::show_clip(shot, render::clip_clock(double(t), double(tl)), double(len));
        render::blend_from(shot, l.seq, len, t, l.blend_ms);
        return;
    }
    if (len > 0.0f && l.forever) render::show_clip(shot, render::clip_clock(double(t), double(len)));
    else render::show_clip(shot, render::ClipClock{double(t), double(len > 0.0f ? std::min(t, len) : t), 0});
}

void SceneEmitter::aim_shot(const sim::World::ShotView& sv, float sx, float sy, float& sz, float& yaw) {
    if (sv.target < world_.units().size()) {
        const sim::Unit& t = world_.units()[sv.target];
        const float tx = float(t.x.to_double()), ty = float(t.y.to_double());
        if (tx != sx || ty != sy) yaw = std::atan2(ty - sy, tx - sx);
        if (t.id < scene_.driver.actors.size()) {
            render::ActorInstance& ta = scene_.driver.actors[t.id];
            render::Mat4 att;
            const int tseq = ta.model ? ta.current_sequence() : -1;
            if (tseq >= 0 &&
                render::attachment_transform(*ta.model, "Ref_Center", std::uint32_t(tseq),
                                             ta.current_time(), att))
                sz = ground_z_at(tx, ty) + att.m[14];
        }
    }
}

float SceneEmitter::lift_shot(const sim::World::ShotView& sv, const Unit& shooter, float& sz) {
    const float impact_z = sz;
    float launch_z = ground_z_at(float(shooter.x.to_double()), float(shooter.y.to_double()));
    if (shooter.id < scene_.driver.actors.size()) {
        render::ActorInstance& sa = scene_.driver.actors[shooter.id];
        render::Mat4 latt;
        const int sseq = sa.model ? sa.current_sequence() : -1;
        if (sseq >= 0 &&
            (render::attachment_transform(*sa.model, "Ref_Weapon", std::uint32_t(sseq), sa.current_time(), latt) ||
             render::attachment_transform(*sa.model, "Ref_Center", std::uint32_t(sseq), sa.current_time(), latt)))
            launch_z += latt.m[14];
        if (shooter.flying && cat_) launch_z += cat_->unit_display_height(shooter.catalog_id);
    }
    const float prog = std::min(1.0f, std::max(0.0f, float(sv.progress.to_double())));
    sz = launch_z + (impact_z - launch_z) * prog;
    return launch_z;
}

void SceneEmitter::emit_shot(const sim::World::ShotView& sv) {
    if (sv.attacker >= world_.units().size()) return;
    const sim::Unit& shooter = world_.units()[sv.attacker];
    const std::string& wid = sv.slot == 1 ? shooter.wpn2_id : shooter.wpn_id;
    const formats::Model* mm = models_->missile_model(*ui_store_, wid);
    if (OMC_ENV_ONCE("OMC_SHOT_TRACE")) {
        static std::set<std::string> told;
        if (told.insert(shooter.catalog_id + "/" + wid).second)
            std::fprintf(stderr, "[shot] %s weapon '%s' slot %d in flight -> %s\n", shooter.catalog_id.c_str(),
                wid.c_str(), int(sv.slot), mm ? "a missile model" : "NO MODEL");
    }
    if (!mm) return;
    if (fog_ready && shooter.player != cfg_.human_player &&
        fog_view_.vision.state_at(sv.x, sv.y) != sim::Visibility::Visible)
        return;
    const float sx = float(sv.x.to_double()), sy = float(sv.y.to_double());
    float sz = ground_z_at(sx, sy);
    float yaw = 0.0f;
    aim_shot(sv, sx, sy, sz, yaw);
    const float shot_launch_z = lift_shot(sv, shooter, sz);
    render::SceneInstance shot;
    shot.model = mm;
    shot.source_id = render::source_id(render::SourceKind::Shot, sv.attacker, sv.slot, sv.launch_x.raw(), sv.launch_y.raw());
    shot.world = render::translation(sx, sy, sz) * render::rotation_z(yaw + 1.5707963f);
    shot.team = {0, 0, 0, -1.0f};
    shot.seq = -1;
    const float lx = float(sv.launch_x.to_double()) - sx, ly = float(sv.launch_y.to_double()) - sy;
    const float spd = float(sv.speed.to_double());
    missile_look(shot, mm, wid, spd > 0.0f ? std::sqrt(lx * lx + ly * ly) / spd * 1000.0f : 0.0f);
    static const bool kShotPath = std::getenv("OMC_SHOT_NO_PATH") == nullptr;
    if (kShotPath && sv.speed.raw() > 0) {
        shot.path_from = {float(sv.launch_x.to_double()), float(sv.launch_y.to_double()), shot_launch_z};
        shot.path_speed = float(sv.speed.to_double());
        float trail_s = 0.0f;
        for (const formats::M3Particle& pe : mm->particles)
            if (pe.trailing_flag) trail_s = std::max(trail_s, std::max(pe.lifetime, pe.rand_life2
                ? pe.lifetime2 : 0.0f));
        const std::string key = std::to_string(sv.attacker) + "/" + std::to_string(int(sv.slot)) + "/" + std::to_string(sv.launch_x.raw()) + "/" + std::to_string(sv.launch_y.raw());
        if (trail_s > 0.0f) scene_.shots_seen[key] = MatchScene::SeenShot{shot, clock_ms_, trail_s};
    }
    scene.push_back(shot);
}

void SceneEmitter::emit_spent_effects() {
    for (std::size_t k = 0; k < scene_.spent_fx.size();) {
        const float gone = float(scene_.cloak_clock_ms - scene_.spent_fx[k].start_ms);
        if (gone < 0.0f || gone > scene_.spent_fx[k].life_ms) {
            scene_.spent_fx.erase(scene_.spent_fx.begin() + long(k));
            continue;
        }
        render::SceneInstance spent = scene_.spent_fx[k].inst;
        spent.time_ms = spent.emit_end_ms + gone;
        scene.push_back(spent);
        ++k;
    }
    for (auto it = scene_.shots_seen.begin(); it != scene_.shots_seen.end();) {
        if (it->second.last_ms >= clock_ms_) { ++it; continue; }
        const float gone = float((clock_ms_ - it->second.last_ms) * 0.001);
        if (gone > it->second.trail_s || gone < 0.0f) { it = scene_.shots_seen.erase(it); continue; }
        render::SceneInstance spent = it->second.inst;
        spent.path_ended_s = gone;
        if (!render::clip_clock_old() && spent.fx_clock_ms >= 0.0) spent.fx_clock_ms += double(gone) * 1000.0;
        scene.push_back(spent);
        ++it;
    }
}

void SceneEmitter::emit_pending_shot(const sim::PendingEffect& pe) {
    if (pe.missile_tag == 0 || pe.flight.raw() <= 0) return;
    if (scene_.effect_tag_names.empty())
        for (const std::string& id : cat_->ids("CEffect")) scene_.effect_tag_names.emplace(behavior_id_hash(id), id);
    const auto nm = scene_.effect_tag_names.find(pe.missile_tag);
    if (nm == scene_.effect_tag_names.end()) return;
    const formats::Model* mm = models_->missile_model(*ui_store_, nm->second);
    if (!mm) return;
    float tx = float(pe.ctx.tx.to_double()), ty = float(pe.ctx.ty.to_double());
    if (pe.home && pe.ctx.target < world_.units().size() && world_.units()[pe.ctx.target].alive) {
        tx = float(world_.units()[pe.ctx.target].x.to_double());
        ty = float(world_.units()[pe.ctx.target].y.to_double());
    }
    const float lx = float(pe.lx.to_double()), ly = float(pe.ly.to_double());
    if (fog_ready && fog_view_.vision.state_at(pe.lx, pe.ly) != sim::Visibility::Visible &&
        fog_view_.vision.state_at(pe.ctx.tx, pe.ctx.ty) != sim::Visibility::Visible)
        return;
    const float prog = std::min(1.0f, std::max(0.0f, 1.0f - float(pe.remaining.to_double() / pe.flight.to_double())));
    const float mx = lx + (tx - lx) * prog, my = ly + (ty - ly) * prog;
    float launch_z = ground_z_at(lx, ly) + 1.0f;
    if (pe.ctx.source < world_.units().size()) {
        const sim::Unit& su = world_.units()[pe.ctx.source];
        float a3[3];
        scene_.unit_attach_world(ctx_, camera_, su, "Ref_Weapon", "Ref_Center", a3);
        launch_z = a3[2];
    }
    static const bool kVisualsOld = std::getenv("OMC_ACTOR_VISUALS_OLD") != nullptr;
    float impact_z = ground_z_at(tx, ty) + 0.5f;
    if (!kVisualsOld && pe.home && pe.ctx.target < world_.units().size() && world_.units()[pe.ctx.target].alive) {
        float c3[3];
        scene_.unit_attach_world(ctx_, camera_, world_.units()[pe.ctx.target], "Ref_Center", nullptr, c3);
        impact_z = c3[2];
    }
    render::SceneInstance shot;
    shot.model = mm;
    shot.source_id = render::source_id(render::SourceKind::Pending, pe.id, pe.born, pe.missile_tag, pe.lx.raw(), pe.ly.raw());
    const float yaw = (tx != lx || ty != ly) ? std::atan2(ty - ly, tx - lx) : 0.0f;
    shot.world = render::translation(mx, my,
        launch_z + (impact_z - launch_z) * prog) * render::rotation_z(yaw + 1.5707963f);
    shot.team = {0, 0, 0, -1.0f};
    shot.seq = -1;
    if (!kVisualsOld && pe.flight.raw() > 0) {
        const float ddx = tx - lx, ddy = ty - ly;
        shot.path_from = {lx, ly, launch_z};
        shot.path_speed = std::sqrt(ddx * ddx + ddy * ddy) / float(pe.flight.to_double());
    }
    missile_look(shot, mm, nm->second, float((pe.flight - pe.remaining).to_double()) * 1000.0f);
    scene.push_back(shot);
}

void SceneEmitter::emit_missiles() {
    if (!models_ || !ui_store_) return;
    for (const sim::World::ShotView& sv : world_.shots_in_flight()) emit_shot(sv);
    emit_spent_effects();
    if (!cat_) return;
    for (const sim::PendingEffect& pe : world_.pending_effects()) emit_pending_shot(pe);
}

}
