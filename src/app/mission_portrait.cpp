#include <algorithm>
#include <cstdlib>
#include <exception>

#include "omc/render/console_panel.hpp"
#include "omc/app/hud_mission_ui.hpp"
#include "omc/app/melee_game.hpp"

namespace omc::app {

namespace {

struct PortraitScope {
    float time = portrait_time_ms();
    PortraitDof dof = portrait_dof();
    int mode = portrait_load_mode();
    std::string sequence = portrait_sequence();
    ~PortraitScope() {
        portrait_time_ms() = time;
        portrait_dof() = dof;
        portrait_load_mode() = mode;
        portrait_sequence() = sequence;
    }
};

}

MissionPortraitImage MeleeGame::mission_portrait_image(const MissionCaption& speaker, int w, int h) {
    MissionPortraitImage image;
    if (!speaker.has_portrait() || w <= 0 || h <= 0) return image;
    if (mission_view_.portrait) return mission_view_.portrait(speaker, w, h);
    if (!portrait_renderer_ || !models_ || !ui_store_) return image;
    const bool later = portrait_async_ && !warming_;
    const MeleeModels::Portrait* p = nullptr;
    if (!speaker.model.empty() || speaker.unit.empty() || !later || models_->prefetch_portrait(*ui_store_, speaker.unit))
        p = models_->speaker_portrait(*ui_store_, speaker.unit, speaker.model);
    if (!p) return image;

    const std::string key = p->path + "|" + speaker.animation + "|" + std::to_string(speaker.start_tick);
    if (key != mission_portrait_key_) {
        mission_portrait_key_ = key;
        mission_portrait_start_ms_ =
            clock_ms_ - double(std::max<std::int64_t>(0, world_.tick() - speaker.start_tick)) * 1000.0 / double(sim::World::kTicksPerSecond);
    }
    PortraitCache& cache = mission_portrait_cache_;
    if (portrait_hz_ > 0.0f && !warming_ && cache.path == key && cache.w == std::uint32_t(w) && cache.h == std::uint32_t(h) && !cache.img.empty() &&
        clock_ms_ >= cache.at_ms && clock_ms_ - cache.at_ms < 1000.0 / double(portrait_hz_) - 0.5) {
        image.rgba = cache.img;
    } else {
        const PortraitScope keep;
        portrait_time_ms() = std::getenv("OMC_PORTRAIT_STILL") ? 0.0f : float(std::max(1.0, clock_ms_ - mission_portrait_start_ms_));
        PortraitDof& dof = portrait_dof();
        dof.focus = p->dof_focus;
        dof.start = p->dof_start;
        dof.end = p->dof_end;
        dof.amount = p->dof_amount;
        portrait_sequence() = speaker.animation;
        if (speaker.animation.empty() && !std::getenv("OMC_STORY_PORTRAIT_OLD"))
            for (const formats::M3Sequence& s : p->model.sequences)
                if (s.name.compare(0, 4, "Talk") == 0) {
                    portrait_sequence() = s.name;
                    break;
                }
        portrait_load_mode() = later ? 1 : 0;
        try {
            image.rgba = portrait_renderer_(*ui_store_, p->model, p->fov_rad, p->cam_bone, p->znear, p->zfar, std::uint32_t(w), std::uint32_t(h),
                                            p->light.found ? &p->light : nullptr);
        } catch (const std::exception&) {
            image.rgba.clear();
        }
        cache.path = key;
        cache.w = std::uint32_t(w);
        cache.h = std::uint32_t(h);
        cache.at_ms = clock_ms_;
        cache.img = image.rgba;
    }
    image.w = std::uint32_t(w);
    image.h = std::uint32_t(h);
    return image;
}

void MeleeGame::mission_portrait_window(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, const HudRect& r,
                                        const std::vector<MissionCaption>& captions) {
    if (mission_hud_old()) {
        if (!captions.empty() && !captions.back().speaker.empty()) mission_portrait_draw(out, view_w, view_h, r, MissionPortraitImage{});
        return;
    }
    const HudRect in = mission_portrait_picture(view_h, r);
    for (auto it = captions.rbegin(); it != captions.rend(); ++it) {
        const MissionPortraitImage image = mission_portrait_image(*it, in.w(), in.h());
        if (!image.ok()) continue;
        mission_portrait_draw(out, view_w, view_h, r, image);
        return;
    }
}

}
