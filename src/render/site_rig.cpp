#include "omc/render/site_rig.hpp"

#include <algorithm>
#include <cmath>

#include "omc/render/mat4_fast.hpp"

namespace omc::render {

namespace {

void take_turn(const Mat4& m, SiteFrame& f) {
    float len[3];
    for (std::size_t c = 0; c < 3; ++c) {
        const float* col = &m.m[c * 4];
        len[c] = std::sqrt(col[0] * col[0] + col[1] * col[1] + col[2] * col[2]);
        f.scale[c] = len[c];
    }
    if (len[0] < 1e-6f || len[1] < 1e-6f || len[2] < 1e-6f) return;
    for (std::size_t c = 0; c < 3; ++c)
        for (std::size_t k = 0; k < 3; ++k) f.turn.m[c * 4 + k] = m.m[c * 4 + k] / len[c];
}

void set_place(SiteFrame& f, const float p[3]) {
    for (int k = 0; k < 3; ++k) f.p[k] = p[k];
}

void move_local(SiteFrame& f, const float v[3]) {
    for (std::size_t k = 0; k < 3; ++k)
        for (std::size_t c = 0; c < 3; ++c) f.p[k] += f.turn.m[c * 4 + k] * v[c] * f.scale[c];
}

constexpr float kForward[3] = {0.0f, -1.0f, 0.0f};

Mat4 facing_turn(const float forward[3], const float up[3]) {
    const Vec3 y = normalize({-forward[0], -forward[1], -forward[2]});
    Vec3 x = cross(y, {up[0], up[1], up[2]});
    if (dot(x, x) < 1e-10f) x = cross(y, std::fabs(y.z) < 0.9f ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f});
    x = normalize(x);
    const Vec3 z = cross(x, y);
    Mat4 r = Mat4::identity();
    r.m[0] = x.x; r.m[1] = x.y; r.m[2] = x.z;
    r.m[4] = y.x; r.m[5] = y.y; r.m[6] = y.z;
    r.m[8] = z.x; r.m[9] = z.y; r.m[10] = z.z;
    return r;
}

Mat4 about(const Vec3& n, float rad) {
    const float s = std::sin(rad * 0.5f);
    return from_quat(n.x * s, n.y * s, n.z * s, std::cos(rad * 0.5f));
}

Mat4 flipped(const Mat4& m) {
    Mat4 r = Mat4::identity();
    for (std::size_t c = 0; c < 3; ++c)
        for (std::size_t k = 0; k < 3; ++k) r.m[c * 4 + k] = m.m[k * 4 + c];
    return r;
}

float turn_between(const Mat4& from, const Mat4& to, Vec3& axis) {
    const Mat4 d = mul4(to, flipped(from));
    const Vec3 a{d.m[6] - d.m[9], d.m[8] - d.m[2], d.m[1] - d.m[4]};
    const float s = std::sqrt(dot(a, a)) * 0.5f, c = (d.m[0] + d.m[5] + d.m[10] - 1.0f) * 0.5f;
    axis = normalize(a);
    if (s < 1e-4f && c < 0.0f) {
        const std::size_t k = d.m[0] >= d.m[5] && d.m[0] >= d.m[10] ? 0 : d.m[5] >= d.m[10] ? 1 : 2;
        float v[3] = {d.m[k], d.m[4 + k], d.m[8 + k]};
        v[k] += 1.0f;
        axis = normalize({v[0], v[1], v[2]});
    }
    return std::atan2(s, c);
}

void tip_to_ground(const SiteWorld& w, const float host_z, bool not_below, SiteFrame& f) {
    if (!w.ground) return;
    constexpr float kReach = 0.5f;
    const float dx = w.ground(w.who, f.p[0] + kReach, f.p[1]) - w.ground(w.who, f.p[0] - kReach, f.p[1]);
    const float dy = w.ground(w.who, f.p[0], f.p[1] + kReach) - w.ground(w.who, f.p[0], f.p[1] - kReach);
    const Vec3 n = normalize({-dx / (2.0f * kReach), -dy / (2.0f * kReach), 1.0f});
    const Vec3 axis{-n.y, n.x, 0.0f};
    const float s = std::sqrt(dot(axis, axis));
    if (s > 1e-6f) f.turn = mul4(about(normalize(axis), std::atan2(s, n.z)), f.turn);
    if (not_below) f.p[2] = std::max(f.p[2], host_z);
}

void smooth_turn(const data::SiteOp& op, float dt_s, SiteRun::Step& step, bool fresh, SiteFrame& f) {
    if (fresh || dt_s < 0.0f) {
        step.held.turn = f.turn;
        step.speed = 0.0f;
        return;
    }
    constexpr float kRad = 0.01745329252f;
    Vec3 axis;
    const float left = turn_between(step.held.turn, f.turn, axis);
    step.speed = std::min({step.speed + op.speed_up * kRad * dt_s, op.fastest * kRad, std::sqrt(2.0f * op.slow_down * kRad * left)});
    const float move = step.speed * dt_s;
    if (left < 1e-5f || move >= left) {
        step.held.turn = f.turn;
        if (left < 1e-5f) step.speed = 0.0f;
        return;
    }
    step.held.turn = mul4(about(axis, move), step.held.turn);
    f.turn = step.held.turn;
}

}

