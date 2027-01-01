#pragma once

#include <cstdint>
#include <vector>

#include "omc/data/attach_query.hpp"
#include "omc/render/anim.hpp"

namespace omc::render {

struct HostPose {
    const formats::Model* model = nullptr;
    int seq = -1;
    float time_ms = 0.0f;
    int turret_bone = -1;
    float turret_yaw = 0.0f;
    const ClipLayers* layers = nullptr;
    const LookAims* look = nullptr;
    std::uint32_t face = 0;
};

bool point_transform(const HostPose& host, int point, Mat4& out);

struct AttachAsk {
    Mat4 world = Mat4::identity();
    float caster[3] = {0.0f, 0.0f, 0.0f};
    float target[3] = {0.0f, 0.0f, 0.0f};
    std::uint64_t seed = 0;
};

std::vector<int> attach_points(const data::AttachQuery& query, const HostPose& host, const AttachAsk& ask);

}
