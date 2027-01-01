#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "omc/render/mat4.hpp"
#include "omc/render/scene.hpp"

namespace omc::render {

inline constexpr float kDofRadiusPx = 3.0f;
inline constexpr float kDofRadiusByHeight = -1.0f;

struct DofRamp {
    float start = 0.0f, end = 0.0f;
    bool open() const { return end > start; }
    float at(float away) const { return open() ? std::clamp((away - start) / (end - start), 0.0f, 1.0f) : 0.0f; }
};

inline DofRamp dof_far(const Camera& c) { return {c.dof_start, c.dof_end}; }
inline DofRamp dof_near(const Camera& c) {
    return c.dof_start_near == 0.0f && c.dof_end_near == 0.0f ? dof_far(c) : DofRamp{c.dof_start_near, c.dof_end_near};
}
inline bool dof_shows(const Camera& c) { return c.dof_amount > 0.0f && dof_far(c).open() && c.dof_radius_px != 0.0f && !c.orthographic; }
inline float dof_blur(const Camera& c, float z) {
    if (!dof_shows(c)) return 0.0f;
    return std::min((z >= c.dof_focus ? dof_far(c).at(z - c.dof_focus) : dof_near(c).at(c.dof_focus - z)) * c.dof_amount, 1.0f);
}
inline float dof_radius(const Camera& c, float view_height, float px = kDofRadiusPx) {
    return c.dof_radius_px >= 0.0f ? c.dof_radius_px : px * std::max(1.0f, view_height / 720.0f);
}

struct CameraControl {
    Vec3 focus{0, 0, 0};
    float distance = 20.0f;
    float yaw = 0.7853981634f;
    float pitch = 1.0f;
    float roll = 0.0f;
    float height_offset = 0.0f;

    float min_distance = 2.0f;
    float max_distance = 200.0f;
    float min_pitch = 0.15f;
    float max_pitch = 1.55f;

    float fovy = 0.654498f;
    float znear = 0.1f;
    float zfar = 20000.0f;
    float shadow_clip = 0.0f;
    Vec3 world_up{0, 0, 1};
    bool mirror_x = false;
    float dof_amount = 0.0f, dof_focus = 0.0f, dof_start = 0.0f, dof_end = 0.0f, dof_start_near = 0.0f, dof_end_near = 0.0f;

    Vec3 offset_dir() const {
        float cp = std::cos(pitch), sp = std::sin(pitch);
        return {cp * std::cos(yaw), cp * std::sin(yaw), sp};
    }
    Vec3 target() const { return {focus.x, focus.y, focus.z + height_offset}; }
    Vec3 eye() const {
        Vec3 d = offset_dir();
        Vec3 t = target();
        return {t.x + d.x * distance, t.y + d.y * distance, t.z + d.z * distance};
    }
    Vec3 forward() const {
        Vec3 d = offset_dir();
        return {-d.x, -d.y, -d.z};
    }
    Vec3 right() const { return normalize(cross(forward(), world_up)); }
    Vec3 cam_up() const { return cross(right(), forward()); }
    Vec3 rolled_up() const {
        if (roll == 0.0f) return world_up;
        const Vec3 u = cam_up(), r = right();
        const float c = std::cos(roll), s = std::sin(roll);
        return {u.x * c + r.x * s, u.y * c + r.y * s, u.z * c + r.z * s};
    }

    Vec3 ground_right() const {
        Vec3 r = right();
        Vec3 g = normalize(Vec3{r.x, r.y, 0.0f});
        if (g.x == 0 && g.y == 0 && g.z == 0) return {1, 0, 0};
        return g;
    }
    Vec3 ground_forward() const {
        Vec3 f = forward();
        Vec3 g = normalize(Vec3{f.x, f.y, 0.0f});
        if (g.x == 0 && g.y == 0 && g.z == 0) return {0, 1, 0};
        return g;
    }

    void pan(float right_amt, float forward_amt) {
        Vec3 gr = ground_right(), gf = ground_forward();
        const float rx = mirror_x ? -right_amt : right_amt;
        focus.x += gr.x * rx + gf.x * forward_amt;
        focus.y += gr.y * rx + gf.y * forward_amt;
    }

