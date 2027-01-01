#include <algorithm>
#include <cmath>
#include <set>
#include <cstring>

#include "omc/campaign/mission_natives_state.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/environment.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr const char* kCameraValues[] = {"FieldOfView",  "NearClip",     "FarClip",      "ShadowClip",   "Distance",
                                         "Pitch",        "Yaw",          "Roll",         "HeightOffset", "DepthOfField",
                                         "FocalDepth",   "FalloffStart", "FalloffEnd",   "FalloffStartNear",
                                         "FalloffEndNear"};
constexpr int kCameraValueCount = 18;
constexpr int kYaw = 6;

double camera_value(const formats::PlacedCamera& cam, int type) {
    if (type >= 0 && type < int(std::size(kCameraValues)))
        for (const auto& [name, v] : cam.values)
            if (name == kCameraValues[type]) return v;
    return 0.0;
}

}

double glide_part(double part, double slow) {
    const double t = std::max(0.0, part);
    slow = std::clamp(slow, 0.0, 1.0);
    const double speed = 1.0 / (1.0 - slow * 0.5);
    double way = speed * t;
    if (slow > 0 && t > 1.0 - slow) {
        const double late = t - (1.0 - slow);
        way -= speed * late * late / (2.0 * slow);
    }
    return std::clamp(way, 0.0, 1.0);
}

std::size_t first_outdone(const std::vector<CameraStep>& steps) {
    std::set<std::string> covered;
    bool all = false, wanted = true;
    std::size_t first = 0;
    for (std::size_t k = steps.size(); k-- > 0;) {
        const CameraStep& s = steps[k];
        bool needed = false;
        if (s.kind == CameraStepKind::Save) {
            needed = wanted;
            if (needed) {
                covered.clear();
                all = false;
            }
            wanted = false;
        } else if (!all) {
            const bool restore = s.kind == CameraStepKind::Restore;
            needed = restore || s.whole || s.kind == CameraStepKind::LookAt || (s.aimed && !covered.count(std::string()));
            for (const auto& value : s.values) needed = needed || !covered.count(value.first);
            wanted = wanted || restore;
            if (s.seconds <= 0.0 && s.kind != CameraStepKind::LookAt) {
                all = restore || (s.whole && s.aimed);
                if (s.aimed) covered.insert(std::string());
                for (const auto& value : s.values) covered.insert(value.first);
            }
        }
        if (!needed) first = k;
    }
    return first;
}

void CameraSteps::add(CameraStep step) {
    constexpr std::size_t kKept = 64;
    step.seq = ++seq_;
    steps_.push_back(std::move(step));
    if (steps_.size() <= kKept) return;
    const std::size_t gone = native_switch("OMC_CAMERA_STEPS_KEPT_OLD") ? 0 : first_outdone(steps_);
    steps_.erase(steps_.begin() + std::ptrdiff_t(gone));
}

void MissionScript::step_camera(CameraStep step) {
    step.tick = rt_.vm().now();
    double home_x = 0.0, home_y = 0.0;
    start_location(1, home_x, home_y);
    marks_.scene.target.take(step, home_x, home_y);
    if (step.kind == CameraStepKind::Restore || (step.kind == CameraStepKind::Apply && step.aimed)) hub_.looks.erase(1);
    camera_steps_.add(std::move(step));
}

