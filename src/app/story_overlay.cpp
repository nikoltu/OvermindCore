#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <map>
#include <memory>
#include <optional>

#include "omc/app/front_end.hpp"
#include "omc/app/live_portraits.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/placed_portrait.hpp"
#include "omc/app/planet_window.hpp"
#include "omc/app/portraits_view.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/text_tag_view.hpp"
#include "omc/app/window_film.hpp"
#include "omc/campaign/unit_films.hpp"
#include "omc/render/project.hpp"
#include "omc/render/surface_pictures.hpp"

namespace omc::app {

namespace {

class GamePortraits : public PortraitRenderer {
public:
    MeleeGame* game = nullptr;
    std::int64_t tick = 0;

    ui::PaintImage picture(const PortraitShot& shot, bool& failed) override {
        failed = false;
        if (!game || !shot.w || !shot.h) return {};
        MissionPortraitImage image = game->mission_portrait_image(portrait_speaker(shot, tick), int(shot.w), int(shot.h));
        failed = !image.ok() && !image.loading;
        return faces_.take(shot.portrait, shot.model, std::move(image));
    }

private:
    KeptFaces faces_;
};

void credits_paint(RetailGlue& glue, std::int64_t amount, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) {
    constexpr float kPageHeight = 1200.0f, kWide = 280.0f, kRight = 7.0f, kText = 20.0f;
    const std::size_t bytes = std::size_t(w) * h * 4;
    if (out.size() != bytes) out.assign(bytes, 0);
    const float k = float(h) / kPageHeight;
    const float x1 = float(w) - kRight * k, x0 = x1 - kWide * k;
    const ui::PaintImage left = glue.image("@@UI/CreditsPanelBackground_Left"), middle = glue.image("@@UI/CreditsPanelBackground_Middle"),
                         right = glue.image("@@UI/CreditsPanelBackground_Right");
    if (!left.ok() || !middle.ok() || !right.ok()) return;
    ui::PaintTarget target;
    target.rgba = &out;
    target.w = w;
    target.h = h;
    const float left_end = x0 + float(left.w) * k, right_start = x1 - float(right.w) * k, bottom = float(middle.h) * k;
    const auto piece = [&](const ui::PaintImage& image, float from, float to) {
        ui::blit_frame(target, int(std::lround(from)), 0, int(std::lround(to)), int(std::lround(bottom)), image, ui::SliceKind::Stretch, false, k, 255, 255, 255, 1.0f, false);
    };
    piece(left, x0, left_end);
    piece(middle, left_end, right_start);
    piece(right, right_start, x1);
    std::string number = std::to_string(amount);
    for (std::size_t at = number.size(); at > 3 && number[at - 4] != '-';) number.insert(at -= 3, ",");
    const int from = int(std::lround(x0 + kText * k)), to = int(std::lround(x1 - kText * k)), low = int(std::lround(bottom));
    glue.draw_label(out, w, h, from, 0, to, low, glue.text("@UI/Credits_Colon"), "@@CreditsPanelLabel", k, ui::FrameLook{}, 1.0f);
    glue.draw_label(out, w, h, from, 0, to, low, number, "@@CreditsPanelValue", k, ui::FrameLook{}, 1.0f);
}

bool in_sight(const render::Mat4& view, const formats::Model& model, const render::Mat4& world) {
    constexpr float kRoom = 1.5f;
    float size = 0.0f, at[3], centre[3];
    for (int i = 0; i < 3; ++i) centre[i] = 0.5f * (model.bounds_min[i] + model.bounds_max[i]);
    for (int i = 0; i < 3; ++i) {
        const float half = 0.5f * (model.bounds_max[i] - model.bounds_min[i]);
        size += half * half;
    }
    if (size <= 0.0f) return true;
    float grown = 0.0f;
    for (int c = 0; c < 3; ++c) {
        const float* a = &world.m[std::size_t(c) * 4];
        grown = std::max(grown, a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    }
    for (int i = 0; i < 3; ++i) at[i] = world.m[std::size_t(i)] * centre[0] + world.m[std::size_t(4 + i)] * centre[1] + world.m[std::size_t(8 + i)] * centre[2] + world.m[std::size_t(12 + i)];
    const float reach = std::sqrt(std::max(size, model.bounds_radius * model.bounds_radius) * grown) * kRoom;
    const auto& m = view.m;
    for (int axis = 0; axis < 2; ++axis)
        for (const float side : {1.0f, -1.0f}) {
            float plane[4];
            for (int c = 0; c < 4; ++c) plane[c] = m[std::size_t(c * 4 + 3)] + side * m[std::size_t(c * 4 + axis)];
            const float n = std::sqrt(plane[0] * plane[0] + plane[1] * plane[1] + plane[2] * plane[2]);
            if (plane[0] * at[0] + plane[1] * at[1] + plane[2] * at[2] + plane[3] < -reach * n) return false;
        }
    return true;
}

void to_screen_size(std::uint32_t& w, std::uint32_t& h, std::vector<std::uint8_t>& rgba) {
    if (w == render::kSurfaceWide && h == render::kSurfaceTall) return;
    render::SurfacePicture in;
    in.w = w;
    in.h = h;
    in.rgba = std::shared_ptr<const std::vector<std::uint8_t>>(std::shared_ptr<void>(), &rgba);
    rgba = render::fit_picture(in, render::kSurfaceWide, render::kSurfaceTall);
    w = render::kSurfaceWide;
    h = render::kSurfaceTall;
}

}

struct StoryOverlay {
    struct Surface {
        std::uint32_t w = 0, h = 0;
        std::uint64_t serial = 0;
        std::shared_ptr<const std::vector<std::uint8_t>> rgba;

