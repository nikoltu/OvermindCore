#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "omc/app/ui_frames.hpp"

namespace omc::app {

struct MissionObjective {
    std::string text;
    bool primary = true;
    int state = 0;
};

struct MissionCaption {
    std::string speaker;
    std::string text;
    std::string unit;
    std::string model;
    std::string animation;
    std::int64_t start_tick = 0;
    bool has_portrait() const { return !unit.empty() || !model.empty(); }
};

struct MissionMark {
    float x = 0.0f, y = 0.0f;
    float scale = 1.0f;
    std::uint8_t r = 0, g = 0, b = 0;
};

struct MissionPortraitImage {
    std::uint32_t w = 0, h = 0;
    std::vector<std::uint8_t> rgba;
    bool ok() const { return w && h && rgba.size() == std::size_t(w) * h * 4; }
};

using MissionPortraitSource = std::function<MissionPortraitImage(const MissionCaption& speaker, int w, int h)>;

struct MissionText {
    std::vector<std::string> objectives;
    std::string speaker;
    std::string caption;
    std::vector<MissionObjective> objective_rows;
    std::vector<MissionCaption> captions;
    std::vector<MissionMark> marks;
};

struct MissionPresentation {
    bool input_locked = false;
    bool camera_locked = false;
    bool console_hidden = false;
    float letterbox = 0.0f;
    float fade = 0.0f;
    unsigned char fade_r = 0, fade_g = 0, fade_b = 0;
    bool world_hidden = false;
    bool resources_hidden = false;
    bool supply_hidden = false;
    std::uint32_t frames_hidden = 0;
    bool hides(UiFrame f) const { return (frames_hidden & ui_frame_bit(f)) != 0; }
    bool active() const { return input_locked || console_hidden || letterbox > 0.0f || fade > 0.0f || world_hidden; }
};

}