void MissionScript::bind_view_natives() {
    script::Vm& vm = rt_.vm();

    vm.bind_since(script::kRunVersion, "CameraLockInput", [this](NativeCall& c) {
        const std::int64_t p = c.i(0);
        if (p < 0 || p >= 16) return Value{};
        if (c.b(1)) natives_.camera_locked.insert(int(p));
        else natives_.camera_locked.erase(int(p));
        return Value{};
    });
    auto info_object = [this](CameraInfoObj o) {
        return Value::of_handle(rt_.vm().add_object(std::make_unique<CameraInfoObj>(std::move(o))));
    };
    vm.bind_since(script::kRunVersion, "CameraInfoDefault", [this, info_object](NativeCall&) {
        CameraInfoObj o;
        o.camera.name = "default";
        if (cat_) {
            const std::map<std::string, double> params = data::camera_params(*cat_, "Dflt");
            for (const char* name : kCameraValues)
                if (const auto it = params.find(name); it != params.end()) o.camera.values.emplace_back(name, float(it->second));
        }
        return info_object(std::move(o));
    });
    vm.bind_since(script::kRunVersion, "CameraInfoGetValue", [this](NativeCall& c) {
        const CameraInfoObj* o = rt_.vm().as<CameraInfoObj>(c.i(0));
        const int type = int(c.i(1));
        if (!o || type < 0 || type >= kCameraValueCount) return Value::of_fixed(0);
        double v = camera_value(o->camera, type);
        if (type == kYaw) {
            v = std::fmod(v - 90.0, 360.0);
            if (v < 0) v += 360.0;
            v += 90.0;
        }
        return Value::of_fixed(v);
    });
    vm.bind_since(script::kRunVersion, "CameraInfoSetValue", [this](NativeCall& c) {
        CameraInfoObj* o = rt_.vm().as<CameraInfoObj>(c.i(0));
        const int type = int(c.i(1));
        if (!o || type < 0 || type >= int(std::size(kCameraValues))) return Value{};
        for (auto& [name, v] : o->camera.values)
            if (name == kCameraValues[type]) {
                v = float(c.f(2));
                return Value{};
            }
        o->camera.values.emplace_back(kCameraValues[type], float(c.f(2)));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "CameraInfoGetTarget", [this](NativeCall& c) {
        const CameraInfoObj* o = rt_.vm().as<CameraInfoObj>(c.i(0));
        if (!o) return Value::of_handle(rt_.make_point(0, 0));
        const bool aimed = o->camera.target_x != 0.0f || o->camera.target_y != 0.0f;
        return Value::of_handle(rt_.make_point(aimed ? o->camera.target_x : o->camera.x, aimed ? o->camera.target_y : o->camera.y));
    });
    vm.bind_since(script::kRunVersion, "CameraInfoSetTarget", [this](NativeCall& c) {
        CameraInfoObj* o = rt_.vm().as<CameraInfoObj>(c.i(0));
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1));
        if (o && p) {
            o->camera.target_x = float(p->x);
            o->camera.target_y = float(p->y);
        }
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "CameraGetTarget", [this](NativeCall& c) {
        const std::int64_t p = c.i(0);
        const TargetGlide& glide = marks_.scene.target;
        if (p == 1 && glide.set && !native_switch("OMC_CAMERA_TARGET_GLIDE_OLD")) return Value::of_handle(rt_.make_point(glide.x(rt_.vm().now()), glide.y(rt_.vm().now())));
        if (p == 1 && camera_.seq > 0) return Value::of_handle(rt_.make_point(camera_.x, camera_.y));
        double x = 0, y = 0;
        start_location(int(p), x, y);
        return Value::of_handle(rt_.make_point(x, y));
    });
    vm.bind_since(script::kRunVersion, "CameraSetValue", [this](NativeCall& c) {
        const std::int64_t p = c.i(0), type = c.i(1);
        if (p < 0 || p >= 16 || type < 0 || type >= kCameraValueCount) return Value{};
        natives_.camera_values[{int(p), int(type)}] = c.f(2);
        if (p == 1) {
            CameraStep s;
            s.values.emplace_back(kCameraValues[type], float(type == kYaw ? c.f(2) + 90.0 : c.f(2)));
            s.seconds = c.argc > 3 ? c.f(3) : 0.0;
            s.slow_part = c.argc > 5 ? c.f(5) / 100.0 : 0.0;
            step_camera(std::move(s));
        }
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "CameraSave", [this](NativeCall& c) {
        CameraStep s;
        s.kind = CameraStepKind::Save;
        if (c.i(0) == 1) step_camera(std::move(s));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "CameraRestore", [this](NativeCall& c) {
        const std::int64_t p = c.i(0);
        if (p == 1) {
            CameraStep s;
            s.kind = CameraStepKind::Restore;
            s.seconds = c.argc > 1 ? c.f(1) : 0.0;
            s.slow_part = c.argc > 3 ? c.f(3) / 100.0 : 0.0;
            step_camera(std::move(s));
        }
        for (auto it = natives_.camera_values.begin(); it != natives_.camera_values.end();)
            it = it->first.first == p ? natives_.camera_values.erase(it) : std::next(it);
        return Value{};
    });

    vm.bind_since(script::kRunVersion, "SoundChannelSetVolume", [this](NativeCall& c) {
        const script::PlayerGroupObj* g = rt_.vm().as<script::PlayerGroupObj>(c.i(0));
        const int channel = int(c.i(1));
        if (!g || channel < 0 || channel >= 64) return Value{};
        const double to = std::clamp(c.f(2) / 100.0, 0.0, 1.0);
        const std::int64_t now = rt_.vm().now();
        const std::int64_t n = std::max<std::int64_t>(0, std::llround(c.f(3) * script::Vm::kTicksPerSecond));
        for (int p : g->players) {
            ChannelVolume& v = natives_.channels[{p, channel}];
            v.from = channel_volume(p, channel);
            v.to = to;
            v.start = now;
            v.end = now + n;
            level_heard(p, channel, c.f(2), c.f(3));
        }
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "SoundSetVolume", [this](NativeCall& c) {
        if (sound_played(c.i(0))) {
            natives_.sound_volume[c.i(0)] = std::clamp(c.f(1) / 100.0, 0.0, 1.0);
            volume_heard(c.i(0), c.f(1));
        }
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "SoundStop", [this](NativeCall& c) {
        if (sound_played(c.i(0))) {
            natives_.sounds_stopped.insert(c.i(0));
            stop_heard(c.i(0), c.argc > 1 && c.b(1));
        }
        return Value{};
    });
}

double MissionScript::channel_volume(int player, int channel) const {
    const auto it = natives_.channels.find({player, channel});
    if (it == natives_.channels.end()) return 1.0;
    const ChannelVolume& v = it->second;
    const std::int64_t now = rt_.vm().now();
    if (now >= v.end || v.end <= v.start) return v.to;
    return v.from + (v.to - v.from) * double(std::max<std::int64_t>(0, now - v.start)) / double(v.end - v.start);
}

}
