#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "omc/campaign/dialog_system.hpp"
#include "omc/ui/layout_paint.hpp"
#include "omc/video/film_feed.hpp"
#include "omc/video/film_sound.hpp"

namespace omc::video {

struct FilmLook {
    FilmLook(float heard = 1.0f, bool in_sight = true, bool ends = false) : gain(heard), seen(in_sight), timed(ends) {}
    float gain;
    bool seen;
    bool timed;
};

class DialogFilms {
public:
    using Load = std::function<std::vector<std::uint8_t>(const std::string& path)>;
    static bool old();
    explicit DialogFilms(Load load, FilmSound* sound = nullptr) : load_(std::move(load)), sound_(sound) {}
    ~DialogFilms();
    DialogFilms(const DialogFilms&) = delete;
    DialogFilms& operator=(const DialogFilms&) = delete;

    ui::PaintImage image(std::int32_t item, const campaign::DialogFilm& film, double seconds, const FilmLook& look = {});
    void end_frame();
    void set_shape(FilmFeed::Shape shape, const FilmFeed::Screen& screen = {}) {
        shape_ = std::move(shape);
        screen_ = screen;
    }
    void keep_picture(std::int32_t from, std::int32_t to);
    FilmPlayer* player(std::int32_t item);
    const FilmPicture* picture(std::int32_t item) const;
    bool known(std::int32_t item) const;
    double seconds_of(std::int32_t item) const;
    std::vector<FilmMark> marks(std::int32_t item) const;
    double length(const std::string& path);
    std::string error(std::int32_t item) const;
    std::size_t open_films() const { return films_.size(); }
    std::size_t workers() const;
    FilmFeed::Counts counts() const;

private:
    struct Entry {
        std::string path, error;
        std::shared_ptr<FilmPlayer> player;
        std::unique_ptr<FilmFeed> feed;
        std::vector<std::uint8_t> rgba;
        std::uint64_t serial = 0;
        double seconds = 0.0;
        bool used = false;
    };
    ui::PaintImage image_now(std::int32_t item, const campaign::DialogFilm& film, double seconds, float gain);
    Entry& entry(std::int32_t item);
    std::vector<std::uint8_t> read(const std::string& path);

    Load load_;
    FilmSound* sound_ = nullptr;
    FilmFeed::Shape shape_;
    FilmFeed::Screen screen_;
    std::mutex lock_;
    std::map<std::string, std::vector<std::uint8_t>> read_;
    std::map<std::string, double> lengths_;
    std::map<std::int32_t, Entry> films_;
    std::vector<std::unique_ptr<FilmFeed>> leaving_;
};

}
