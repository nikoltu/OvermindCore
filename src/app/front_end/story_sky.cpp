#include "omc/app/front_end.hpp"

#include "omc/render/anim.hpp"
#include "omc/render/clip_clock.hpp"

namespace omc::app {

void FrontEnd::story_sky(bool stays, std::vector<render::SceneInstance>& scene, const render::Camera& cam) {
    if (!stays || !campaign_.mission_match || !skirmish_ || !skirmish_->story_view() || campaign::native_switch("OMC_ROOM_SKY_OLD")) return;
    const campaign::RoomState& room = campaign_.mission_match->script().room_state();
    const double tick = skirmish_->mission_hooks().room_now();
    for (std::size_t kind = 0; kind < room.backgrounds.size(); ++kind) {
        const campaign::RoomBackground& sky = room.backgrounds[kind];
        const formats::Model* model = sky.model.empty() ? nullptr : models_.sky_model(store_, sky.model);
        if (!model) continue;
        render::SceneInstance inst;
        inst.model = model;
        inst.backdrop = true;
        inst.world = sky_place(kind, *model, cam);
        inst.seq = render::select_sequence(*model, {"Stand"}, 0);
        if (inst.seq < 0 && !model->sequences.empty()) inst.seq = 0;
        const double ms = sky.ms(tick);
        const double length = inst.seq >= 0 ? double(model->sequences[std::size_t(inst.seq)].length_ms()) : 0.0;
        const render::ClipClock clip = render::clip_clock(ms, length);
        inst.time_ms = float(length > 0.0 ? clip.at_ms : ms);
        inst.fx_clock_ms = ms;
        inst.looped = render::clip_clock_old() ? std::int8_t(clip.turns > 0) : render::clip_turns(clip.turns);
        inst.clip_rate = float(sky.speed / 100.0);
        scene.push_back(std::move(inst));
    }
}

}
