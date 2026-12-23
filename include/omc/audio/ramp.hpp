#pragma once

#include <cstdint>

namespace omc::audio {

struct Ramp {
    double from = 1.0;
    double to = 1.0;
    std::uint64_t total = 0;
    std::uint64_t done = 0;

    bool settled() const { return done >= total; }
    std::uint64_t left() const { return settled() ? 0 : total - done; }
    double at(std::uint64_t ahead) const {
        const std::uint64_t t = done + ahead;
        return t >= total ? to : from + (to - from) * (static_cast<double>(t) / static_cast<double>(total));
    }
    void advance(std::uint64_t frames) { done = frames >= left() ? total : done + frames; }
    void go(double target, std::uint64_t frames) {
        from = at(0);
        to = target;
        total = frames;
        done = 0;
    }
};

}
