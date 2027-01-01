#include "omc/campaign/dialog_films.hpp"

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <iterator>
#include <utility>

namespace omc::video {

bool DialogFilms::old() {
    const char* e = std::getenv("OMC_SCREEN_FILMS_OLD");
    return e && *e && *e != '0';
}

DialogFilms::~DialogFilms() {
    if (!sound_) return;
    for (const auto& [item, e] : films_) sound_->stop(item);
}

std::vector<std::uint8_t> DialogFilms::read(const std::string& path) {
    {
        const std::lock_guard<std::mutex> hold(lock_);
        if (const auto it = read_.find(path); it != read_.end()) {
            std::vector<std::uint8_t> bytes = std::move(it->second);
            read_.erase(it);
            return bytes;
        }
    }
    return load_ ? load_(path) : std::vector<std::uint8_t>{};
}

DialogFilms::Entry& DialogFilms::entry(std::int32_t item) {
    Entry& e = films_[item];
    if (!e.feed) {
        e.feed = std::make_unique<FilmFeed>([this](const std::string& path) { return read(path); }, std::string(), shape_);
        e.feed->set_screen(screen_);
    }
    return e;
}

ui::PaintImage DialogFilms::image(std::int32_t item, const campaign::DialogFilm& film, double seconds, const FilmLook& look) {
    if (old()) return image_now(item, film, seconds, look.gain);
    Entry& e = entry(item);
    e.used = true;
    if (e.path != film.path) {
        if (sound_) sound_->stop(item);
        e.path = film.path;
    }
    using Need = FilmFeed::Need;
    const bool heard = sound_ && look.gain > 0.0f;
    e.feed->ask(film.path, look.seen ? Need::Pictures : heard ? Need::Sound : look.timed ? Need::Length : Need::Nothing, film.loop, seconds);
    e.feed->at(seconds);
    e.player = e.feed->player();
    if (sound_ && !heard) sound_->stop(item);
    else if (sound_ && e.player) sound_->update(item, *e.player, seconds, film.playing, film.loop && !look.timed, look.gain);
    if (e.feed->failed() && e.feed->length() <= 0.0) e.feed->drop();
    return e.feed->picture().image();
}

void DialogFilms::keep_picture(std::int32_t from, std::int32_t to) {
    const FilmPicture* last = picture(from);
    if (last && (last->rgba || last->page) && from != to) entry(to).feed->show(*last);
}

const FilmPicture* DialogFilms::picture(std::int32_t item) const {
    const auto it = films_.find(item);
    return it == films_.end() || !it->second.feed ? nullptr : &it->second.feed->picture();
}

bool DialogFilms::known(std::int32_t item) const {
    const auto it = films_.find(item);
    return it != films_.end() && (!it->second.feed || it->second.feed->known());
}

double DialogFilms::seconds_of(std::int32_t item) const {
    const auto it = films_.find(item);
    if (it == films_.end()) return 0.0;
    return it->second.feed ? it->second.feed->length() : it->second.player->info().seconds();
}

std::vector<FilmMark> DialogFilms::marks(std::int32_t item) const {
    const auto it = films_.find(item);
    if (it == films_.end()) return {};
    return it->second.feed ? it->second.feed->marks() : it->second.player ? it->second.player->info().marks : std::vector<FilmMark>{};
}

double DialogFilms::length(const std::string& path) {
    if (const auto it = lengths_.find(path); it != lengths_.end()) return it->second;
    try {
        std::vector<std::uint8_t> bytes = read(path);
        FilmLimits limits;
        limits.play = false;
        FilmPlayer film;
        if (bytes.empty() || !film.open(bytes, limits)) return 0.0;
        const std::lock_guard<std::mutex> hold(lock_);
        read_[path] = std::move(bytes);
        return lengths_[path] = film.info().seconds();
    } catch (const std::exception&) {
        return 0.0;
    }
}

std::size_t DialogFilms::workers() const {
    std::size_t n = 0;
    for (const auto& [item, e] : films_) n += e.feed && !e.feed->idle();
    for (const auto& feed : leaving_) n += !feed->idle();
    return n;
}

FilmFeed::Counts DialogFilms::counts() const {
    FilmFeed::Counts all;
    for (const auto& [item, e] : films_) {
        if (!e.feed) continue;
        const FilmFeed::Counts one = e.feed->counts();
        all.loads += one.loads;
        all.decoded += one.decoded;
        all.widened += one.widened;
        all.shown += one.shown;
        all.held += one.held;
        all.open = all.open || one.open;
    }
    return all;
}

ui::PaintImage DialogFilms::image_now(std::int32_t item, const campaign::DialogFilm& film, double seconds, float gain) {
    Entry& e = films_[item];
    e.used = true;
    if (!e.player || e.path != film.path) {
        if (sound_) sound_->stop(item);
        e = Entry{};
        e.used = true;
        e.path = film.path;
        e.player = std::make_shared<FilmPlayer>();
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
            if (it->second.feed) {
                it->second.feed->close();
                leaving_.push_back(std::move(it->second.feed));
            }
            it = films_.erase(it);
            continue;
        }
        it->second.used = false;
        ++it;
    }
    leaving_.erase(std::remove_if(leaving_.begin(), leaving_.end(), [](const auto& feed) { return feed->idle(); }), leaving_.end());
    {
        const std::lock_guard<std::mutex> hold(lock_);
        for (auto it = read_.begin(); it != read_.end();) {
            const bool waited = std::any_of(films_.begin(), films_.end(), [&](const auto& f) { return f.second.path == it->first; });
            it = waited ? std::next(it) : read_.erase(it);
        }
    }
    if (sound_) sound_->tidy();
}

FilmPlayer* DialogFilms::player(std::int32_t item) {
    const auto it = films_.find(item);
    return it == films_.end() || !it->second.player || !it->second.player->is_open() ? nullptr : it->second.player.get();
}

std::string DialogFilms::error(std::int32_t item) const {
    const auto it = films_.find(item);
    if (it == films_.end()) return {};
    return it->second.feed ? it->second.feed->error() : it->second.error;
}

}
