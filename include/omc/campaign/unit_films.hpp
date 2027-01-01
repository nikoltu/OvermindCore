#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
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
    std::uint64_t serial = 0;
    std::shared_ptr<const std::vector<std::uint8_t>> pixels;
    std::shared_ptr<core::UploadPage> page = nullptr;
};

struct FilmCall {
    std::int64_t unit = 0;
    std::int32_t index = 0;
    std::string name;
};

class UnitFilms {
  public:
    using Path = std::function<std::string(const campaign::UnitFilm& film)>;
    using Seen = std::function<bool(const campaign::UnitFilm& film)>;
    using Told = std::set<std::tuple<std::int64_t, std::int64_t, std::string>>;
    UnitFilms(DialogFilms::Load load, Path path, FilmSound* sound = nullptr) : films_(std::move(load), sound), path_(std::move(path)) {}

    std::vector<UnitPicture> frame(const std::vector<campaign::UnitFilm>& films, double tick);
    std::vector<UnitPicture> frame(const campaign::RoomState& room, double tick) { return frame(room.films, tick); }
    void shown(const UnitPicture& picture, const std::string& layer);
    void set_seen(Seen seen) { seen_ = std::move(seen); }
    void set_shape(FilmFeed::Shape shape, const FilmFeed::Screen& screen = {}) { films_.set_shape(std::move(shape), screen); }
    const campaign::UnitFilm* next_over(const std::vector<campaign::UnitFilm>& films, double tick, Told& told);
    std::vector<FilmCall> next_calls(const std::vector<campaign::UnitFilm>& films, double tick, const std::vector<std::string>& names, Told& told);
    double seconds_of(const campaign::UnitFilm& film);
    bool over(const campaign::UnitFilm& film, double tick);
    std::size_t open_films() const { return films_.open_films(); }
    std::size_t workers() const { return films_.workers(); }
    FilmFeed::Counts counts() const { return films_.counts(); }

  private:
    using Key = std::pair<std::int64_t, std::string>;
    using Run = std::pair<std::string, std::int64_t>;
    std::vector<UnitPicture> frame_now(const std::vector<campaign::UnitFilm>& films, double tick);
    void forget(std::map<Key, std::int32_t> kept);

    DialogFilms films_;
    Path path_;
    Seen seen_;
    std::map<Key, std::int32_t> items_;
    std::map<std::int32_t, Run> runs_;
    std::int32_t next_ = 1;
    void trace_open(const campaign::UnitFilm& film, const std::string& path, std::int32_t item);
    std::map<std::pair<std::int64_t, std::string>, std::string> told_open_, told_layer_;
};

}
