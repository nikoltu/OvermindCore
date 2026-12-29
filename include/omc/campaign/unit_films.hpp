#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "omc/campaign/dialog_films.hpp"
#include "omc/campaign/room_state.hpp"
#include "omc/formats/m3.hpp"

namespace omc::video {

std::string film_layer(const formats::Model& model, const std::string& slot);
std::string film_path(const std::string& path);

struct UnitPicture {
    std::int64_t unit = 0;
    std::string slot;
    std::int32_t component = 0;
    ui::PaintImage image;
};

class UnitFilms {
  public:
    using Path = std::function<std::string(const campaign::UnitFilm& film)>;
    UnitFilms(DialogFilms::Load load, Path path, FilmSound* sound = nullptr) : films_(std::move(load), sound), path_(std::move(path)) {}

    std::vector<UnitPicture> frame(const std::vector<campaign::UnitFilm>& films, double tick);
    std::vector<UnitPicture> frame(const campaign::RoomState& room, double tick) { return frame(room.films, tick); }
    void shown(const UnitPicture& picture, const std::string& layer);
    std::size_t open_films() const { return films_.open_films(); }

  private:
    DialogFilms films_;
    Path path_;
    std::map<std::pair<std::int64_t, std::string>, std::int32_t> items_;
    std::int32_t next_ = 1;
    void trace_open(const campaign::UnitFilm& film, const std::string& path, std::int32_t item);
    std::map<std::pair<std::int64_t, std::string>, std::string> told_open_, told_layer_;
};

}