    void zoom(float delta) {
        distance = std::clamp(distance + delta, min_distance, max_distance);
    }

    void orbit(float dyaw, float dpitch = 0.0f) {
        yaw += dyaw;
        pitch = std::clamp(pitch + dpitch, min_pitch, max_pitch);
    }

    Camera camera() const {
        Camera c;
        c.eye = eye();
        c.center = target();
        c.up = rolled_up();
        c.fovy = fovy;
        c.znear = znear;
        c.zfar = zfar;
        c.shadow_clip = shadow_clip;
        c.mirror_x = mirror_x;
        c.dof_amount = dof_amount;
        c.dof_focus = dof_focus;
        c.dof_start = dof_start;
        c.dof_end = dof_end;
        c.dof_start_near = dof_start_near;
        c.dof_end_near = dof_end_near;
        c.dof_radius_px = kDofRadiusByHeight;
        return c;
    }
    Mat4 view_proj(float aspect) const { return camera().view_proj(aspect); }

    void fit(const std::vector<Vec3>& points, float aspect, float margin = 1.05f) {
        if (points.empty() || aspect <= 0.0f) return;

        Vec3 lo = points[0], hi = points[0];
        for (const Vec3& p : points) {
            lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y); lo.z = std::min(lo.z, p.z);
            hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y); hi.z = std::max(hi.z, p.z);
        }
        focus = {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};

        const Vec3 f = forward(), s = right(), u = cam_up();
        const float t = std::tan(fovy * 0.5f);
        const float tx = aspect * t;

        float need = min_distance;
        for (const Vec3& p : points) {
            Vec3 q = sub(p, focus);
            float fq = dot(f, q);
            float dx_need = std::fabs(dot(s, q)) / tx - fq;
            float dy_need = std::fabs(dot(u, q)) / t - fq;
            need = std::max(need, std::max(dx_need, dy_need));
        }
        distance = std::max(need * margin, min_distance);

        float dmin = 1e30f, dmax = -1e30f;
        for (const Vec3& p : points) {
            float D = dot(f, sub(p, focus)) + distance;
            dmin = std::min(dmin, D);
            dmax = std::max(dmax, D);
        }
        znear = std::max(0.01f, dmin * 0.5f);
        zfar = std::max(dmax * 2.0f + 1.0f, znear + 1.0f);
    }
};

inline constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
struct MeleeZoomStep {
    float distance;
    float pitch_deg;
    float height_offset;
};
inline constexpr MeleeZoomStep kMeleeZoomTable[5] = {
    {34.0f, 56.0f, 0.0f},
    {30.0f, 52.0f, 0.0f},
    {26.0f, 48.0f, 0.0f},
    {22.0f, 44.0f, 0.0f},
    {18.0f, 40.0f, 0.0f},
};
inline constexpr int kMeleeZoomSteps = 5;
inline constexpr float kMeleeRestPitch = 56.0f * kDegToRad;
inline constexpr float kMeleeFovY = 27.799999f * kDegToRad;
inline constexpr float kMeleeRestDistance = 34.0f;
inline constexpr float kMeleeMinDistance = 18.0f;
inline constexpr float kMeleeFarClip = 600.0f;
inline constexpr float kMeleeMaxScrollRate = 128.0f;

inline int apply_melee_zoom(CameraControl& c, int step) {
    step = std::clamp(step, 0, kMeleeZoomSteps - 1);
    const MeleeZoomStep& z = kMeleeZoomTable[step];
    c.distance = z.distance;
    c.pitch = z.pitch_deg * kDegToRad;
    c.height_offset = z.height_offset;
    return step;
}

inline void apply_melee_rest_frame(CameraControl& c) {
    apply_melee_zoom(c, 0);
    c.fovy = kMeleeFovY;
    c.zfar = kMeleeFarClip;
    c.min_distance = kMeleeMinDistance;
    c.max_distance = kMeleeRestDistance;
}

}
