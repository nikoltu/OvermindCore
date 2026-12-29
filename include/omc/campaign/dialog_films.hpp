#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "omc/campaign/dialog_system.hpp"
#include "omc/ui/layout_paint.hpp"
#include "omc/video/film.hpp"
#include "omc/video/film_sound.hpp"

namespace omc::video {

class DialogFilms {
public:
    using Load = std::function<std::vector<std::uint8_t>(const std::string& path)>;
    explicit DialogFilms(Load load, FilmSound* sound = nullptr) : load_(std::move(load)), sound_(sound) {}
    ~DialogFilms();
    DialogFilms(const DialogFilms&) = delete;
    DialogFilms& operator=(const DialogFilms&) = delete;

    ui::PaintImage image(std::int32_t item, const campaign::DialogFilm& film, double seconds, float gain = 1.0f);
    void end_frame();
    FilmPlayer* player(std::int32_t item);
    std::string error(std::int32_t item) const;
    std::size_t open_films() const { return films_.size(); }

private:
    struct Entry {
        std::string path, error;
        std::unique_ptr<FilmPlayer> player;
        std::vector<std::uint8_t> rgba;
        std::uint64_t serial = 0;
        double seconds = 0.0;
        bool used = false;
    };
    Load load_;
    FilmSound* sound_ = nullptr;
    std::map<std::int32_t, Entry> films_;
};

}