        void take(const ui::PaintImage& in, bool solid) {
            static std::uint64_t next = 0;
            std::vector<std::uint8_t> pixels(in.rgba->begin(), in.rgba->begin() + std::ptrdiff_t(std::size_t(in.w) * in.h * 4));
            if (solid)
                for (std::size_t i = 0; i < pixels.size(); i += 4) {
                    for (std::size_t k = 0; k < 3; ++k) pixels[i + k] = std::uint8_t(unsigned(pixels[i + k]) * pixels[i + 3] / 255u);
                    pixels[i + 3] = 255;
                }
            if (rgba && w == in.w && h == in.h && *rgba == pixels) return;
            w = in.w;
            h = in.h;
            rgba = std::make_shared<const std::vector<std::uint8_t>>(std::move(pixels));
            serial = ++next;
        }
    };
    GamePortraits renderer;
    std::unique_ptr<PortraitsView> portraits;
    std::unique_ptr<video::FilmSound> portrait_sound;
    std::unique_ptr<video::DialogFilms> portrait_films;
    std::unique_ptr<video::FilmSound> sound;
    std::unique_ptr<video::UnitFilms> films;
    std::map<std::pair<std::int64_t, std::string>, Surface> film_surfaces;
    video::UnitFilms::Told films_over;
    std::map<std::int32_t, Surface> channels;
    std::vector<std::int32_t> channels_shown;
    std::map<std::int64_t, std::string> traced;
    std::map<std::int32_t, std::int64_t> loads_told;
    std::weak_ptr<const MissionMatch> loads_of;
    std::map<const formats::Model*, bool> has_film;

