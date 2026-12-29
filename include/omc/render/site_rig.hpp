#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "omc/data/site_ops.hpp"
#include "omc/render/attach_pose.hpp"
#include "omc/render/host_look.hpp"

namespace omc::render {

struct SiteFrame {
    float p[3] = {0.0f, 0.0f, 0.0f};
    Mat4 turn = Mat4::identity();
    float scale[3] = {1.0f, 1.0f, 1.0f};
    Mat4 world(const float own_scale[3]) const;
    float yaw() const;
};

SiteFrame site_frame(const Mat4& world);

struct SiteWorld {
    HostPose host;
    Mat4 at = Mat4::identity();
    bool has_target = false;
    float target[3] = {0.0f, 0.0f, 0.0f};
    float caster_at[3] = {0.0f, 0.0f, 0.0f};
    float target_at[3] = {0.0f, 0.0f, 0.0f};
    std::uint64_t seed = 0;
    double clock_ms = 0.0;
    float (*ground)(const void* who, float x, float y) = nullptr;
    const void* who = nullptr;
};

struct SiteRun {
    struct Step {
        int point = -1;
        float speed = 0.0f;
        SiteFrame held;
    };
    std::shared_ptr<const data::SiteOps> ops;
    const formats::Model* bound = nullptr;
    std::vector<Step> steps;
    bool started = false;
    double clock_ms = 0.0;
    Mat4 first = Mat4::identity();
    std::uint64_t seed = 0;
    float caster_at[3] = {0.0f, 0.0f, 0.0f};
    float target_at[3] = {0.0f, 0.0f, 0.0f};
    SiteFrame last;
    LookTie tie;

    const SiteFrame& run(const SiteWorld& world);

private:
    void bind(const SiteWorld& world);
    Mat4 host_place(const SiteWorld& world);
};

}
