#include "scene_emitter.hpp"

#include "omc/render/clip_clock.hpp"

namespace omc::app {

void SceneEmitter::emit_corpses() {
    for (const MatchScene::Corpse& c : scene_.corpses) {
        if (!c.model) continue;
        if (fog_ready && c.player != cfg_.human_player &&
            !hud_fog_body_drawn(fog_body_state(c.player, int(fog_view_.vision.state_at(sim::Fixed::from_double(c.x),
                sim::Fixed::from_double(c.y))), fog_view_.hidden_black), FogVisibility(c.fog_visibility)))
            continue;
        if (fog_hides_enemy(c.player, c.x, c.y, c.fog_visibility)) continue;
        render::SceneInstance inst;
        inst.model = c.model;
        inst.source_id = render::source_id(render::SourceKind::Corpse, render::source_part(c.x), render::source_part(c.y), c.player);
        inst.world = render::translation(c.x, c.y, c.z) * c.orient * render::scaling(c.scale[0], c.scale[1],
            c.scale[2]);
        inst.seq = c.seq;
        inst.time_ms = c.time_ms;
        render::show_turns(inst, c.turns);
        inst.team = team_colour_for(cat_, c.player, false);
        inst.team_emissive = team_emissive_for(cat_, c.player);
        scene.push_back(inst);
    }
}

void SceneEmitter::emit_death_splats() {
    for (const MatchScene::DeathSplat& s : scene_.death_splats) {
        if (fog_ready && s.player != cfg_.human_player &&
            fog_view_.vision.state_at(sim::Fixed::from_double(s.x),
                sim::Fixed::from_double(s.y)) != sim::Visibility::Visible)
            continue;
        const float op = s.opacity();
        if (op <= 0.0f) continue;
        render::SceneInstance inst;
        inst.model = &s.mesh;
        inst.world = render::translation(s.x, s.y, 0.03f);
        inst.mesh_version = s.mesh_key;
        inst.team = {0.0f, 0.0f, 0.0f, -1.0f};
        inst.seq = s.seq;
        inst.time_ms = s.seq >= 0 ? std::min(s.age_ms, std::max(0.0f, s.length_ms - 1.0f)) : 0.0f;
        inst.opacity = op;
        scene.push_back(inst);
    }
}

void SceneEmitter::add_nova_blasts() {
    static const bool kNovaBlastOld = std::getenv("OMC_NOVA_BLAST_OLD") != nullptr;
    if (!kNovaBlastOld && cat_ && models_ && ui_store_ && !scene_.nova_blast_by_unit.empty()) {
        const std::vector<sim::World::NovaBody> now = world_.nova_bodies();
        for (const sim::World::NovaBody& p : scene_.nova_prev) {
            bool live = false;
            for (const sim::World::NovaBody& n : now) live = live || n.caster == p.caster;
            if (live || p.caster >= world_.units().size()) continue;
            auto it = scene_.nova_blast_by_unit.find(world_.units()[p.caster].catalog_id);
            if (it == scene_.nova_blast_by_unit.end()) continue;
            const formats::Model* bm = models_->cmodel(*ui_store_, it->second);
            if (!bm || bm->sequences.empty()) continue;
            MatchScene::ImpactFx bf;
            bf.model = bm;
            bf.seq = render::select_sequence(*bm, {"Birth", "Stand"}, 0);
            if (bf.seq < 0) bf.seq = 0;
            bf.length_ms = float(bm->sequences[std::size_t(bf.seq)].length_ms());
            static const bool kBlastScaleOld = std::getenv("OMC_NOVA_BLAST_SCALE_OLD") != nullptr;
            if (!kBlastScaleOld)
                if (const auto sm = cat_->scalar("CModel", it->second, "ScaleMax"); sm && !sm->empty()) {
                    const float v = std::strtof(sm->c_str(), nullptr);
                    if (v > 0.0f) bf.scale = v;
                }
            bf.x = p.x;
            bf.y = p.y;
            bf.z = ground_z_at(bf.x, bf.y);
            bf.player = p.owner;
            bf.serial = ++scene_.fx_serial;
            if (scene_.impacts.size() < 512) scene_.impacts.push_back(bf);
        }
        scene_.nova_prev = now;
    }
}

void SceneEmitter::emit_nova_bodies() {
    static const bool kNovaBodyOld = std::getenv("OMC_NOVA_BODY_OLD") != nullptr;
    if (!kNovaBodyOld && cat_ && models_ && ui_store_ && !scene_.nova_body_by_unit.empty())
        for (const sim::World::NovaBody& n : world_.nova_bodies()) {
            if (n.caster >= world_.units().size()) continue;
            auto it = scene_.nova_body_by_unit.find(world_.units()[n.caster].catalog_id);
            if (it == scene_.nova_body_by_unit.end()) continue;
            if (fog_ready && n.owner != cfg_.human_player &&
                fog_view_.vision.state_at(sim::Fixed::from_double(n.x),
                    sim::Fixed::from_double(n.y)) != sim::Visibility::Visible)
                continue;
            const formats::Model* m = models_->ensure(*ui_store_, it->second);
            if (!m) continue;
            const std::array<float, 3> sc = data::resolve_unit_model_scale(*cat_, data::unit_actor_id(*cat_,
                it->second));
            const float dx = n.tx - n.x, dy = n.ty - n.y;
            const float yaw = dx * dx + dy * dy > 1e-6f ? std::atan2(dy, dx) : cat_->unit_facing_radians(it->second);
            const bool moving = dx * dx + dy * dy > 1e-4f;
            render::SceneInstance inst;
            inst.model = m;
            inst.source_id = render::source_id(render::SourceKind::Nova, n.caster);
            inst.world = render::translation(n.x, n.y, ground_z_at(n.x, n.y)) * render::rotation_z(yaw + 1.5707963f) *
                         render::scaling(sc[0], sc[1], sc[2]);
            inst.seq = render::select_sequence(*m, {moving ? "Walk" : "Stand"}, 0);
            const float len = inst.seq >= 0 ? float(m->sequences[std::size_t(inst.seq)].length_ms()) : 0.0f;
            render::show_clip(inst, render::clip_clock(double(n.age) * 1000.0, double(len)));
            inst.team = team_colour_for(cat_, n.owner, false);
            inst.team_emissive = team_emissive_for(cat_, n.owner);
            scene.push_back(inst);
        }
}

void SceneEmitter::emit_impacts() {
    for (const MatchScene::ImpactFx& f : scene_.impacts) {
        if (!f.model) continue;
        if (fog_ready && f.player != cfg_.human_player &&
            fog_view_.vision.state_at(sim::Fixed::from_double(f.x),
                sim::Fixed::from_double(f.y)) != sim::Visibility::Visible)
            continue;
        render::SceneInstance inst;
        inst.model = f.model;
        inst.source_id = render::source_id(render::SourceKind::Impact, f.serial);
        inst.world = render::translation(f.x, f.y, f.z) * render::rotation_z(f.yaw + 1.5707963f) *
                     render::scaling(f.scale, f.scale, f.scale);
        inst.seq = f.seq;
        inst.time_ms = f.time_ms;
        inst.team = {0, 0, 0, -1.0f};
        scene.push_back(inst);
    }
}

void SceneEmitter::emit_effect_doodads() {
    for (const MatchScene::EffectDoodad& d : scene_.effect_doodads) {
        if (!d.model) continue;
        if (fog_ready && d.player != cfg_.human_player &&
            fog_view_.vision.state_at(sim::Fixed::from_double(d.x),
                sim::Fixed::from_double(d.y)) != sim::Visibility::Visible)
            continue;
        const int sq = d.seq[d.phase] >= 0 ? d.seq[d.phase] : (d.seq[1] >= 0 ? d.seq[1] : 0);
        render::SceneInstance inst;
        inst.model = d.model;
        inst.source_id = render::source_id(render::SourceKind::Effect, d.serial);
        inst.world = render::translation(d.x, d.y, d.z) * render::rotation_z(d.yaw + 1.5707963f);
        inst.seq = sq;
        inst.time_ms = d.time_ms;
        if (d.phase == 1) render::show_opened(inst, d.seq[0], d.time_ms, d.turns);
        else render::show_turns(inst, 0);
        if (d.phase == 1 && d.turns == 0 && d.seq[0] >= 0)
            render::blend_from(inst, d.seq[0], render::clip_length(*d.model, d.seq[0]), d.time_ms, d.blend_ms);
        inst.team = {0, 0, 0, -1.0f};
        scene.push_back(inst);
    }
}

}
