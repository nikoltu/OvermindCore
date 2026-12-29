#include <algorithm>
#include <cmath>
#include <cstring>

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
            camera_steps_.add(std::move(s));
        }
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "CameraSave", [this](NativeCall& c) {
        CameraStep s;
        s.kind = CameraStepKind::Save;
        if (c.i(0) == 1) camera_steps_.add(std::move(s));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "CameraRestore", [this](NativeCall& c) {
        const std::int64_t p = c.i(0);
        if (p == 1) {
            CameraStep s;
            s.kind = CameraStepKind::Restore;
            s.seconds = c.argc > 1 ? c.f(1) : 0.0;
            s.slow_part = c.argc > 3 ? c.f(3) / 100.0 : 0.0;
            camera_steps_.add(std::move(s));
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
