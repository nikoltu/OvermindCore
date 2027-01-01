#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "omc/ui/layout_paint.hpp"
#include "omc/video/film_feed.hpp"
#include "omc/video/film_sound.hpp"

namespace omc::casc {
class Storage;
}

namespace omc::app {

constexpr const char* kFilmRef = "@film";

std::vector<std::uint8_t> read_film(const casc::Storage& store, const std::string& path);

class WindowFilm {
public:
    using Load = video::FilmFeed::Load;
    using Counts = video::FilmFeed::Counts;

    static bool old();

    explicit WindowFilm(Load load);
    ~WindowFilm() { close(); }
    WindowFilm(const WindowFilm&) = delete;
    WindowFilm& operator=(const WindowFilm&) = delete;

    void set_sound(video::FilmSound::Access access);
    void choose(std::int32_t entry, const std::string& path);
    void close() { choose(0, {}); }
    ui::PaintImage frame(double clock_ms);
    static ui::PaintImage play(std::unique_ptr<WindowFilm>& film, const casc::Storage& store, const video::FilmSound::Access& sound, std::int32_t entry,
                               const std::string& path, double clock_ms);
    static bool ahead_old();
    static bool kept(const std::string& path);
    static void keep(const std::string& path, std::vector<std::uint8_t> bytes);
    static void keep_only(const std::vector<std::string>& paths);
    static ui::Rect fitted(const ui::Rect& box, float wide, float tall);
    static void note(const ui::Rect& box, std::uint64_t serial);
    std::uint64_t serial() const { return serial_; }
    Counts counts() const { return feed_.counts(); }

private:
    Load load_;
    video::FilmFeed feed_;
    std::unique_ptr<video::FilmSound> sound_;
    std::int32_t entry_ = 0;
    std::string path_;
    std::uint64_t serial_ = 0;
    double last_ms_ = -1.0, seconds_ = 0.0;
};

}
