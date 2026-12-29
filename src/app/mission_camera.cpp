#include "omc/app/mission_camera.hpp"

#include <algorithm>
#include <cmath>

namespace omc::app {

namespace {

constexpr double kTicksPerSecond = 16.0;
constexpr double kNorthYaw = 270.0;

struct Named {
    const char* name;
    std::size_t channel;
};

}

double MissionCamera::Glide::at(double tick) const {
    if (ticks <= 0 || tick >= start + ticks) return to;
    const double t = std::max(0.0, (tick - start) / ticks), slow = std::clamp(slow_part, 0.0, 1.0);
    const double speed = 1.0 / (1.0 - slow * 0.5);
    double way = speed * t;
    if (slow > 0 && t > 1.0 - slow) {
        const double late = t - (1.0 - slow);
        way -= speed * late * late / (2.0 * slow);
    }
    return from + (to - from) * std::clamp(way, 0.0, 1.0);
}

MissionCamera::Values MissionCamera::read(const render::CameraControl& c) {
    Values v{};
    v[X] = c.focus.x;
    v[Y] = c.focus.y;
    v[Distance] = c.distance;
    v[Pitch] = c.pitch / render::kDegToRad;
    v[Yaw] = c.yaw / render::kDegToRad + kNorthYaw;
    v[FieldOfView] = c.fovy / render::kDegToRad;
    v[HeightOffset] = c.height_offset;
    v[NearClip] = c.znear;
    v[FarClip] = c.zfar;
    return v;
}

void MissionCamera::aim(Channel channel, double to, const campaign::CameraStep& step, const Values& now, double tick) {
    Glide& g = glides_[channel];
    g.from = now[channel];
    g.to = to;
    if (channel == Yaw) g.to = g.from + std::remainder(to - g.from, 360.0);
    g.start = tick;
    g.ticks = step.seconds * kTicksPerSecond;
    g.slow_part = step.slow_part;
    g.on = true;
}

void MissionCamera::take(const campaign::CameraSteps& steps, const render::CameraControl& shown, double tick) {
    static constexpr Named kNames[] = {{"Distance", Distance},       {"Pitch", Pitch},       {"Yaw", Yaw},        {"FieldOfView", FieldOfView},
                                       {"HeightOffset", HeightOffset}, {"NearClip", NearClip}, {"FarClip", FarClip}};
    for (const campaign::CameraStep& s : steps.steps()) {
        if (s.seq <= seen_) continue;
        seen_ = s.seq;
        render::CameraControl c = shown;
        drive(c, tick);
        const Values now = read(c);
        if (s.kind == campaign::CameraStepKind::Save) {
            saved_ = now;
            has_saved_ = true;
            continue;
        }
        if (s.kind == campaign::CameraStepKind::Restore) {
            if (has_saved_)
                for (std::size_t k = 0; k < kChannels; ++k) aim(Channel(k), saved_[k], s, now, tick);
            continue;
        }
        if (s.aimed) {
            aim(X, s.x, s, now, tick);
            aim(Y, s.y, s, now, tick);
        }
        if (s.whole) aim(HeightOffset, 0.0, s, now, tick);
        for (const auto& [name, value] : s.values)
            for (const Named& n : kNames)
                if (name == n.name) aim(Channel(n.channel), value, s, now, tick);
    }
}

void MissionCamera::drive(render::CameraControl& c, double tick) {
    Values v = read(c);
    bool any = false;
    for (std::size_t k = 0; k < kChannels; ++k) {
        Glide& g = glides_[k];
        if (!g.on) continue;
        any = true;
        v[k] = g.at(tick);
        if (tick >= g.start + g.ticks) g.on = false;
    }
    if (!any) return;
    c.focus.x = float(v[X]);
    c.focus.y = float(v[Y]);
    c.distance = float(v[Distance]);
    c.pitch = float(v[Pitch]) * render::kDegToRad;
    c.yaw = float(v[Yaw] - kNorthYaw) * render::kDegToRad;
    c.fovy = float(v[FieldOfView]) * render::kDegToRad;
    c.height_offset = float(v[HeightOffset]);
    c.znear = float(v[NearClip]);
    c.zfar = float(v[FarClip]);
}

void MissionCamera::release_target() {
    glides_[X].on = glides_[Y].on = false;
}

bool MissionCamera::gliding() const {
    return std::any_of(glides_.begin(), glides_.end(), [](const Glide& g) { return g.on; });
}

}