    std::vector<campaign::UnitFilm> own_films(const campaign::RoomState& room, const std::vector<const formats::Model*>& models) {
        std::vector<campaign::UnitFilm> out;
        const auto of = [](std::int64_t unit) { return [unit](const auto& e) { return e.unit == unit; }; };
        for (std::size_t i = 0; i < models.size(); ++i) {
            if (!models[i]) continue;
            const auto [at, fresh] = has_film.try_emplace(models[i], false);
            if (fresh) at->second = !video::film_layer(*models[i], "video").empty();
            const std::int64_t unit = std::int64_t(i) + 1;
            if (!at->second || std::any_of(room.films.begin(), room.films.end(), of(unit)) || std::any_of(room.textures.begin(), room.textures.end(), of(unit))) continue;
            campaign::UnitFilm film;
            film.unit = unit;
            film.slot = "video";
            film.flags = campaign::kFilmLoops;
            out.push_back(std::move(film));
        }
        return out;
    }
};

void FrontEnd::story_films_free() {
    render::scene_surface_pictures().clear();
    if (video::DialogFilms::old()) return;
    story_dialog_films_free();
    if (!campaign_.story_overlay || !campaign_.story_overlay->films) return;
    campaign_.story_overlay->films->frame(std::vector<campaign::UnitFilm>{}, 0.0);
    campaign_.story_overlay->films_over.clear();
}

void FrontEnd::story_screens(bool stays, std::uint32_t view_w, std::uint32_t view_h) {
    std::vector<render::SurfacePicture>& shown = render::scene_surface_pictures();
    shown.clear();
    if (!stays || !campaign_.mission_match || !skirmish_ || campaign::native_switch("OMC_SURFACE_FILMS_OLD")) return story_films_free();
    const campaign::RoomState& room = campaign_.mission_match->script().room_state();
    if (!campaign_.story_overlay) campaign_.story_overlay = std::make_shared<StoryOverlay>();
    StoryOverlay& s = *campaign_.story_overlay;
    const auto model_of = [this](std::int64_t unit) -> const formats::Model* {
        const auto& poses = skirmish_->pick_poses();
        if (unit < 0) {
            const campaign::Portrait* p = campaign_.mission_match->script().portraits().portrait(std::int32_t(-unit));
            if (!p || p->source != campaign::PortraitSource::Model || p->model.empty() || (!room_models_old() && !models_.speaker_ready(store_, std::string(), p->model))) return nullptr;
            const MeleeModels::Portrait* face = models_.speaker_portrait(store_, std::string(), p->model);
            return face ? &face->model : nullptr;
        }
        return unit > 0 && std::size_t(unit) <= poses.size() ? poses[std::size_t(unit - 1)].model : nullptr;
    };
    if (!s.films) {
        const auto load = [this](const std::string& path) { return read_film(store_, path); };
        const auto path = [this, model_of](const campaign::UnitFilm& film) {
            const std::string chosen = campaign_.mission_match ? campaign_.mission_match->script().room_state().texture_of(film.unit, film.slot) : std::string();
            if (!chosen.empty()) return chosen;
            const formats::Model* model = model_of(film.unit);
            return model ? video::film_layer(*model, film.slot) : std::string();
        };
        if (!video::DialogFilms::old())
            s.sound = std::make_unique<video::FilmSound>([this](const video::FilmSound::Use& use) {
                if (skirmish_ && skirmish_->audio()) skirmish_->audio()->with_mixer(use);
            }, "Movie");
        s.films = std::make_unique<video::UnitFilms>(load, path, s.sound.get());
        s.films->set_shape(to_screen_size, {render::kSurfaceWide, render::kSurfaceTall});
    }
    const campaign::MissionScript& script = campaign_.mission_match->script();
    const bool covered = script.planet_panel_shown() || script.story_panel_shown() != campaign::StoryPanel::Count;
    std::optional<render::Mat4> view;
    if (campaign_.story_cam && view_w && view_h) view = campaign_.story_cam->view_proj(float(view_w) / float(view_h));
    std::uint64_t drawn = 0;
    for (const auto& pose : skirmish_->pick_poses()) drawn = std::max(drawn, pose.frame);
    s.films->set_seen([this, covered, drawn, view](const campaign::UnitFilm& film) {
        const auto& poses = skirmish_->pick_poses();
        if (film.unit < 0) {
            const campaign::Portrait* p = campaign_.mission_match->script().portraits().portrait(std::int32_t(-film.unit));
            return p && p->shown(1);
        }
        if (covered || film.unit <= 0 || std::size_t(film.unit) > poses.size()) return false;
        const auto& pose = poses[std::size_t(film.unit - 1)];
        return pose.model && pose.frame == drawn && (!view || in_sight(*view, *pose.model, pose.world));
    });
    const double tick = skirmish_->mission_hooks().room_now();
    std::vector<const formats::Model*> models;
    for (const auto& pose : skirmish_->pick_poses()) models.push_back(pose.model);
    std::vector<campaign::UnitFilm> films = room.films;
    for (campaign::UnitFilm& own : s.own_films(room, models)) films.push_back(std::move(own));
    std::map<std::pair<std::int64_t, std::string>, StoryOverlay::Surface> kept;
    for (const video::UnitPicture& p : s.films->frame(films, tick)) {
        const formats::Model* model = model_of(p.unit);
        if (!model) continue;
        if (p.pixels || p.page) {
            s.films->shown(p, video::film_layer(*model, p.slot));
            shown.push_back({model, video::film_layer(*model, p.slot), -1, p.image.w, p.image.h, p.serial, p.pixels, p.page});
            continue;
        }
        const auto key = std::make_pair(p.unit, p.slot);
        StoryOverlay::Surface& to = kept[key] = std::move(s.film_surfaces[key]);
        to.take(p.image, false);
        s.films->shown(p, video::film_layer(*model, p.slot));
        shown.push_back({model, video::film_layer(*model, p.slot), -1, to.w, to.h, to.serial, to.rgba});
    }
    s.film_surfaces = std::move(kept);
    if (!campaign::native_switch("OMC_FILM_MARKS_OLD"))
        for (const video::FilmCall& call : s.films->next_calls(room.films, tick, script.awaited_markers(true), s.films_over))
            skirmish_->mission_input({MissionInputKind::FilmOver, std::uint32_t(call.unit), call.index, call.name});
    if (!campaign::native_switch("OMC_FILM_OVER_OLD") && !script.talking() && !script.awaited_markers().empty())
        if (const campaign::UnitFilm* f = s.films->next_over(room.films, tick, s.films_over))
            skirmish_->mission_input({MissionInputKind::FilmOver, std::uint32_t(f->unit), 0, f->slot});
    static const bool trace = std::getenv("OMC_FILM_TRACE") != nullptr;
    if (trace)
        for (const campaign::UnitFilm& f : room.films) {
            const formats::Model* model = model_of(f.unit);
            const std::string line = std::to_string(f.unit) + " slot '" + f.slot + "' chosen '" + room.texture_of(f.unit, f.slot) + "' model " + (model ? "yes" : "no") +
                                     " layer '" + (model ? video::film_layer(*model, f.slot) : std::string()) + "' pictures " + std::to_string(s.film_surfaces.size());
            if (line != s.traced[f.unit]) std::fprintf(stderr, "[film] tick %.1f start %.1f %s\n", tick, double(f.start_tick), line.c_str());
            s.traced[f.unit] = line;
        }
    for (const std::int32_t channel : s.channels_shown) {
        const StoryOverlay::Surface& from = s.channels[channel];
        shown.push_back({nullptr, std::string(), channel - 1, from.w, from.h, from.serial, from.rgba});
    }
}

ui::PaintImage FrontEnd::story_model_picture(const PortraitShot& shot) {
    if (!skirmish_) return {};
    if (!campaign_.story_overlay) campaign_.story_overlay = std::make_shared<StoryOverlay>();
    GamePortraits& renderer = campaign_.story_overlay->renderer;
    renderer.game = skirmish_.get();
    renderer.tick = std::int64_t(skirmish_->world().tick());
    bool failed = false;
    return renderer.picture(shot, failed);
}

video::DialogFilms& FrontEnd::portrait_films() {
    if (!campaign_.story_overlay) campaign_.story_overlay = std::make_shared<StoryOverlay>();
    StoryOverlay& s = *campaign_.story_overlay;
    if (s.portrait_films) return *s.portrait_films;
    s.portrait_sound = std::make_unique<video::FilmSound>([this](const video::FilmSound::Use& use) {
        if (skirmish_ && skirmish_->audio()) skirmish_->audio()->with_mixer(use);
    }, "Movie");
    s.portrait_films = std::make_unique<video::DialogFilms>([this](const std::string& path) { return read_film(store_, video::film_path(path)); }, s.portrait_sound.get());
    return *s.portrait_films;
}

bool FrontEnd::portrait_films_begun() {
    constexpr int kViewer = 1;
    constexpr auto kLongest = std::chrono::seconds(6);
    if (!campaign_.mission_match || video::DialogFilms::old()) return true;
    bool begun = true;
    const auto now = std::chrono::steady_clock::now();
    std::map<std::pair<std::int32_t, std::string>, std::chrono::steady_clock::time_point> asked;
    for (const campaign::Portrait* p : campaign_.mission_match->script().portraits().draw_order()) {
        if (p->source != campaign::PortraitSource::Film || !p->shown(kViewer) || p->film.path.empty() || (p->offscreen && p->channel <= 0)) continue;
        video::DialogFilms& films = portrait_films();
        const video::FilmPicture* had = films.picture(p->id);
        if (had && had->rgba) continue;
        const auto since = asked.emplace(std::make_pair(p->id, p->film.path), now).first;
        if (const auto before = campaign_.films_asked.find(since->first); before != campaign_.films_asked.end()) since->second = before->second;
        if (now - since->second > kLongest) continue;
        if (!films.image(p->id, p->film, 0.0, {0.0f, true, !p->film.loop}).ok() && films.error(p->id).empty()) begun = false;
    }
    campaign_.films_asked = std::move(asked);
    return begun;
}

void FrontEnd::portrait_told(std::int32_t portrait) {
    if (!campaign_.story_overlay) campaign_.story_overlay = std::make_shared<StoryOverlay>();
    std::map<std::int32_t, std::int64_t>& told = campaign_.story_overlay->loads_told;
    if (campaign_.story_overlay->loads_of.lock() != campaign_.mission_match) told.clear();
    campaign_.story_overlay->loads_of = campaign_.mission_match;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    const campaign::PortraitWaits& waits = script.screen_marks().scene.portrait_waits;
    const std::int64_t tick = script.runtime().vm().now();
    constexpr std::int64_t kAgain = 32;
    const auto tell = [&](std::int32_t id, std::int32_t ticket) {
        const auto [at, fresh] = told.try_emplace(ticket, tick);
        if (!fresh && tick >= at->second && tick - at->second < kAgain) return;
        at->second = tick;
        skirmish_->mission_input({MissionInputKind::PortraitLoaded, std::uint32_t(id), 0, campaign::encode_portrait_report({id, ticket, false})});
    };
    if (!portrait && !waits.watched) tell(0, 0);
    for (const campaign::PortraitWait& w : waits.open)
        if (w.portrait == portrait && portrait) tell(portrait, w.ticket);
        else if (!portrait && w.portrait == campaign::kPlanetPortrait && planet_picture_ready(script.planet_panel().contact_model, int(PlanetPicture::Contact))) tell(w.portrait, w.ticket);
}

void FrontEnd::story_overlay_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (!campaign_.mission_match || !skirmish_ || !retail_ || !view_w || !view_h) return;
    const campaign::MissionScript& ms = campaign_.mission_match->script();
    if (!campaign::native_switch("OMC_PORTRAIT_LOAD_WAIT_OLD")) portrait_told(0);
    std::vector<LabelBox>& labels = skirmish_->mission_hooks().labels;
    labels.clear();
    if (skirmish_->story_view() && !ms.presentation().cinematic && ms.presentation().fade(double(ms.runtime().vm().now())) < 1.0 && !campaign::native_switch("OMC_STORY_CREDITS_OLD") &&
        ms.ui_frame_shown(1, "c_syncFrameTypeCashPanel", 1)) {
        const RetailGlue::SkinScope skin(*retail_, "Terr");
        credits_paint(*retail_, ms.conversation_value("Credits"), out, view_w, view_h);
    }
    const bool tags = !ms.text_tags().tags().empty() && !skirmish_->hud_ui().menu.help_open && !skirmish_->pause_menu_open();
    const bool portraits = !ms.portraits().portraits().empty();
    if (campaign_.story_overlay) campaign_.story_overlay->channels_shown.clear();
    if (!portraits && campaign_.story_overlay && campaign_.story_overlay->portrait_films) campaign_.story_overlay->portrait_films->end_frame();
    if (!tags && !portraits) return;
    const std::size_t bytes = std::size_t(view_w) * view_h * 4;
    if (out.size() != bytes) out.assign(bytes, 0);
    const double tick = double(ms.runtime().vm().now());
    if (tags && campaign_.story_cam) {
        TextTagHost host;
        host.page.image = [this](const std::string& ref) { return retail_->image(ref); };
        host.page.font = [this](const std::string& name) -> const render::OverlayFont* {
            ui::FontStyle face;
            face.font = name;
            return retail_->font(face);
        };
        host.page.styles = retail_->styles();
        host.page.text_style = "StandardExtendedTemplate";
        const render::Mat4 view = campaign_.story_cam->view_proj(float(view_w) / float(view_h));
        host.to_screen = [view, view_w, view_h](double x, double y, double z, float& px, float& py) {
            return render::project(view, float(x), float(y), float(z), view_w, view_h, px, py);
        };
        host.unit = [this](std::uint32_t unit, const std::string& attach, double& x, double& y, double& z) {
            const auto& poses = skirmish_->pick_poses();
            if (unit >= poses.size() || !poses[unit].model) return false;
            const formats::Model& model = *poses[unit].model;
            for (const formats::M3Attachment& a : model.attachments) {
                if (attach.empty() || a.name != attach) continue;
                const std::vector<render::Mat4> bones = render::pose_world(model, poses[unit].seq >= 0 ? std::uint32_t(poses[unit].seq) : 0u, poses[unit].time_ms);
                if (a.bone >= bones.size()) break;
                const render::Mat4 at = poses[unit].world * bones[a.bone];
                x = at.m[12];
                y = at.m[13];
                z = at.m[14];
                return true;
            }
            x = poses[unit].world.m[12];
            y = poses[unit].world.m[13];
            z = poses[unit].world.m[14] + (attach.empty() ? 0.0 : double(poses[unit].model->bounds_max[2]));
            return true;
        };
        draw_text_tags(ms.text_tags(), host, 1, tick, out, view_w, view_h, &ms.hub_view().tag_looks, &labels);
    }
    if (!portraits) return;
    if (!campaign_.story_overlay) campaign_.story_overlay = std::make_shared<StoryOverlay>();
    StoryOverlay& s = *campaign_.story_overlay;
    s.renderer.game = skirmish_.get();
    s.renderer.tick = std::int64_t(skirmish_->world().tick());
    if (!s.portraits) {
        PortraitsHost host;
        host.image = [this](const std::string& ref) { return retail_ ? retail_->image(ref) : ui::PaintImage{}; };
        host.renderer = &s.renderer;
        host.seconds_per_tick = 1.0 / double(sim::World::kTicksPerSecond);
        host.surface = [&s](std::int32_t channel, const ui::PaintImage& picture) {
            s.channels[channel].take(picture, true);
            if (std::find(s.channels_shown.begin(), s.channels_shown.end(), channel) == s.channels_shown.end()) s.channels_shown.push_back(channel);
        };
        portrait_films();
        host.over = [this](std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h) { if (skirmish_) skirmish_->presentation_draw(w, h, rgba, false, true); };
        host.awaited = [this](std::int32_t portrait) {
            const auto& open = campaign_.mission_match->script().screen_marks().scene.portrait_waits.open;
            return std::any_of(open.begin(), open.end(), [&](const campaign::PortraitWait& w) { return w.portrait == portrait; });
        };
        host.loaded = [this](std::int32_t portrait) { portrait_told(portrait); };
        host.film = [this, &s](std::int32_t portrait, const campaign::DialogFilm& film, double seconds, float gain) {
            const double speed = campaign_.mission_match ? campaign_.mission_match->script().runtime().speed_multiplier() : 1.0;
            return s.portrait_films->image(portrait, film, speed > 0.0 ? seconds / speed : seconds, {gain, true, !film.loop});
        };
        host.film_failed = [&s](std::int32_t portrait) { return !s.portrait_films->error(portrait).empty(); };
        s.portraits = std::make_unique<PortraitsView>(1, std::move(host));
    }
    s.portraits->draw(ms.portraits(), tick, out, view_w, view_h);
    s.portrait_films->end_frame();
}

}
