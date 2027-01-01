#include "omc/app/window_film.hpp"

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <utility>

#include "omc/campaign/unit_films.hpp"
#include "omc/casc/storage.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/ui/paint_probe.hpp"

namespace omc::app {

namespace {

constexpr double kMostStepMs = 100.0;
constexpr std::int32_t kSoundItem = 1;
constexpr std::size_t kMostKept = std::size_t(32) << 20;

struct KeptFilms {
    std::mutex gate;
    std::map<std::string, std::shared_ptr<const std::vector<std::uint8_t>>> files;
};

KeptFilms& kept_films() {
    static KeptFilms films;
    return films;
}

std::shared_ptr<const std::vector<std::uint8_t>> kept_film(const std::string& file) {
    KeptFilms& films = kept_films();
    const std::lock_guard<std::mutex> lock(films.gate);
    const auto at = films.files.find(file);
    return at == films.files.end() ? nullptr : at->second;
}

}

std::vector<std::uint8_t> read_film(const casc::Storage& store, const std::string& path) {
    for (const char* root : {"campaigns/liberty.sc2campaign/base.sc2assets/", "mods/liberty.sc2mod/base.sc2assets/", "mods/core.sc2mod/base.sc2assets/",
                             "campaigns/liberty.sc2campaign/enus.sc2assets/", "mods/liberty.sc2mod/enus.sc2assets/", "campaigns/swarm.sc2campaign/base.sc2assets/", "campaigns/void.sc2campaign/base.sc2assets/"}) {
        try {
            return store.read_by_name(root + path);
        } catch (const std::exception&) {
        }
    }
    return {};
}

bool WindowFilm::ahead_old() {
    static const bool off = std::getenv("OMC_WINDOW_FILMS_AHEAD_OLD") != nullptr;
    return off || old();
}

bool WindowFilm::kept(const std::string& path) { return kept_film(video::film_path(path)) != nullptr; }

void WindowFilm::keep(const std::string& path, std::vector<std::uint8_t> bytes) {
    if (bytes.size() > kMostKept) bytes.clear();
    auto file = std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes));
    KeptFilms& films = kept_films();
    const std::lock_guard<std::mutex> lock(films.gate);
    films.files[video::film_path(path)] = std::move(file);
}

void WindowFilm::keep_only(const std::vector<std::string>& paths) {
    std::set<std::string> wanted;
    for (const std::string& path : paths) wanted.insert(video::film_path(path));
    KeptFilms& films = kept_films();
    const std::lock_guard<std::mutex> lock(films.gate);
    for (auto it = films.files.begin(); it != films.files.end();) it = wanted.count(it->first) ? std::next(it) : films.files.erase(it);
}

bool WindowFilm::old() {
    const char* e = std::getenv("OMC_WINDOW_FILMS_OLD");
    return e && *e && *e != '0';
}

ui::PaintImage WindowFilm::play(std::unique_ptr<WindowFilm>& film, const casc::Storage& store, const video::FilmSound::Access& sound, std::int32_t entry,
                                const std::string& path, double clock_ms) {
    if (old() || (!film && path.empty())) return {};
    if (!film) {
        film = std::make_unique<WindowFilm>([&store](const std::string& name) {
            const auto had = kept_film(name);
            return had && !had->empty() ? *had : read_film(store, name);
        });
        film->set_sound(sound);
    }
    film->choose(entry, path);
    return film->frame(clock_ms);
}

ui::Rect WindowFilm::fitted(const ui::Rect& box, float wide, float tall) {
    if (wide <= 0.0f || tall <= 0.0f || box.w <= 0.0f || box.h <= 0.0f) return box;
    const float k = std::min(box.w / wide, box.h / tall), w = wide * k, h = tall * k;
    return {box.x + (box.w - w) * 0.5f, box.y + (box.h - h) * 0.5f, w, h};
}

void WindowFilm::note(const ui::Rect& box, std::uint64_t serial) {
    ui::PaintProbe& probe = ui::paint_probe();
    if (!probe.on) return;
    ui::PaintHash id;
    id.add(serial);
    probe.note(int(box.x), int(box.y), int(box.x + box.w) + 1, int(box.y + box.h) + 1, id.h);
}

WindowFilm::WindowFilm(Load load)
    : load_(std::move(load)), feed_([this](const std::string& path) { return load_ ? load_(video::film_path(path)) : std::vector<std::uint8_t>{}; }, "windowfilm") {}

void WindowFilm::set_sound(video::FilmSound::Access access) {
    sound_ = access ? std::make_unique<video::FilmSound>(std::move(access)) : nullptr;
}

void WindowFilm::choose(std::int32_t entry, const std::string& path) {
    if (entry == entry_ && path == path_) return;
    if (sound_) sound_->stop(kSoundItem);
    entry_ = entry;
    path_ = path;
    seconds_ = 0.0;
    if (path.empty()) feed_.close();
    else feed_.ask(path, video::FilmFeed::Need::Pictures, true, 0.0);
}

ui::PaintImage WindowFilm::frame(double clock_ms) {
    const double step = last_ms_ < 0.0 ? 0.0 : std::clamp(clock_ms - last_ms_, 0.0, kMostStepMs);
    last_ms_ = clock_ms;
    if (feed_.failed()) feed_.drop();
    if (feed_.started()) seconds_ += step / 1000.0;
    const bool taken = feed_.at(seconds_);
    if (taken) ++serial_;
    const std::shared_ptr<video::FilmPlayer> playing = feed_.started() ? feed_.player() : nullptr;
    if (sound_ && playing) sound_->update(kSoundItem, *playing, seconds_, true, true);
    if (sound_) sound_->tidy();
    render::frame_prof_count("film.shown", taken ? 1.0 : 0.0);
    return feed_.picture().image();
}

}
