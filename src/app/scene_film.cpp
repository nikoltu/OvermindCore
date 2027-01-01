#include "omc/app/scene_film.hpp"

#include <algorithm>
#include <cmath>

#include "omc/app/overlay_draw.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::app {

ui::PaintImage SceneFilm::picture(const std::string& path, double seconds, bool heard) {
    campaign::DialogFilm film;
    film.path = path;
    film.playing = playing;
    return films_.image(item_, film, seconds, heard ? 1.0f : 0.0f);
}

void SceneFilm::begin(const std::string& path) {
    if (!campaign::native_switch("OMC_FILM_START_OLD")) {
        const std::int32_t before = item_++;
        if (covers_) films_.keep_picture(before, item_);
    }
    path_ = path;
    start_ = -1;
    waits_ = true;
}

double SceneFilm::length(const std::string& path) {
    const bool old = campaign::native_switch("OMC_FILM_START_OLD");
    begin(path);
    if (!video::DialogFilms::old()) {
        const double seconds = films_.length(path);
        picture(path, 0.0, old);
        return seconds;
    }
    picture(path, 0.0, old);
    const video::FilmPlayer* player = films_.player(item_);
    return player ? player->info().seconds() : 0.0;
}

void SceneFilm::rest() {
    films_.end_frame();
    covers_ = false;
}

bool SceneFilm::paint(const campaign::MissionScript& script, double tick, std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h) {
    const campaign::MissionScript::Ending& ending = script.ending();
    const bool held = script.ending_film_held();
    if (!held && !script.ending_film_shown()) {
        rest();
        return false;
    }
    if (path_ != ending.film || (start_ != ending.film_start && !waits_)) begin(ending.film);
    start_ = ending.film_start;
    waits_ = false;
    const bool seen = covers_;
    const double whole = double(std::max<std::int64_t>(1, ending.film_end - ending.film_start));
    const double part = std::clamp((tick - double(ending.film_start)) / whole, 0.0, 1.0);
    const video::FilmPlayer* player = films_.player(item_);
    const double length = !video::DialogFilms::old() ? films_.length(ending.film) : player ? player->info().seconds() : 0.0;
    if (!held || !seen) seconds_ = part * length;
    const ui::PaintImage image = picture(ending.film, seconds_, !held);
    films_.end_frame();
    if (!image.ok() && !campaign::native_switch("OMC_FILM_START_OLD")) return false;
    const std::size_t bytes = std::size_t(view_w) * view_h * 4;
    if (out.size() != bytes) out.assign(bytes, 0);
    draw::fill_a(out, view_w, view_h, 0, 0, int(view_w), int(view_h), 0, 0, 0, 255);
    covers_ = true;
    if (!image.ok()) return true;
    const float k = std::min(float(view_w) / float(image.w), float(view_h) / float(image.h));
    const int wide = int(std::lround(float(image.w) * k)), tall = int(std::lround(float(image.h) * k));
    const int x = (int(view_w) - wide) / 2, y = (int(view_h) - tall) / 2;
    ui::PaintTarget target;
    target.rgba = &out;
    target.w = view_w;
    target.h = view_h;
    ui::blit_frame(target, x, y, x + wide, y + tall, image, ui::SliceKind::Stretch, false, k, 255, 255, 255, 1.0f, false);
    return true;
}

}
