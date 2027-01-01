#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "omc/campaign/camera_steps.hpp"
#include "omc/render/camera_control.hpp"

namespace omc::app {

float story_camera_ground(const std::vector<std::pair<std::string, float>>& values, float ground);
void aim_story_dof(render::CameraControl& control, const std::vector<std::pair<std::string, float>>& values);
void film_dof(render::Camera& cam, float amount, float focus, float start, float end);

class MissionCamera {
    friend struct MatchBytes;
public:
    void take(const campaign::CameraSteps& steps, render::CameraControl& shown, double tick);
    void drive(render::CameraControl& control, double tick);
    void release_target();
    bool gliding() const;
    std::string text(const render::CameraControl& shown) const;
    bool restore(const std::string& from, render::CameraControl& control);

private:
    enum Channel : std::size_t { X, Y, Distance, Pitch, Yaw, FieldOfView, HeightOffset, NearClip, FarClip, Roll, ShadowClip,
                               Blur, Focus, BlurStart, BlurEnd, BlurStartNear, BlurEndNear, kChannels };
    struct Glide {
        bool on = false;
        double from = 0, to = 0, start = 0, ticks = 0, slow_part = 0;
        double at(double tick) const;
    };
    using Values = std::array<double, kChannels>;

    static Values read(const render::CameraControl& c);
    static void write(const Values& v, render::CameraControl& c);
    void aim(Channel channel, double to, const campaign::CameraStep& step, const Values& now, double tick);

    void look_from(const render::Vec3& eye, render::CameraControl& control) const;

    std::array<Glide, kChannels> glides_{};
    std::optional<render::Vec3> standing_;
    Values saved_{};
    bool has_saved_ = false;
    std::uint64_t seen_ = 0;
};

}
