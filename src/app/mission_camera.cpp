#include "omc/app/mission_camera.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

#include "omc/campaign/mission_natives_state.hpp"
#include "omc/formats/placed_objects.hpp"

namespace omc::app {

namespace {

constexpr double kTicksPerSecond = 16.0;
constexpr double kNorthYaw = 270.0;

struct Named {
    const char* name;
    std::size_t channel;
};

bool roll_old() { return campaign::native_switch("OMC_CAMERA_ROLL_OLD"); }

bool shadow_clip_old() { return campaign::native_switch("OMC_CAMERA_SHADOW_CLIP_OLD"); }

bool scene_dof_old() { return campaign::native_switch("OMC_SCENE_DOF_OLD"); }

}

void aim_story_dof(render::CameraControl& c, const std::vector<std::pair<std::string, float>>& values) {
    if (values.empty() || scene_dof_old()) return;
    c.dof_amount = c.dof_focus = c.dof_start = c.dof_end = c.dof_start_near = c.dof_end_near = 0.0f;
    for (const auto& [name, value] : values) {
        if (name == "DepthOfField") c.dof_amount = value;
        else if (name == "FocalDepth") c.dof_focus = value;
        else if (name == "FalloffStart") c.dof_start = value;
        else if (name == "FalloffEnd") c.dof_end = value;
        else if (name == "FalloffStartNear") c.dof_start_near = value;
        else if (name == "FalloffEndNear") c.dof_end_near = value;
    }
}

float story_camera_ground(const std::vector<std::pair<std::string, float>>& values, float ground) {
    if (campaign::native_switch("OMC_STORY_CAMERA_GROUND_OLD")) return 0.0f;
    for (const auto& [name, value] : values)
        if (name == formats::kCameraTargetZ && campaign::native_switch("OMC_STORY_CAMERA_Z")) return value;
        else if (name == formats::kCameraHeightAbsolute && value != 0.0f) return 0.0f;
    return ground;
}

void film_dof(render::Camera& cam, float amount, float focus, float start, float end) {
    if (scene_dof_old()) return;
    cam.dof_amount = amount;
    cam.dof_focus = focus;
    cam.dof_start = start;
    cam.dof_end = end;
    cam.dof_start_near = cam.dof_end_near = 0.0f;
    cam.dof_radius_px = render::kDofRadiusByHeight;
}

double MissionCamera::Glide::at(double tick) const {
    if (ticks <= 0 || tick >= start + ticks) return to;
    return from + (to - from) * campaign::glide_part((tick - start) / ticks, slow_part);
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
    v[Roll] = c.roll / render::kDegToRad * (campaign::native_switch("OMC_CAMERA_ROLL_FLIP") ? -1.0f : 1.0f);
    v[ShadowClip] = c.shadow_clip;
    const render::Camera shown = c.camera();
    const render::DofRamp near_side = render::dof_near(shown);
    v[Blur] = c.dof_amount;
    v[Focus] = c.dof_focus;
    v[BlurStart] = c.dof_start;
    v[BlurEnd] = c.dof_end;
    v[BlurStartNear] = near_side.start;
    v[BlurEndNear] = near_side.end;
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

void MissionCamera::take(const campaign::CameraSteps& steps, render::CameraControl& shown, double frame_tick) {
    const bool apart = campaign::native_switch("OMC_CAMERA_TWO_STEPS_OLD");
    static constexpr Named kNames[] = {{"Distance", Distance},       {"Pitch", Pitch},       {"Yaw", Yaw},        {"FieldOfView", FieldOfView},
                                       {"HeightOffset", HeightOffset}, {"NearClip", NearClip}, {"FarClip", FarClip}, {"Roll", Roll}, {"ShadowClip", ShadowClip},
                                       {"DepthOfField", Blur},         {"FocalDepth", Focus},  {"FalloffStart", BlurStart}, {"FalloffEnd", BlurEnd},
                                       {"FalloffStartNear", BlurStartNear}, {"FalloffEndNear", BlurEndNear}};
    const bool sharp = scene_dof_old(), at_frame = campaign::native_switch("OMC_CAMERA_STEP_TIME_OLD");
    for (const campaign::CameraStep& s : steps.steps()) {
        if (s.seq <= seen_) continue;
        seen_ = s.seq;
        const double tick = at_frame || s.tick < 0 ? frame_tick : std::min(frame_tick, double(s.tick));
        render::CameraControl copy = shown;
        render::CameraControl& c = apart ? copy : shown;
        drive(c, tick);
        const Values now = read(c);
        if (s.kind == campaign::CameraStepKind::Save) {
            saved_ = now;
            has_saved_ = true;
            continue;
        }
        if (s.kind == campaign::CameraStepKind::LookAt) {
            standing_ = c.eye();
            aim(X, s.x, s, now, tick);
            aim(Y, s.y, s, now, tick);
            continue;
        }
        if (s.aimed || s.kind == campaign::CameraStepKind::Restore) standing_.reset();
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
        if (s.whole && !campaign::native_switch("OMC_CAMERA_LEVEL_OLD")) {
            aim(Pitch, 0.0, s, now, tick);
            aim(Yaw, 0.0, s, now, tick);
        }
        if (s.whole) aim(Roll, 0.0, s, now, tick);
        if (s.whole) glides_[ShadowClip] = {true, 0.0, 0.0, tick, 0.0, 0.0};
        if (s.whole && !sharp)
            for (std::size_t k = Blur; k < kChannels; ++k) aim(Channel(k), 0.0, s, now, tick);
        bool near_written = false;
        for (const auto& [name, value] : s.values)
            for (const Named& n : kNames)
                if (name == n.name && (n.channel < Blur || !sharp) && (n.channel != Roll || !roll_old()) && (n.channel != ShadowClip || !shadow_clip_old())) {
                    aim(Channel(n.channel), value, s, now, tick);
                    if (n.channel == ShadowClip && now[ShadowClip] <= 0.0) glides_[ShadowClip].from = value;
                    near_written = near_written || ((n.channel == BlurStartNear || n.channel == BlurEndNear) && value != 0.0f);
                }
        const bool as_far = s.whole || (now[BlurStartNear] == now[BlurStart] && now[BlurEndNear] == now[BlurEnd]);
        if (!sharp && !near_written && as_far) {
            glides_[BlurStartNear] = glides_[BlurStart];
            glides_[BlurEndNear] = glides_[BlurEnd];
        }
    }
}

void MissionCamera::write(const Values& v, render::CameraControl& c) {
    c.focus.x = float(v[X]);
    c.focus.y = float(v[Y]);
    c.distance = float(v[Distance]);
    c.pitch = float(v[Pitch]) * render::kDegToRad;
    c.yaw = float(v[Yaw] - kNorthYaw) * render::kDegToRad;
    c.fovy = float(v[FieldOfView]) * render::kDegToRad;
    c.height_offset = float(v[HeightOffset]);
    c.znear = float(v[NearClip]);
    c.zfar = float(v[FarClip]);
    c.roll = float(v[Roll]) * render::kDegToRad * (campaign::native_switch("OMC_CAMERA_ROLL_FLIP") ? -1.0f : 1.0f);
    c.shadow_clip = float(v[ShadowClip]);
    c.dof_amount = float(v[Blur]);
    c.dof_focus = float(v[Focus]);
    c.dof_start = float(v[BlurStart]);
    c.dof_end = float(v[BlurEnd]);
    c.dof_start_near = float(v[BlurStartNear]);
    c.dof_end_near = float(v[BlurEndNear]);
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
    write(v, c);
    if (!standing_) return;
    look_from(*standing_, c);
    if (!glides_[X].on && !glides_[Y].on) standing_.reset();
}

void MissionCamera::look_from(const render::Vec3& eye, render::CameraControl& c) const {
    const render::Vec3 to_eye = render::sub(eye, c.target());
    const float flat = std::sqrt(to_eye.x * to_eye.x + to_eye.y * to_eye.y), length = std::sqrt(flat * flat + to_eye.z * to_eye.z);
    if (length < 1.0e-3f) return;
    c.distance = length;
    c.pitch = std::atan2(to_eye.z, flat);
    if (flat > 1.0e-3f) c.yaw = std::atan2(to_eye.y, to_eye.x);
}

void MissionCamera::release_target() {
    glides_[X].on = glides_[Y].on = false;
    standing_.reset();
}

bool MissionCamera::gliding() const {
    return std::any_of(glides_.begin(), glides_.end(), [](const Glide& g) { return g.on; });
}

std::string MissionCamera::text(const render::CameraControl& shown) const {
    std::ostringstream out;
    out << std::setprecision(9) << seen_ << ' ' << has_saved_;
    for (const double v : saved_) out << ' ' << v;
    for (const double v : read(shown)) out << ' ' << v;
    for (const Glide& g : glides_) {
        out << ' ' << g.on;
        if (g.on) out << ' ' << g.from << ' ' << g.to << ' ' << g.start << ' ' << g.ticks << ' ' << g.slow_part;
    }
    out << ' ' << standing_.has_value();
    if (standing_) out << ' ' << standing_->x << ' ' << standing_->y << ' ' << standing_->z;
    return out.str();
}

bool MissionCamera::restore(const std::string& from, render::CameraControl& control) {
    std::istringstream in(from);
    MissionCamera was;
    Values shown{};
    in >> was.seen_ >> was.has_saved_;
    for (double& v : was.saved_) in >> v;
    for (double& v : shown) in >> v;
    for (Glide& g : was.glides_) {
        in >> g.on;
        if (g.on) in >> g.from >> g.to >> g.start >> g.ticks >> g.slow_part;
    }
    bool stands = false;
    in >> stands;
    if (render::Vec3 eye; stands && in >> eye.x >> eye.y >> eye.z) was.standing_ = eye;
    if (!in) return false;
    *this = was;
    write(shown, control);
    return true;
}

}
