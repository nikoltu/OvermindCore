#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "omc/campaign/per_player.hpp"
#include "omc/campaign/sound_curve.hpp"
#include "omc/core/fixed.hpp"
#include "omc/sim/rng.hpp"

namespace omc::script {
class StateWriter;
class StateReader;
}

namespace omc::campaign {

inline constexpr std::int64_t kSoundSecond = 1000000;

struct ScriptSoundSource {
    virtual ~ScriptSoundSource() = default;
    virtual int variations(const std::string& sound) = 0;
    virtual std::int64_t length(const std::string& sound, int variation) = 0;
    virtual std::string channel(const std::string& sound) = 0;
    virtual bool loops(const std::string&) { return false; }
};

struct SoundLevel {
    sim::Fixed from = sim::Fixed::from_int(1), to = sim::Fixed::from_int(1);
    std::int64_t done = 0, total = 0;

    sim::Fixed now() const;
    std::int64_t left() const { return total - done; }
    void go(sim::Fixed next, std::int64_t over);
    void advance(std::int64_t dt);
};

struct SoundChannel {
    SoundLevel volume;
    bool muted = false;
    bool paused = false;
};

struct SoundPlay {
    std::string sound;
    std::int32_t variation = -1;
    PlayerMask players = kAllPlayers;
    sim::Fixed volume = sim::Fixed::from_int(1);
    sim::Fixed pitch = sim::Fixed::from_int(1);
    std::int64_t offset = 0;
    std::int64_t fade_in = 0;
};

struct ScriptSound {
    std::int32_t id = 0;
    std::string sound;
    std::int32_t variation = 0;
    std::string channel;
    PlayerMask players = kAllPlayers;
    std::int64_t length = 0;
    std::int64_t position = 0;
    std::uint32_t moves = 0;
    std::uint32_t volume_changes = 0;
    SoundLevel volume;
    sim::Fixed pitch = sim::Fixed::from_int(1);
    bool loop = false;
    bool stopping = false;
    bool fresh = true;
    bool waited = false;
};

struct SoundNoise {
    std::string actor;
    bool muted = false, paused = false, placed = false;
    sim::Fixed x, y;
    std::int64_t host = 0;
    std::vector<SoundStep> volume_steps, pitch_steps;
    SoundLevel pitch;
    bool bends() const { return !volume_steps.empty() || !pitch_steps.empty() || pitch.left() > 0; }
    bool silent() const { return muted || paused; }
};

struct SoundEvent {
    std::int32_t id = 0;
    std::string sound;
    bool stopped = false;
};

class ScriptSounds {
public:
    using Channels = std::map<std::string, PerPlayer<SoundChannel>>;

    explicit ScriptSounds(ScriptSoundSource& source, std::uint64_t seed = 1) : source_(source), rng_(seed) {}

    std::int32_t play(const SoundPlay& how);
    bool stop(std::int32_t id, std::int64_t fade = 0);
    void stop_channel(const std::string& channel, std::int64_t fade = 0);
    void stop_all(std::int64_t fade = 0);
    std::int32_t start_noise(const std::string& sound, SoundNoise noise);
    bool tell_noise(std::int64_t host, const std::string& actor, const std::string& message);
    bool has_noise(std::int64_t host, const std::string& actor) const;
    bool place_noise(std::int64_t host, sim::Fixed x, sim::Fixed y);
    bool adopt_noise(const SoundNoise& like);
    void end_noises(const std::function<bool(const SoundNoise&)>& ended);
    const SoundNoise* noise(std::int32_t id) const;
    const std::map<std::int32_t, SoundNoise>& noises() const { return noises_; }
    bool set_volume(std::int32_t id, sim::Fixed volume, std::int64_t over = 0);
    bool set_pitch(std::int32_t id, sim::Fixed pitch);
    bool set_position(std::int32_t id, std::int64_t position);
    void note_waited(std::int32_t id);

    void set_channel_volume(PlayerMask players, const std::string& channel, sim::Fixed volume, std::int64_t over = 0);
    void set_channel_muted(PlayerMask players, const std::string& channel, bool muted);
    void set_channel_paused(PlayerMask players, const std::string& channel, bool paused);
    void reset_channels(PlayerMask players);

    std::int32_t last() const { return last_; }
    bool playing(std::int32_t id) const { return sound(id) != nullptr; }
    const ScriptSound* sound(std::int32_t id) const;
    const std::map<std::int32_t, ScriptSound>& sounds() const { return sounds_; }
    const Channels& channels() const { return channels_; }
    SoundChannel channel(int player, const std::string& name) const;
    bool held(const ScriptSound& s) const;
    std::int64_t length(const std::string& sound, int variation = 0);

    void advance(std::int64_t real_time);
    bool next_event(SoundEvent& out);

    void write(script::StateWriter& w) const;
    bool read(script::StateReader& r);
    std::vector<std::uint8_t> save() const;
    bool restore(const std::vector<std::uint8_t>& bytes, std::string& error);

private:
    bool bend(std::int32_t id, SoundNoise& n, bool pitch, const std::string& value);
    void follow_curves(ScriptSound& s, SoundNoise& n, std::int64_t dt);
    template <typename F>
    void change(PlayerMask players, const std::string& channel, const F& f);

    ScriptSoundSource& source_;
    sim::Rng rng_;
    std::map<std::int32_t, ScriptSound> sounds_;
    Channels channels_;
    std::deque<SoundEvent> events_;
    std::map<std::int32_t, SoundNoise> noises_;
    std::int32_t next_id_ = 1;
    std::int32_t last_ = 0;
};

}
