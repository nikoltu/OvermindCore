#include "omc/render/cutscene_render.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "omc/casc/storage.hpp"
#include "omc/data/environment.hpp"
#include "omc/formats/m3.hpp"
#include "omc/render/clip_clock.hpp"
#include "omc/render/scene_kept.hpp"

namespace omc::app {

std::vector<std::uint8_t> render_cutscene(casc::Storage& store, const std::vector<CutsceneActorPose>& actors, const render::Camera& cam,
                                          std::uint32_t w, std::uint32_t h, const data::EnvLight* env) {
    if (!w || !h) return {};
    std::vector<render::SceneInstance> scene;
    for (const CutsceneActorPose& a : actors) {
        if (!a.model || a.model->vertex_count == 0) continue;
        static const bool no_ref_old = std::getenv("OMC_NO_MATREF_DRAW_OLD") != nullptr;
        if (!no_ref_old && a.model->particles.empty() && a.model->ribbons.empty() && a.model->materials.empty()) continue;
        render::SceneInstance inst;
        inst.model = a.model;
        inst.world = a.world;
        inst.team = a.team;
        inst.tint = a.tint;
        inst.opacity = a.opacity;
        inst.seq = a.model->sequences.empty() ? -1 : 0;
        for (std::size_t q = 0; q < a.model->sequences.size(); ++q)
            if (a.model->sequences[q].name == (a.anim.empty() ? std::string("Stand") : a.anim)) {
                inst.seq = int(q);
                break;
            }
        inst.time_ms = a.time_ms;
        inst.fx_clock_ms = a.run_ms >= 0.0 ? a.run_ms : double(a.time_ms);
        static const bool turns_old = std::getenv("OMC_SCENE_TURNS_OLD") != nullptr;
        if (inst.seq >= 0 && inst.time_ms > 0.0f) {
            const float len = float(a.model->sequences[std::size_t(inst.seq)].length_ms());
            inst.time_ms = len > 1.0f ? std::fmod(inst.time_ms, len) : 0.0f;
            inst.looped = inst.fx_clock_ms > double(inst.time_ms) + 1.0 ? 1 : 0;
            if (!turns_old && len > 1.0f) inst.looped = render::clip_turns(render::clip_clock(a.time_ms, double(len)).turns);
        }
        for (const CutsceneActorPose::Overlay& o : a.overlays)
            for (std::size_t q = 0; q < a.model->sequences.size(); ++q)
                if (o.weight > 0.0f && a.model->sequences[q].name == o.anim) {
                    render::ClipLayer L;
                    L.seq = std::uint32_t(q);
                    const float len = float(a.model->sequences[q].length_ms());
                    L.time_ms = len > 1.0f && o.time_ms > 0.0f ? std::fmod(o.time_ms, len) : 0.0f;
                    L.weight = o.weight;
                    inst.global_layers.push_back(L);
                    break;
                }
        scene.push_back(inst);
    }
    if (scene.empty()) return {};
    try {
        const data::EnvLight* pe = env && env->found ? env : nullptr;
        char key[200];
        std::snprintf(key, sizeof(key), "cutscene:%p:%p:%s:%.6f:%zu", static_cast<const void*>(pe), static_cast<const void*>(&store),
                      pe ? pe->light_id.c_str() : "-", pe ? pe->hdr_exposure : 0.0, pe ? pe->params.size() : std::size_t(0));
        const render::RenderResult r = render::render_scene_kept(render::kept_scene_tag() + "|" + key, scene, w, h, cam, &store, pe);
        if (r.rgba.size() == std::size_t(w) * h * 4) return r.rgba;
    } catch (...) {
    }
    return {};
}

}
