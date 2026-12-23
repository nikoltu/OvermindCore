#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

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
};

class Mixer {
public:
    explicit Mixer(std::uint32_t out_rate, int out_channels = 2);

    int add_voice(const Voice& v);

    void stop(int id);
    void start(int id);
    bool is_active(int id) const;
    const Voice* voice(int id) const;
    std::size_t voice_count() const { return voices_.size(); }

    void set_voice_gain(int id, float gain, std::uint32_t fade_ms = 0);

    int bus(const std::string& name);
    void set_bus_gain(int bus, float gain, std::uint32_t fade_ms = 0);
    float bus_gain(int bus) const;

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
    };
    struct Bus {
        std::string name;
        Ramp gain;
    };

    std::uint64_t frames_of(std::uint32_t ms) const { return std::uint64_t(out_rate_) * ms / 1000; }

    std::uint32_t out_rate_;
    int out_channels_;
    std::uint32_t edge_ms_;
    std::vector<Voice> voices_;
    std::vector<Edge> edges_;
    std::vector<Bus> buses_;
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
