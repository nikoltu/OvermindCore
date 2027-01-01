#pragma once

#include <cmath>
#include <cstdint>

namespace omc::audio {

struct Ramp {
    double from = 1.0;
    double to = 1.0;
    std::uint64_t total = 0;
    std::uint64_t done = 0;
    bool power = false;

    bool settled() const { return done >= total; }
    std::uint64_t left() const { return settled() ? 0 : total - done; }
    double at(std::uint64_t ahead) const {
        const std::uint64_t t = done + ahead;
        if (t >= total) return to;
        const double part = static_cast<double>(t) / static_cast<double>(total);
        if (!power) return from + (to - from) * part;
        const double turn = std::sin(part * 1.5707963267948966);
        return std::sqrt(from * from + (to * to - from * from) * turn * turn);
    }
    void advance(std::uint64_t frames) { done = frames >= left() ? total : done + frames; }
    void go(double target, std::uint64_t frames, bool equal_power = false) {
        from = at(0);
        power = equal_power;
        to = target;
        total = frames;
        done = 0;
    }
};

}
