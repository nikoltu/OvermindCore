#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>

#include "omc/audio/mixer.hpp"
#include "omc/render/console_panel.hpp"
#include "omc/render/face_pose.hpp"
#include "omc/app/film_caption.hpp"
#include "omc/app/hud_mission_ui.hpp"
#include "omc/app/melee_audio.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/app/placed_portrait.hpp"
#include "omc/app/portrait_clip.hpp"
#include "omc/render/quality.hpp"

namespace omc::app {

namespace {

struct PortraitScope {
    float time = portrait_time_ms();
    PortraitDof dof = portrait_dof();
    int mode = portrait_load_mode();
    std::string sequence = portrait_sequence();
    std::vector<render::SceneFace> faces = render::scene_faces();
    ~PortraitScope() {
        portrait_time_ms() = time;
        portrait_dof() = dof;
        portrait_load_mode() = mode;
        portrait_sequence() = sequence;
        render::scene_faces() = std::move(faces);
    }

    void speak(const MissionCaption& speaker, const formats::Model& model) const {
        const std::string& who = speaker.model.empty() ? speaker.unit : speaker.model;
        const render::SceneFace* found = nullptr;
        for (const render::SceneFace& f : faces)
            if (f.unit == 0 && f.who == who) found = &f;
        if (!found && speaker.talking && !faces.empty()) found = &faces.front();
        render::scene_faces().clear();
        if (found && !render::portrait_still()) render::scene_faces().push_back({0, who, &model, found->over});
    }
};

void framed_portrait(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const HudRect& in, const MissionPortraitImage& image,
                     const ui::PaintImage& border) {
    using namespace mission_hud;
    draw::blit_fit(out, view_w, view_h, in.x0, in.y0, in.x1, in.y1, image.rgba.data(), image.w, image.h, draw::Fit::Cover);
    const int step = std::max(2, mission_hud_px(view_h, kPortraitScanStep)), line = std::max(1, mission_hud_px(view_h, kPortraitScanLine));
    for (int y = in.y0; y < in.y1; y += step)
        draw::fill_a(out, view_w, view_h, in.x0, y, in.x1, std::min(y + line, in.y1), kScanRgb[0], kScanRgb[1], kScanRgb[2], kScanAlpha);
    portrait_border_draw(border, {float(in.x0), float(in.y0), float(in.w()), float(in.h())}, out, view_w, view_h);
}

}

MissionPortraitImage MeleeGame::mission_portrait_image(const MissionCaption& speaker, int w, int h) {
    MissionPortraitImage image;
    if (!speaker.has_portrait() || w <= 0 || h <= 0) return image;
    if (mission_view_.portrait) return mission_view_.portrait(speaker, w, h);
    if (!portrait_renderer_ || !models_ || !ui_store_) return image;
    const bool later = portrait_async_ && !warming_;
    const MeleeModels::Portrait* p = nullptr;
    const bool ready = !later || (room_models_old() ? !speaker.model.empty() || speaker.unit.empty() || models_->prefetch_portrait(*ui_store_, speaker.unit)
                                     : models_->speaker_ready(*ui_store_, speaker.unit, speaker.model, speaker.camera));
    if (ready) p = models_->speaker_portrait(*ui_store_, speaker.unit, speaker.model, speaker.camera);
    image.loading = !ready;
    if (!p) return image;

    const std::string key = p->path + "|" + speaker.camera + "|" + speaker.animation + "|" + std::to_string(speaker.start_tick) + "|" + speaker.light +
                            (speaker.base.empty() ? std::string() : "|" + speaker.base);
    bool fresh = false;
    LivePortrait& live = live_portraits_.at(key, std::uint32_t(w), std::uint32_t(h), clock_ms_, fresh);
    if (fresh) {
        static const bool trace = std::getenv("OMC_PLACED_PORTRAIT_TRACE") != nullptr;
        if (trace && speaker.placed)
            std::fprintf(stderr, "[portrait] %s camera '%s' lens %.3f focus %.3f from %.3f to %.3f strength %.2f%s clip '%s' -> '%s' of %zu, %dx%d\n", p->path.c_str(), speaker.camera.c_str(), double(p->fov_rad),
                         double(p->dof_focus), double(p->dof_start), double(p->dof_end), double(p->dof_amount), p->dof_ref[0].anim_flags || p->dof_ref[3].anim_flags ? " moving" : "",
                         speaker.animation.c_str(), placed_clip(p->model, speaker.animation).c_str(), p->model.sequences.size(), w, h);
        live.start_ms =
            clock_ms_ - double(std::max<std::int64_t>(0, world_.tick() - speaker.start_tick)) * 1000.0 / double(sim::World::kTicksPerSecond);
    }
    const data::EnvLight* light = p->light.found ? &p->light : nullptr;
    if (!speaker.light.empty() && cat_) {
        const auto [asked, fresh] = mission_view_.hooks.portrait_lights.try_emplace(speaker.light);
        if (fresh) {
            asked->second = data::resolve_environment_light(*cat_, speaker.light);
            asked->second.params["ExposureAsAuthored"] = 1.0;
        }
        if (asked->second.found && asked->second.light_id == speaker.light) light = &asked->second;
    }
    const float hz = render::portrait_still() ? 1.0f : portrait_hz_;
    if (hz > 0.0f && !warming_ && !live.picture.empty() && clock_ms_ >= live.drawn_ms && clock_ms_ - live.drawn_ms < 1000.0 / double(hz) - 0.5) {
        image.rgba = live.picture;
    } else {
        const PortraitScope keep;
        keep.speak(speaker, p->model);
        portrait_time_ms() = render::portrait_still() ? 0.0f : float(std::max(1.0, clock_ms_ - live.start_ms));
        portrait_sequence() = speaker.placed ? placed_clip(p->model, speaker.animation) : speaker.animation;
        if (speaker.animation.empty() && (speaker.talking || portrait_sequence().empty()) && !std::getenv("OMC_STORY_PORTRAIT_OLD"))
            for (const formats::M3Sequence& s : p->model.sequences)
                if (s.name.compare(0, 4, "Talk") == 0) {
                    portrait_sequence() = s.name;
                    break;
                }
        if (!speaker.animation.empty() && !campaign::native_switch("OMC_PORTRAIT_CLIPS_OLD")) {
            const double base_ms = double(world_.tick() - speaker.base_tick) * 1000.0 / double(sim::World::kTicksPerSecond);
            const std::string clip = portrait_sequence(), base = speaker.placed ? placed_clip(p->model, speaker.base) : speaker.base;
            const PortraitClipShown shown = portrait_clip_at(p->model, clip, portrait_time_ms(), speaker.loops, speaker.holds, base, base_ms, speaker.base_holds);
            if (shown.sequence >= 0) {
                portrait_sequence() = p->model.sequences[std::size_t(shown.sequence)].name;
                portrait_time_ms() = float(std::max(1.0, shown.ms));
            }
        }
        const MeleeModels::Focus focus = MeleeModels::portrait_focus(*p, portrait_sequence(), portrait_time_ms());
        portrait_dof() = {focus.focus, focus.start, focus.end, focus.amount, portrait_dof().px_scale};
        portrait_load_mode() = later ? 1 : 0;
        try {
            image.rgba = portrait_renderer_(*ui_store_, p->model, speaker.placed ? placed_lens(p->fov_rad, w, h) : p->fov_rad, p->cam_bone, p->znear, p->zfar, std::uint32_t(w), std::uint32_t(h),
                                            light);
        } catch (const std::exception&) {
            image.rgba.clear();
        }
        live.drawn_ms = clock_ms_;
        live.picture = image.rgba;
    }
    image.w = std::uint32_t(w);
    image.h = std::uint32_t(h);
    image.loading = later && image.rgba.empty();
    return image;
}

void MeleeGame::mission_portrait_window(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, const HudRect& r,
                                        const std::vector<MissionCaption>& captions) {
    if (mission_hud_old()) {
        if (!captions.empty() && !captions.back().speaker.empty()) mission_portrait_draw(out, view_w, view_h, r, MissionPortraitImage{});
        return;
    }
    if (render::render_quality().portraits == render::PortraitView::Off) return;
    const HudRect in = mission_portrait_picture(view_h, r);
    for (auto it = captions.rbegin(); it != captions.rend(); ++it) {
        const MissionPortraitImage image = mission_portrait_image(*it, in.w(), in.h());
        if (!image.ok() && face_comes(image)) return;
        if (!image.ok()) continue;
        if (!hud_switch_set("OMC_MISSION_FRAME_OLD") && ui_store_) {
            if (!help_glue_) help_glue_ = std::make_unique<RetailGlue>(*ui_store_);
            if (help_glue_->ready()) {
                const RetailGlue::SkinScope skin(*help_glue_, ui::layout_race_suffix(human_race()));
                if (const ui::PaintImage border = help_glue_->image("@@UI/PortraitBorder"); border.ok()) {
                    framed_portrait(out, view_w, view_h, in, image, border);
                    return;
                }
            }
        }
        mission_portrait_draw(out, view_w, view_h, r, image);
        return;
    }
}

std::vector<std::string> MissionMatch::models_of(const std::string& speaker) const {
    std::vector<std::string> out;
    const campaign::ConversationIndex* who = load_.conversations ? load_.conversations->index("Characters|" + speaker) : nullptr;
    if (!who) return out;
    for (const auto& [use, model] : who->model)
        if (!model.empty() && std::find(out.begin(), out.end(), model) == out.end()) out.push_back(model);
    return out;
}

std::vector<render::FaceSpeaker> MissionMatch::speakers_of(const std::string& sound, const campaign::SpeakerRef& portrait) {
    std::vector<render::FaceSpeaker> out;
    if (sound.empty()) return out;
    const std::optional<campaign::PortraitTalk> talk = ms_->spoken_line();
    const auto& units = game_->world().units();
    if (talk && talk->sound == sound && talk->unit >= 0 && std::size_t(talk->unit) < units.size()) {
        const std::string& type = units[std::size_t(talk->unit)].catalog_id;
        out.push_back({std::uint32_t(talk->unit) + 1, type, {type, {}, false}});
    }
    if (talk && talk->sound == sound)
        for (const std::string& model : models_of(talk->speaker)) out.push_back({0, model, {{}, model, true}});
    const std::string& shown = portrait.model.empty() ? portrait.unit : portrait.model;
    const auto same = [&](const render::FaceSpeaker& s) { return s.unit == 0 && s.who == shown; };
    if (portrait.found() && std::none_of(out.begin(), out.end(), same)) out.push_back({0, shown, {portrait.unit, portrait.model, true}});
    return out;
}

void MissionMatch::prepare_faces() {
    const auto& units = game_->world().units();
    for (const campaign::PortraitTalk& t : ms_->take_coming_lines()) {
        const render::FaceVoice voice{formats::face_line_name(ms_->voice_file(t.sound)), ms_->voice_reader(t.sound)};
        if (t.unit >= 0 && std::size_t(t.unit) < units.size()) faces_->prepare({units[std::size_t(t.unit)].catalog_id, {}, false}, voice);
        for (const std::string& model : models_of(t.speaker)) faces_->prepare({{}, model, true}, voice);
    }
}

void MissionMatch::step_faces() {
    const double real = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (sounds_held_ && !campaign::native_switch("OMC_SCENE_MENU_CLOCK_OLD")) face_rest_ms_ = real - face_ms_;
    if (sounds_held_) return;
    struct Heard : render::VoicePlace {
        const MatchSound* sound = nullptr;
        double played_seconds(int voice) const override { return sound->played_seconds(voice); }
    } heard;
    heard.sound = &game_->script_sound();
    const double now = face_ms_ = real - face_rest_ms_;
    std::vector<render::SceneFace>& faces = render::scene_faces();
    faces_->step(heard, now, faces);
    const bool bound = std::any_of(faces.begin(), faces.end(), [](const render::SceneFace& f) { return f.unit != 0; });
    if (bound && !game_->story_scene_shown())
        for (render::SceneFace& f : faces) f.looks.clear();
}

}
