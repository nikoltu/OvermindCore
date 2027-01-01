#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "omc/formats/m3.hpp"
#include "omc/render/mat4.hpp"

namespace omc::app {

struct DrawnBody {
    std::uint32_t unit = 0;
    const formats::Model* model = nullptr;
    render::Mat4 world;
    int seq = -1;
    float time_ms = 0.0f;
    bool part = false;
};

float drawn_hit(const DrawnBody& body, const float o[3], const float d[3], bool solid, float limit = 1.0f);

struct LabelBox {
    std::uint32_t unit = 0;
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    std::int32_t id = -1;
};

const LabelBox* label_at(const std::vector<LabelBox>& labels, float x, float y);

struct BodyClick {
    std::uint32_t over = 0;
    float volume_t = -1.0f;
    float o[3] = {}, d[3] = {};
    const LabelBox* label = nullptr;
};

std::uint32_t body_that_answers(const BodyClick& click, const std::vector<DrawnBody>& bodies, const std::function<bool(std::uint32_t)>& clickable);

}
