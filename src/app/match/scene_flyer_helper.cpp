#include "scene_emitter.hpp"

#include <algorithm>

namespace omc::app {

void SceneEmitter::emit_flyer_helper(UnitFrame& uf) {
    const Unit& u = uf.u;
    if (!u.flying || !u.alive || !cat_ || !models_ || !ui_store_) return;
    FlyerHelper& helper = scene_.flyer;
    const FlyerHelper::Show show = helper.now(mission_view_.hooks.menu_items.flyer_show, mission_view_.hooks.rings_hidden);
    if (!FlyerHelper::wanted(show, u.id == pointer_.hover_unit, uf.selected)) {
        if (u.id < helper.marks.size()) helper.marks[u.id].aimed = false;
        return;
    }
    helper.read(*models_, *ui_store_, *cat_);
    const FlyerHelper::Look& look = helper.look;
    if (!look.splat) return;
    FlyerHelper::Mark& m = helper.mark(u.id);
    if (!m.placed || m.x != uf.wx || m.y != uf.wy) {
        m.placed = true;
        m.x = uf.wx;
        m.y = uf.wy;
        m.z = ground_z_at(m.x, m.y);
        for (const float side : {-look.splat_reach, look.splat_reach}) m.z = std::max({m.z, ground_z_at(m.x + side, m.y), ground_z_at(m.x, m.y + side)});
        m.z += 0.05f;
        ++helper.placed;
    }
    const bool aimed = (armed_.attack || armed_.casting()) && u.id == pointer_.hover_unit;
    render::SceneInstance splat;
    splat.model = look.splat;
    splat.source_id = render::source_id(render::SourceKind::Flyer, u.id, 0);
    splat.world = render::translation(m.x, m.y, m.z) * render::scaling(look.splat_scale, look.splat_scale, look.splat_scale);
    splat.seq = look.splat_seq;
    splat.tint = helper.tint(m, aimed, clock_ms_, uf.inst.tint);
    splat.opacity = uf.body_opacity * (uf.cloak_fx && scene_.cloak_look.valid() && uf.cloak_state.seq >= 0 ? uf.cloak_state.look.opacity : 1.0f);
    scene.push_back(splat);
    if (!look.beam) return;
    render::SceneInstance beam;
    beam.model = look.beam;
    beam.source_id = render::source_id(render::SourceKind::Flyer, u.id, 1);
    beam.world = render::translation(uf.wx, uf.wy, uf.wz) * render::scaling(look.beam_scale, look.beam_scale, look.beam_scale);
    beam.seq = look.beam_seq;
    beam.tint = splat.tint;
    beam.opacity = splat.opacity;
    beam.beam_bone = look.beam_bone;
    beam.beam_target = {m.x, m.y, m.z};
    scene.push_back(beam);
}

}
