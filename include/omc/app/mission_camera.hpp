#pragma once

#include <array>
#include <cstdint>

#include "omc/campaign/camera_steps.hpp"
#include "omc/render/camera_control.hpp"

namespace omc::app {

class MissionCamera {
public:
    void take(const campaign::CameraSteps& steps, const render::CameraControl& shown, double tick);
    void drive(render::CameraControl& control, double tick);
    void release_target();
    bool gliding() const;

private:
    enum Channel : std::size_t { X, Y, Distance, Pitch, Yaw, FieldOfView, HeightOffset, NearClip, FarClip, kChannels };
    struct Glide {
        bool on = false;
        double from = 0, to = 0, start = 0, ticks = 0, slow_part = 0;
        double at(double tick) const;
    };
    using Values = std::array<double, kChannels>;

    static Values read(const render::CameraControl& c);
    void aim(Channel channel, double to, const campaign::CameraStep& step, const Values& now, double tick);

    std::array<Glide, kChannels> glides_{};
    Values saved_{};
    bool has_saved_ = false;
    std::uint64_t seen_ = 0;
};

}
