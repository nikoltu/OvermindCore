#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "omc/audio/mixer.hpp"
#include "omc/video/film.hpp"

namespace omc::video {

class FilmSound {
public:
    using Use = std::function<void(audio::Mixer&)>;
    using Access = std::function<void(const Use&)>;
    explicit FilmSound(Access access, std::string bus = {}) : access_(std::move(access)), bus_(std::move(bus)) {}
    ~FilmSound();
    FilmSound(const FilmSound&) = delete;
    FilmSound& operator=(const FilmSound&) = delete;

    void update(std::int32_t item, const FilmPlayer& film, double seconds, bool playing, bool loop, float gain = 1.0f);
    void stop(std::int32_t item);
    void stop_all();
    void tidy();
    int voice(std::int32_t item) const;
    std::size_t held() const { return fading_.size(); }

private:
    using Pcm = std::shared_ptr<const audio::VorbisPcm>;
    struct Track {
        Pcm pcm;
        int voice = -1;
        std::int64_t turn = -1;
        double seconds = -1.0;
        bool played_out = false;
    };
    void silence(audio::Mixer& mixer, Track& track);
    void sweep(audio::Mixer& mixer);

    Access access_;
    std::string bus_;
    std::map<std::int32_t, Track> tracks_;
    std::vector<int> fading_;
};

}
