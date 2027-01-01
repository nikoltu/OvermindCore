#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/campaign/dialog_films.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/video/film_sound.hpp"

namespace omc::app {

class SceneFilm {
public:
    SceneFilm(video::DialogFilms::Load load, video::FilmSound::Access access) : sound_(std::move(access), campaign::native_switch("OMC_FILM_VOLUME_OLD") ? "" : "Movie"), films_(std::move(load), &sound_) {}

    double length(const std::string& path);
    bool paint(const campaign::MissionScript& script, double tick, std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h);
    void rest();

    bool playing = false;

private:
    ui::PaintImage picture(const std::string& path, double seconds, bool heard);
    void begin(const std::string& path);

    video::FilmSound sound_;
    video::DialogFilms films_;
    std::string path_;
    std::int64_t start_ = -1;
    std::int32_t item_ = 0;
    double seconds_ = 0.0;
    bool waits_ = false, covers_ = false;
};

}
