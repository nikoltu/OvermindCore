#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <map>
#include <memory>

#include "omc/app/front_end.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/portraits_view.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/text_tag_view.hpp"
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
        MissionCaption speaker;
        speaker.model = shot.model;
        speaker.animation = shot.animation;
        speaker.start_tick = tick - std::int64_t(shot.animation_seconds * sim::World::kTicksPerSecond);
        MissionPortraitImage image = game->mission_portrait_image(speaker, int(shot.w), int(shot.h));
        Held& held = images_[shot.portrait];
        if (image.ok()) held = {std::move(image.rgba), shot.w, shot.h};
        if (held.rgba.empty()) return {};
        return {held.w, held.h, &held.rgba};
    }

private:
    struct Held {
        std::vector<std::uint8_t> rgba;
        std::uint32_t w = 0, h = 0;
    };
    std::map<std::int32_t, Held> images_;
};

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
    std::unique_ptr<video::UnitFilms> films;
    std::map<std::pair<std::int64_t, std::string>, Surface> film_surfaces;
    std::map<std::int32_t, Surface> channels;
    std::vector<std::int32_t> channels_shown;
    std::map<std::int64_t, std::string> traced;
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

void FrontEnd::story_screens(bool stays) {
    std::vector<render::SurfacePicture>& shown = render::scene_surface_pictures();
    shown.clear();
    if (!stays || !campaign_.mission_match || !skirmish_ || campaign::native_switch("OMC_SURFACE_FILMS_OLD")) return;
    const campaign::RoomState& room = campaign_.mission_match->script().room_state();
    if (!campaign_.story_overlay) campaign_.story_overlay = std::make_shared<StoryOverlay>();
    StoryOverlay& s = *campaign_.story_overlay;
    const auto model_of = [this](std::int64_t unit) -> const formats::Model* {
        const auto& poses = skirmish_->pick_poses();
        return unit > 0 && std::size_t(unit) <= poses.size() ? poses[std::size_t(unit - 1)].model : nullptr;
    };
    if (!s.films) {
        const auto load = [this](const std::string& path) {
            for (const char* root : {"campaigns/liberty.sc2campaign/base.sc2assets/", "mods/liberty.sc2mod/base.sc2assets/", "mods/core.sc2mod/base.sc2assets/",
                                     "campaigns/liberty.sc2campaign/enus.sc2assets/", "mods/liberty.sc2mod/enus.sc2assets/", "campaigns/swarm.sc2campaign/base.sc2assets/", "campaigns/void.sc2campaign/base.sc2assets/"}) {
                try {
                    return store_.read_by_name(root + path);
                } catch (const std::exception&) {
                }
            }
            return std::vector<std::uint8_t>{};
        };
        const auto path = [this, model_of](const campaign::UnitFilm& film) {
            const std::string chosen = campaign_.mission_match ? campaign_.mission_match->script().room_state().texture_of(film.unit, film.slot) : std::string();
            if (!chosen.empty()) return chosen;
            const formats::Model* model = model_of(film.unit);
            return model ? video::film_layer(*model, film.slot) : std::string();
        };
        s.films = std::make_unique<video::UnitFilms>(load, path);
    }
    const double tick = skirmish_->mission_hooks().room_now();
    std::vector<const formats::Model*> models;
    for (const auto& pose : skirmish_->pick_poses()) models.push_back(pose.model);
    std::vector<campaign::UnitFilm> films = room.films;
    for (campaign::UnitFilm& own : s.own_films(room, models)) films.push_back(std::move(own));
    std::map<std::pair<std::int64_t, std::string>, StoryOverlay::Surface> kept;
    for (const video::UnitPicture& p : s.films->frame(films, tick)) {
        const formats::Model* model = model_of(p.unit);
        if (!model) continue;
        const auto key = std::make_pair(p.unit, p.slot);
        StoryOverlay::Surface& to = kept[key] = std::move(s.film_surfaces[key]);
        to.take(p.image, false);
        s.films->shown(p, video::film_layer(*model, p.slot));
        shown.push_back({model, video::film_layer(*model, p.slot), -1, to.w, to.h, to.serial, to.rgba});
    }
    s.film_surfaces = std::move(kept);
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

void FrontEnd::story_overlay_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (!campaign_.mission_match || !skirmish_ || !retail_ || !view_w || !view_h) return;
    const campaign::MissionScript& ms = campaign_.mission_match->script();
    const bool tags = !ms.text_tags().tags().empty() && !skirmish_->hud_ui().menu.help_open && !skirmish_->pause_menu_open();
    const bool portraits = !ms.portraits().portraits().empty();
    if (campaign_.story_overlay) campaign_.story_overlay->channels_shown.clear();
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
        draw_text_tags(ms.text_tags(), host, 1, tick, out, view_w, view_h, &ms.hub_view().tag_looks);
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
        s.portraits = std::make_unique<PortraitsView>(1, std::move(host));
    }
    s.portraits->draw(ms.portraits(), tick, out, view_w, view_h);
}

}
