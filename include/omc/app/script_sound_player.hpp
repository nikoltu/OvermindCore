#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>

#include "omc/audio/mixer.hpp"
#include "omc/audio/pcm_loader.hpp"
#include "omc/campaign/script_sounds.hpp"

namespace omc::app {

struct ScriptSoundHost {
    std::function<void(const std::function<void(audio::Mixer&)>&)> mixer;
    std::function<audio::PcmSource(const std::string& sound, int variation)> clip;
    std::function<float(const std::string& sound, int variation)> gain;
    std::function<bool(audio::Mixer& mixer, const std::string& sound, float loudness, bool pinned, bool only_free)> admit;
    std::function<void(int id, const std::string& sound, bool pinned)> enter;
    std::function<void(int id, bool pinned)> pin;
    std::function<float(const campaign::ScriptSound& s, const campaign::SoundNoise& n)> reach;
};

class ScriptSoundPlayer {
public:
    ScriptSoundPlayer(int player, ScriptSoundHost host) : player_(player), host_(std::move(host)) {}
    ~ScriptSoundPlayer() { silence(); }
    ScriptSoundPlayer(const ScriptSoundPlayer&) = delete;
    ScriptSoundPlayer& operator=(const ScriptSoundPlayer&) = delete;

    void update(const campaign::ScriptSounds& sounds, bool running);
    void silence();
    int voice(std::int32_t id) const;

private:
    struct Track {
        audio::PcmSource from;
        std::int64_t first = 0;
        const audio::PcmClip* clip() const;
        bool failed() const;
        int voice = -1;
        float gain = 1.0f, own_gain = 1.0f;
        std::uint32_t moves = 0;
        std::uint32_t volume_changes = 0;
        double pitch = 1.0;
        bool over = false;
        bool dropped = false;
        bool pinned = false;
        bool runs_out = false;
    };
    struct Channel {
        campaign::SoundLevel volume;
        bool muted = false;
        bool paused = false;
    };
    void begin(audio::Mixer& mixer, const campaign::ScriptSound& s, Track& t, bool only_free = false) const;
    float loudness(const campaign::ScriptSounds& sounds, const campaign::ScriptSound& s, const Track& t) const;
    bool pinned(const campaign::ScriptSounds& sounds, const campaign::ScriptSound& s) const;
    void end(audio::Mixer& mixer, Track& t) const;

    int player_;
    ScriptSoundHost host_;
    std::map<std::int32_t, Track> tracks_;
    std::map<std::string, Channel> channels_;
    bool running_ = true;
};

}
