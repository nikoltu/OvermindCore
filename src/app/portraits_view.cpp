#include "omc/app/portraits_view.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/sim/world.hpp"

namespace omc::app {

using namespace campaign;
using ui::Rect;

namespace {

constexpr float kCanvasHeight = 1200.0f;
constexpr double kAgain = 32.0;
const char* const kPicture = "portrait:";

}

Rect PortraitsView::rect(std::int32_t portrait) const {
    const auto it = rects_.find(portrait);
    return it == rects_.end() ? Rect{} : it->second;
}

void PortraitsView::draw(const Portraits& portraits, double tick, std::vector<std::uint8_t>& rgba, std::uint32_t view_w, std::uint32_t view_h) {
    if (!view_h || rgba.size() < std::size_t(view_w) * view_h * 4) return;
    const float scale = float(view_h) / kCanvasHeight;
    const double seconds = host_.seconds_per_tick > 0.0 ? host_.seconds_per_tick : 1.0 / double(sim::World::kTicksPerSecond);
    const std::int64_t whole = std::int64_t(std::floor(tick));
    const Rect canvas{0.0f, 0.0f, float(view_w) / scale, kCanvasHeight};
    std::map<std::int32_t, ui::PaintImage> pictures;
    rects_.clear();
    UiPage page;
    bool any = false;
    for (const Portrait* one : portraits.draw_order()) {
        const Portrait& p = *one;
        const bool shown = p.shown(player_);
        if (!shown && p.load != PortraitLoad::Waiting) continue;
        if (p.offscreen && p.channel <= 0 && p.load != PortraitLoad::Waiting) continue;
        const Rect r = p.offscreen ? Rect{0.0f, 0.0f, float(std::min(p.size.w, 1024)) / scale, float(std::min(p.size.h, 1024)) / scale} : p.full_screen ? canvas : place_rect(canvas, p.place.anchor, p.place.anchor, float(p.place.x), float(p.place.y), float(p.size.w), float(p.size.h));
        ui::PaintImage picture;
        bool failed = false;
        if (p.source == PortraitSource::Film) {
            DialogFilm film = p.film;
            film.playing = film.playing && shown;
            const double at = double(p.film.position(whole)) + (p.film.playing ? tick - double(whole) : 0.0);
            if (host_.film) picture = host_.film(p.id, film, at * seconds, p.muted || !shown ? 0.0f : 1.0f);
            failed = !picture.ok() && host_.film_failed && host_.film_failed(p.id);
        } else if (host_.renderer) {
            PortraitShot shot;
            shot.portrait = p.id;
            shot.load_serial = p.load_serial;
            shot.model = p.model;
            shot.camera = p.camera;
            shot.animation = p.animation;
            shot.animation_loops = p.animation_loops;
            shot.talking = p.talking;
            shot.shown = shown;
            shot.animation_seconds = std::max(0.0, tick - double(p.animation_start)) * seconds;
            shot.w = std::uint32_t(std::max(1L, std::lround(r.w * scale)));
            shot.h = std::uint32_t(std::max(1L, std::lround(r.h * scale)));
            picture = host_.renderer->picture(shot, failed);
        }
        const Sent sent = reported_[p.id];
        if (p.load == PortraitLoad::Waiting && (picture.ok() || failed) && (sent.serial != p.load_serial || std::fabs(tick - sent.tick) > kAgain)) {
            reported_[p.id] = {p.load_serial, tick};
            if (host_.send) host_.send({p.id, p.load_serial, failed});
        }
        if (p.offscreen) {
            if (shown && p.channel > 0 && picture.ok() && host_.surface) host_.surface(p.channel, picture);
            continue;
        }
        if (!shown || r.w <= 0.0f || r.h <= 0.0f) continue;
        rects_[p.id] = {r.x * scale, r.y * scale, r.w * scale, r.h * scale};
        const float alpha = 1.0f - float(p.transparency) / 100.0f;
        if (alpha <= 0.0f) continue;
        any = true;
        if (p.background_shown && !p.background.ref.empty()) page.image(r, p.background, alpha, p.background_color, false);
        else if (p.background_shown && p.background_color.set) page.fill(r, p.background_color.r, p.background_color.g, p.background_color.b, alpha);
        if (picture.ok()) {
            pictures[p.id] = picture;
            page.image(r, {kPicture + std::to_string(p.id), DialogImageShape::Stretch, false}, alpha, p.tint, false);
        } else if (!p.waiting.ref.empty()) {
            page.image(r, p.waiting, alpha, {}, false);
        }
        if (p.border_shown && !p.border.ref.empty()) page.image(r, p.border, alpha, {}, false);
    }
    for (auto it = reported_.begin(); it != reported_.end();) it = portraits.portrait(it->first) ? std::next(it) : reported_.erase(it);
    if (!any) return;
    UiPageHost host;
    host.image = [&](const std::string& ref) {
        if (ref.rfind(kPicture, 0) == 0) return pictures[std::int32_t(std::atoi(ref.c_str() + 9))];
        return host_.image ? host_.image(ref) : ui::PaintImage{};
    };
    page.paint(host, scale, rgba, view_w, view_h);
}

}
