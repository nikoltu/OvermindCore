#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/core/fixed.hpp"

namespace omc::campaign {

struct SoundStep {
    sim::Fixed to;
    std::int64_t over = 0;
};

enum class SoundUnit { Decibel, Semitone };

bool noise_curve_old();
sim::Fixed sound_factor(std::int64_t millionths, SoundUnit unit);
bool read_sound_curve(const std::string& value, SoundUnit unit, std::vector<SoundStep>& out);

}
