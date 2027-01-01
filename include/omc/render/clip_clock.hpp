#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include "omc/render/scene.hpp"

namespace omc::render {

inline bool clip_clock_old() {
    static const bool old = std::getenv("OMC_CLIP_CLOCK_OLD") != nullptr;
    return old;
}

struct ClipClock {
    double run_ms = 0.0;
    double at_ms = 0.0;
    int turns = 0;
};

inline ClipClock clip_clock(double run_ms, double length_ms) {
    ClipClock c;
    c.run_ms = std::max(run_ms, 0.0);
    if (!(length_ms > 0.0)) return c;
    c.at_ms = std::fmod(c.run_ms, length_ms);
    c.turns = int(std::min(std::floor((c.run_ms - c.at_ms) / length_ms + 0.5), 1.0e9));
    return c;
}

inline void turn_clip(float& time_ms, float length_ms, int& turns) {
    if (!(length_ms > 0.0f) || time_ms < length_ms) return;
    const ClipClock c = clip_clock(time_ms, length_ms);
    time_ms = float(c.at_ms);
    turns += c.turns;
}

inline float into_next_clip(float time_ms, float length_ms) {
    return clip_clock_old() ? 0.0f : std::max(0.0f, time_ms - std::max(length_ms, 0.0f));
}

inline float clip_length(const formats::Model& model, int seq) {
    return seq >= 0 && std::size_t(seq) < model.sequences.size() ? float(model.sequences[std::size_t(seq)].length_ms()) : 0.0f;
}

inline std::int8_t clip_turns(int turns) { return std::int8_t(std::clamp(turns, 0, 127)); }

inline void show_clip(SceneInstance& inst, const ClipClock& c, double before_ms = 0.0) {
    inst.time_ms = float(c.at_ms);
    if (clip_clock_old()) return;
    inst.fx_clock_ms = before_ms + c.run_ms;
    inst.looped = clip_turns(c.turns);
}

inline void show_turns(SceneInstance& inst, int turns) {
    if (!clip_clock_old()) inst.looped = clip_turns(turns);
}

inline void show_opened(SceneInstance& inst, int opening, float time_ms, int turns) {
    inst.time_ms = time_ms;
    if (clip_clock_old()) return;
    const ClipClock c{double(turns) * double(clip_length(*inst.model, inst.seq)) + double(time_ms), double(time_ms), turns};
    show_clip(inst, c, double(clip_length(*inst.model, opening)));
}

inline void blend_from(SceneInstance& inst, int from_seq, float from_ms, float since_ms, float blend_ms) {
    if (clip_clock_old() || from_seq < 0 || from_seq == inst.seq || !(blend_ms > 0.0f) || since_ms >= blend_ms) return;
    inst.blend_seq = from_seq;
    inst.blend_time_ms = from_ms;
    inst.blend_weight = 1.0f - std::max(since_ms, 0.0f) / blend_ms;
}

}
