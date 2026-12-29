#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "omc/audio/ramp.hpp"

namespace omc::audio {

struct EchoLook {
    double wet = 0.0;
    double decay_seconds = 1.0;
    double damping = 0.3;
    bool operator==(const EchoLook& o) const { return wet == o.wet && decay_seconds == o.decay_seconds && damping == o.damping; }
};

class Echo {
  public:
    void set(const EchoLook& look, std::uint64_t blend_frames);
    void set_rate(std::uint32_t rate);
    bool sounding() const { return tail_ > 0 || wet_.at(0) > 0.0 || !wet_.settled(); }
    void add(const std::vector<double>& in, std::vector<double>& out, std::size_t frames, int channels);

  private:
    struct Line {
        std::vector<double> data;
        std::size_t at = 0;
        double feedback = 0.0;
        double low = 0.0;
    };
    struct Side {
        std::vector<Line> combs, passes;
    };
    void build(int channels);

    EchoLook look_;
    Ramp wet_{0.0, 0.0};
    std::uint32_t rate_ = 44100;
    std::uint64_t tail_ = 0;
    std::vector<Side> sides_;
};

}
