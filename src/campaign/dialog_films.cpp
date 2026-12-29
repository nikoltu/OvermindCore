#include "omc/campaign/dialog_films.hpp"

#include <exception>

namespace omc::video {

DialogFilms::~DialogFilms() {
    if (!sound_) return;
    for (const auto& [item, e] : films_) sound_->stop(item);
}

ui::PaintImage DialogFilms::image(std::int32_t item, const campaign::DialogFilm& film, double seconds, float gain) {
    Entry& e = films_[item];
    e.used = true;
    if (!e.player || e.path != film.path) {
        if (sound_) sound_->stop(item);
        e = Entry{};
        e.used = true;
        e.path = film.path;
        e.player = std::make_unique<FilmPlayer>();
        try {
            const std::vector<std::uint8_t> file = load_ ? load_(film.path) : std::vector<std::uint8_t>{};
            if (!file.empty()) e.player->open(file);
            e.error = file.empty() ? "the file was not found" : e.player->error();
        } catch (const std::exception& x) {
            e.error = x.what();
            e.player->close();
        }
    }
    if (!e.player->is_open()) return {};
    e.player->set_loop(film.loop);
    if (seconds < e.seconds) {
        e.player->restart();
        e.serial = 0;
    }
    e.seconds = seconds;
    if (sound_) sound_->update(item, *e.player, seconds, film.playing, film.loop, gain);
    const FilmFramePtr frame = e.player->frame_at(seconds);
    if (frame && frame->serial != e.serial) {
        frame->to_rgba(e.rgba);
        e.serial = frame->serial;
    }
    if (e.rgba.empty()) return {};
    return {e.player->info().width, e.player->info().height, &e.rgba};
}

void DialogFilms::end_frame() {
    for (auto it = films_.begin(); it != films_.end();) {
        if (!it->second.used) {
            if (sound_) sound_->stop(it->first);
            it = films_.erase(it);
            continue;
        }
        it->second.used = false;
        ++it;
    }
    if (sound_) sound_->tidy();
}

FilmPlayer* DialogFilms::player(std::int32_t item) {
    const auto it = films_.find(item);
    return it == films_.end() || !it->second.player->is_open() ? nullptr : it->second.player.get();
}

std::string DialogFilms::error(std::int32_t item) const {
    const auto it = films_.find(item);
    return it == films_.end() ? std::string() : it->second.error;
}

}