Mat4 SiteFrame::world(const float own_scale[3]) const {
    Mat4 out = turn;
    for (std::size_t c = 0; c < 3; ++c)
        for (std::size_t k = 0; k < 3; ++k) out.m[c * 4 + k] *= own_scale[c];
    for (std::size_t k = 0; k < 3; ++k) out.m[12 + k] = p[k];
    return out;
}

float SiteFrame::yaw() const {
    const float fx = -turn.m[4], fy = -turn.m[5];
    if (fx * fx + fy * fy < 1e-8f) return std::atan2(turn.m[1], turn.m[0]);
    return std::atan2(fy, fx) + 1.5707963f;
}

SiteFrame site_frame(const Mat4& world) {
    SiteFrame f;
    take_turn(world, f);
    set_place(f, &world.m[12]);
    return f;
}

void SiteRun::bind(const SiteWorld& w) {
    if (!started) steps.assign(ops ? ops->list.size() : 0, Step{});
    bound = w.host.model;
    if (!bound) return;
    AttachAsk ask;
    ask.world = w.at;
    ask.seed = w.seed;
    for (int k = 0; k < 3; ++k) {
        ask.caster[k] = w.caster_at[k];
        ask.target[k] = w.target_at[k];
    }
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const data::SiteOp& op = ops->list[i];
        if (op.kind != data::SiteOpKind::Attach) continue;
        const std::vector<int> got = attach_points(op.query, w.host, ask);
        steps[i].point = got.empty() ? -1 : got.front();
    }
}

Mat4 SiteRun::host_place(const SiteWorld& w) {
    if (!started) first = w.at;
    Mat4 at = w.at;
    if (ops && ops->hold_rotation) std::copy(first.m.begin(), first.m.begin() + 12, at.m.begin());
    if (ops && ops->hold_position) std::copy(first.m.begin() + 12, first.m.end(), at.m.begin() + 12);
    return at;
}

const SiteFrame& SiteRun::run(const SiteWorld& w) {
    if (!started || bound != w.host.model) bind(w);
    const float dt_s = started ? float((w.clock_ms - clock_ms) * 0.001) : 0.0f;
    clock_ms = w.clock_ms;
    const Mat4 place = host_place(w);
    const SiteFrame base = site_frame(place);
    SiteFrame f = base;
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const data::SiteOp& op = ops->list[i];
        switch (op.kind) {
            case data::SiteOpKind::Attach: {
                Mat4 at;
                if (!point_transform(w.host, steps[i].point, at)) break;
                at = mul4(place, at);
                take_turn(at, f);
                set_place(f, &at.m[12]);
                break;
            }
            case data::SiteOpKind::TargetPoint:
                if (w.has_target && !op.height_only) set_place(f, w.target);
                else if (w.has_target) f.p[2] = w.target[2];
                break;
            case data::SiteOpKind::ScopePosition:
                set_place(f, base.p);
                break;
            case data::SiteOpKind::Offset:
                move_local(f, op.v);
                break;
            case data::SiteOpKind::ScopeBearings:
                f.turn = base.turn;
                break;
            case data::SiteOpKind::Turn:
                f.turn = op.local ? mul4(f.turn, facing_turn(op.v, op.up)) : facing_turn(op.v, op.up);
                break;
            case data::SiteOpKind::Face:
                f.turn = facing_turn(op.v, op.up);
                break;
            case data::SiteOpKind::Up:
                f.turn = mul4(f.turn, facing_turn(kForward, op.up));
                break;
            case data::SiteOpKind::Flat:
                f.turn = rotation_z(f.yaw());
                break;
            case data::SiteOpKind::Ground:
                if (w.ground) f.p[2] = w.ground(w.who, f.p[0], f.p[1]);
                break;
            case data::SiteOpKind::Tip:
                tip_to_ground(w, base.p[2], op.not_below_host, f);
                break;
            case data::SiteOpKind::Smooth:
                smooth_turn(op, dt_s, steps[i], !started, f);
                break;
            case data::SiteOpKind::Unread:
                break;
        }
        if (op.hold_position) started ? set_place(f, steps[i].held.p) : set_place(steps[i].held, f.p);
        if (op.hold_rotation) (started ? f : steps[i].held).turn = (started ? steps[i].held : f).turn;
    }
    started = true;
    last = f;
    return last;
}

}
