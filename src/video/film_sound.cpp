#include "omc/video/film_sound.hpp"

#include <algorithm>
#include <cmath>

namespace omc::video {

namespace {

constexpr double kDrift = 0.2;
constexpr double kReady = 0.25;

}

FilmSound::~FilmSound() {
    if (!access_ || tracks_.empty()) return;
    access_([this](audio::Mixer& m) {
        for (const auto& [item, t] : tracks_) m.stop(t.voice);
    });
}

void FilmSound::silence(audio::Mixer& mixer, Track& track) {
    if (track.voice < 0) return;
    mixer.stop(track.voice);
    fading_.push_back(track.voice);
    track.voice = -1;
}

void FilmSound::sweep(audio::Mixer& mixer) {
    fading_.erase(std::remove_if(fading_.begin(), fading_.end(), [&](int id) { return mixer.is_quiet(id); }), fading_.end());
    mixer.free_finished();
}

void FilmSound::update(std::int32_t item, const FilmPlayer& film, double seconds, bool playing, bool loop, float gain) {
    const Pcm pcm = film.sound();
    const double picture = film.info().seconds();
    if (!access_ || !pcm || pcm->frames() == 0 || pcm->rate == 0 || picture <= 0.0) return;
    const bool whole = !film.sound_pending();
    const double length = double(pcm->frames()) / double(pcm->rate);
    const std::size_t ready = std::min(pcm->frames(), std::size_t(std::max(0.0, film.sound_ready_seconds() * double(pcm->rate) + 0.5)));
    const std::int64_t turn = loop ? std::int64_t(std::floor(seconds / picture)) : 0;
    const double local = seconds - double(turn) * picture;
    access_([&](audio::Mixer& m) {
        sweep(m);
        Track& t = tracks_[item];
        const bool moved = seconds != t.seconds;
        if (t.pcm != pcm || t.turn != turn || seconds < t.seconds) {
            silence(m, t);
            t.pcm = pcm;
            t.turn = turn;
            t.played_out = false;
        }
        t.seconds = seconds;
        if (t.voice >= 0) {
            m.set_voice_frames(t.voice, ready);
            if (!m.is_active(t.voice)) {
                t.played_out = whole;
                silence(m, t);
            }
        }
        if (t.voice >= 0) {
            const double at = m.voice(t.voice)->cursor / double(pcm->rate);
            if (!playing || std::fabs(at - local) > kDrift) silence(m, t);
            else m.set_voice_gain(t.voice, gain);
        }
        if (t.voice >= 0 || !playing || !moved || t.played_out || local >= length) return;
        if (!whole && double(ready) / double(pcm->rate) < local + kReady) return;
        audio::Voice v = FilmPlayer::sound_voice(*pcm);
        v.frame_count = ready;
        v.cursor = local * double(pcm->rate);
        v.gain = gain;
        if (!bus_.empty()) v.bus = m.bus(bus_);
        if (v.cursor >= double(ready)) return;
        v.owner = pcm;
        t.voice = m.add_voice(v);
        m.replace_voice(t.voice, v);
    });
}

void FilmSound::stop(std::int32_t item) {
    const auto it = tracks_.find(item);
    if (it == tracks_.end()) return;
    if (access_)
        access_([&](audio::Mixer& m) {
            silence(m, it->second);
            sweep(m);
        });
    tracks_.erase(it);
}

void FilmSound::stop_all() {
    while (!tracks_.empty()) stop(tracks_.begin()->first);
    tidy();
}

void FilmSound::tidy() {
    if (access_ && !fading_.empty()) access_([this](audio::Mixer& m) { sweep(m); });
}

int FilmSound::voice(std::int32_t item) const {
    const auto it = tracks_.find(item);
    return it == tracks_.end() ? -1 : it->second.voice;
}

}
