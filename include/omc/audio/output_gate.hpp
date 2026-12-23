#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

#include "omc/audio/ramp.hpp"

namespace omc::audio {

class OutputGate {
public:
    using FillFn = std::function<void(std::int16_t* out, std::size_t frames)>;

    explicit OutputGate(std::uint32_t edge_frames = 0) : edge_(edge_frames) { reset(); }

    void reset() { level_ = Ramp{0.0, 0.0, 0, 0}; }
    void pull(const FillFn& fill, std::int16_t* stereo, std::size_t frames, bool open);

private:
    std::uint32_t edge_;
    Ramp level_;
};

}
