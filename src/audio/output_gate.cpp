#include "omc/audio/output_gate.hpp"

#include <algorithm>
#include <cmath>

namespace omc::audio {

bool OutputGate::pull(const FillFn& fill, std::int16_t* stereo, std::size_t frames, bool open) {
    std::fill(stereo, stereo + frames * 2, std::int16_t(0));
    const double target = open ? 1.0 : 0.0;
    if (level_.to != target) level_.go(target, edge_);
    if (!open && level_.settled()) return false;
    if (fill) fill(stereo, frames);
    if (!level_.settled())
        for (std::size_t f = 0; f < frames; ++f) {
            const double g = level_.at(f);
            for (std::size_t c = 0; c < 2; ++c)
                stereo[f * 2 + c] = static_cast<std::int16_t>(std::lround(static_cast<double>(stereo[f * 2 + c]) * g));
        }
    level_.advance(frames);
    return true;
}

}
