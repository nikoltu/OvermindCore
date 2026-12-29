#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "omc/audio/echo.hpp"
#include "omc/audio/ramp.hpp"

namespace omc::audio {

struct Voice {
    const int16_t* samples = nullptr;
    std::size_t frame_count = 0;
    std::uint32_t src_rate = 0;
    int channels = 1;
    float gain = 1.0f;
    float pan = 0.0f;
    bool loop = false;
    double cursor = 0.0;
    bool active = true;
    int bus = -1;
    std::shared_ptr<const void> owner;
    bool hold = false;
    double pitch = 1.0;
};

class Mixer {
public:
    explicit Mixer(std::uint32_t out_rate, int out_channels = 2);

    int add_voice(const Voice& v);

    void stop(int id);
    void start(int id);
    bool is_active(int id) const;
    bool is_quiet(int id) const;
    void replace_voice(int id, const Voice& v);
    void set_voice_frames(int id, std::size_t frames);
    const Voice* voice(int id) const;
    void release(int id);
    std::size_t free_finished();
    std::size_t voice_count() const { return voices_.size(); }

    void set_voice_gain(int id, float gain, std::uint32_t fade_ms = 0);

    int bus(const std::string& name);
    void set_bus_gain(int bus, float gain, std::uint32_t fade_ms = 0);
    float bus_gain(int bus) const;
    void set_bus_level(int bus, float level, std::uint32_t fade_ms = 0);
    void set_bus_paused(int bus, bool paused);
    bool bus_paused(int bus) const;
    void set_voice_pitch(int id, double pitch);
    void set_echo(const EchoLook& look, std::uint32_t blend_ms = 0) { echo_.set(look, frames_of(blend_ms)); }
    void set_bus_dry(int bus, bool dry);

    void mix(std::int16_t* out, std::size_t out_frames);

    std::uint32_t out_rate() const { return out_rate_; }
    void set_out_rate(std::uint32_t rate);
    int out_channels() const { return out_channels_; }

private:
    static constexpr std::uint32_t kEdgeMs = 5;

    struct Edge {
        Ramp level;
        Ramp gain;
        bool heard = false;
        bool releasing = false;
        bool ended = false;
    };
    struct Slot {
        int id = -1;
        Voice voice;
        Edge edge;
    };
    struct Bus {
        std::string name;
        Ramp gain;
        Ramp level;
        Ramp open;
        bool paused = false;
        bool dry = false;
    };

    Slot* find(int id);
    bool sounding(int bus) const;
    void turn(Ramp& ramp, int bus, float gain, std::uint32_t fade_ms);
    const Slot* find(int id) const { return const_cast<Mixer*>(this)->find(id); }
    std::uint64_t frames_of(std::uint32_t ms) const { return std::uint64_t(out_rate_) * ms / 1000; }

    std::uint32_t out_rate_;
    int out_channels_;
    std::uint32_t edge_ms_;
    bool keep_finished_ = false;
    int next_id_ = 0;
    std::vector<Slot> voices_;
    std::vector<Bus> buses_;
    Echo echo_;
};

struct WavData {
    std::vector<std::int16_t> samples;
    std::uint32_t rate = 0;
    int channels = 0;
    std::size_t frames() const {
        return channels ? samples.size() / static_cast<std::size_t>(channels) : 0;
    }
};

void write_wav(const std::string& path, const std::vector<std::int16_t>& pcm,
               std::uint32_t rate, int channels);

WavData read_wav(const std::string& path);

bool decode_wav(const std::vector<std::uint8_t>& bytes, WavData& out);

}
