#include "omc/app/room_view.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include "omc/campaign/camera_steps.hpp"
#include "omc/campaign/mission_natives_state.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app {

namespace {

constexpr double kDaySeconds = 86400.0;
constexpr double kFitDayStepSeconds = 30.0;
constexpr double kLightSteps = 64.0;
constexpr double kTicksPerSecond = 16.0;
constexpr double kFitEchoWet = 0.25, kFitEchoDecaySeconds = 1.2;
constexpr double kTurn = 6.283185307179586;
constexpr int kShakeEye = 0, kShakeTarget = 1;
constexpr unsigned kShakeAxes[] = {1u, 2u, 4u, 3u, 5u, 6u, 7u};
constexpr const char* kFogParams[] = {"TerrainFogEnabled", "TerrainFogColorR", "TerrainFogColorG", "TerrainFogColorB", "TerrainFogDensity", "TerrainFogFalloff", "TerrainFogStartingHeight"};

double mixed(double a, double b, double t) { return a + (b - a) * t; }

void shift(double (&value)[3], const double (&a)[3], const double (&b)[3], const double (&first)[3], double t) {
    for (int c = 0; c < 3; ++c) value[c] += mixed(a[c], b[c], t) - first[c];
}

void shift_light(data::EnvDirLight& value, const data::EnvDirLight& a, const data::EnvDirLight& b, const data::EnvDirLight& first, double t) {
    if (!a.present || !b.present) return;
    value.present = true;
    shift(value.color, a.color, b.color, first.color, t);
    shift(value.spec_color, a.spec_color, b.spec_color, first.spec_color, t);
    shift(value.direction, a.direction, b.direction, first.direction, t);
    value.color_multiplier += mixed(a.color_multiplier, b.color_multiplier, t) - first.color_multiplier;
    value.spec_multiplier += mixed(a.spec_multiplier, b.spec_multiplier, t) - first.spec_multiplier;
}

double lattice(std::int64_t n, std::uint32_t lane) {
    std::uint32_t h = std::uint32_t(n) * 2654435761u + lane * 40503u;
    h = (h ^ (h >> 15)) * 2246822519u;
    h ^= h >> 13;
    return double(h & 0xffffu) / 32767.5 - 1.0;
}

double noise(double at, std::uint32_t lane) {
    const double base = std::floor(at);
    const double t = at - base;
    return mixed(lattice(std::int64_t(base), lane), lattice(std::int64_t(base) + 1, lane), t * t * (3.0 - 2.0 * t));
}

}

void apply_room_fog(const campaign::FogLook& fog, int enabled, data::EnvLight& env) {
    if (enabled >= 0) env.params["TerrainFogEnabled"] = enabled ? 1.0 : 0.0;
    if (fog.has_color) {
        env.params["TerrainFogColorR"] = double(fog.color.r);
        env.params["TerrainFogColorG"] = double(fog.color.g);
        env.params["TerrainFogColorB"] = double(fog.color.b);
    }
    if (fog.has_density) env.params["TerrainFogDensity"] = fog.density;
    if (fog.has_falloff) env.params["TerrainFogFalloff"] = fog.falloff;
    if (fog.has_start_height) env.params["TerrainFogStartingHeight"] = fog.start_height;
}

void apply_day_light(const std::vector<data::EnvLight>& frames, double seconds, data::EnvLight& env) {
    if (frames.size() < 2) return;
    const double at = seconds / kDaySeconds * double(frames.size());
    const std::size_t k = std::size_t(std::max(0.0, std::floor(at))) % frames.size();
    const double t = at - std::floor(at);
    const data::EnvLight& a = frames[k];
    const data::EnvLight& b = frames[(k + 1) % frames.size()];
    const data::EnvLight& first = frames.front();
    if (a.has_ambient && b.has_ambient && first.has_ambient) shift(env.ambient_color, a.ambient_color, b.ambient_color, first.ambient_color, t);
    shift_light(env.key, a.key, b.key, first.key, t);
    shift_light(env.fill, a.fill, b.fill, first.fill, t);
    shift_light(env.back, a.back, b.back, first.back, t);
    for (int c = 0; c < 3; ++c) env.key_dir[c] = env.key.direction[c];
    if (a.has_hdr && b.has_hdr) {
        env.hdr_exposure += mixed(a.hdr_exposure, b.hdr_exposure, t) - first.hdr_exposure;
        env.hdr_white_point += mixed(a.hdr_white_point, b.hdr_white_point, t) - first.hdr_white_point;
    }
    for (const auto& [name, v] : a.params) {
        const auto next = b.params.find(name);
        const auto from = first.params.find(name);
        if (next == b.params.end() || from == first.params.end()) continue;
        const bool choice = name == "OperatorHDR" || name == "Colorize";
        env.params[name] += (choice ? v : mixed(v, next->second, t)) - from->second;
    }
}

void shake_camera(const campaign::CameraShake& shake, double tick, render::Camera& cam) {
    const double seconds = (tick - double(shake.start_tick)) / kTicksPerSecond;
    if (seconds < 0.0 || shake.amplitude <= 0.0 || (shake.duration > 0.0 && seconds >= shake.duration)) return;
    const double part = std::clamp(shake.random_percent / 100.0, 0.0, 1.0);
    const double phase = seconds * shake.frequency;
    const auto swing = [&](double lag, std::uint32_t lane) {
        return shake.amplitude * mixed(std::sin((phase + lag) * kTurn), noise(phase * 2.0, lane), part);
    };
    const unsigned axes = shake.direction >= 0 && shake.direction < 7 ? kShakeAxes[shake.direction] : 7u;
    const render::Vec3 off{axes & 1u ? float(swing(0.0, 1)) : 0.0f, axes & 2u ? float(swing(0.25, 2)) : 0.0f, axes & 4u ? float(swing(0.0, 3)) : 0.0f};
    const auto move = [&off](render::Vec3& p) {
        p.x += off.x;
        p.y += off.y;
        p.z += off.z;
    };
    if (shake.position != kShakeEye) move(cam.center);
    if (shake.position != kShakeTarget) move(cam.eye);
}

render::Camera mix_camera(const render::Camera& from, const render::Camera& to, float part) {
    const auto mix = [part](const render::Vec3& a, const render::Vec3& b) {
        return render::Vec3{a.x + (b.x - a.x) * part, a.y + (b.y - a.y) * part, a.z + (b.z - a.z) * part};
    };
    const auto ahead = [](const render::Camera& c) { return render::Vec3{c.center.x - c.eye.x, c.center.y - c.eye.y, c.center.z - c.eye.z}; };
    const auto length = [](const render::Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); };
    render::Camera c = to;
    c.eye = mix(from.eye, to.eye);
    const render::Vec3 a = ahead(from), b = ahead(to);
    render::Vec3 way = mix(render::normalize(a), render::normalize(b));
    if (length(way) < 1.0e-3f) way = b;
    way = render::normalize(way);
    const float reach = length(a) + (length(b) - length(a)) * part;
    c.center = {c.eye.x + way.x * reach, c.eye.y + way.y * reach, c.eye.z + way.z * reach};
    c.up = render::normalize(mix(from.up, to.up));
    c.fovy = from.fovy + (to.fovy - from.fovy) * part;
    return c;
}

void look_in_room(const campaign::CameraLook& look, double tick, float ground, render::Camera& cam) {
    if (!look.set || campaign::native_switch("OMC_ROOM_LOOK_AT_OLD")) return;
    render::Camera aimed = cam;
    aimed.center = {float(look.x), float(look.y), ground};
    const double ticks = look.duration * kTicksPerSecond;
    cam = mix_camera(cam, aimed, ticks > 0.0 ? float(campaign::glide_part((tick - double(look.start_tick)) / ticks, look.decelerate / 100.0)) : 1.0f);
}

render::Mat4 sky_place(std::size_t kind, const formats::Model& model, const render::Camera& cam) {
    constexpr float kInsideFar = 0.9f;
    const render::Vec3 at = kind == campaign::kFixedBackground ? cam.eye : render::Vec3{0.0f, 0.0f, 0.0f};
    float corner = 0.0f;
    for (int k = 0; k < 8; ++k) {
        const render::Vec3 p{at.x + (k & 1 ? model.bounds_max : model.bounds_min)[0] - cam.eye.x, at.y + (k & 2 ? model.bounds_max : model.bounds_min)[1] - cam.eye.y,
                             at.z + (k & 4 ? model.bounds_max : model.bounds_min)[2] - cam.eye.z};
        corner = std::max(corner, std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z));
    }
    const float reach = cam.zfar * kInsideFar;
    const float size = corner > reach && reach > 0.0f ? reach / corner : 1.0f;
    render::Mat4 m = render::Mat4::identity();
    m.m[0] = m.m[5] = m.m[10] = size;
    m.m[12] = cam.eye.x + (at.x - cam.eye.x) * size;
    m.m[13] = cam.eye.y + (at.y - cam.eye.y) * size;
    m.m[14] = cam.eye.z + (at.z - cam.eye.z) * size;
    return m;
}

float fov_down(float across, float aspect) {
    const bool old = campaign::native_switch("OMC_FILM_WIDE_OLD");
    return 2.0f * std::atan(std::tan(across * 0.5f) / (old ? aspect : std::min(aspect, 16.0f / 9.0f)));
}

float room_fovy(float fovy, float aspect) {
    static const bool old = std::getenv("OMC_ROOM_NARROW_OLD") != nullptr;
    constexpr float kMadeFor = 16.0f / 9.0f;
    if (old || aspect <= 0.0f || aspect >= kMadeFor) return fovy;
    return 2.0f * std::atan(std::tan(fovy * 0.5f) * kMadeFor / aspect);
}

void RoomCameraBlend::show(const campaign::RoomCamera* request, double tick, const std::optional<render::Camera>& before, render::Camera& cam) {
    if (!request) {
        from_.reset();
        return;
    }
    if (request->seq != seq_) {
        seq_ = request->seq;
        from_.reset();
        if (request->ticks > 0 && before) from_ = before;
    }
    if (!from_) return;
    const double part = request->part(tick);
    if (part >= 1.0) from_.reset();
    else cam = mix_camera(*from_, cam, float(part));
}

audio::EchoLook room_echo(const data::Catalog* cat, const std::string& name) {
    audio::EchoLook look;
    std::string plain;
    for (const char c : name) plain += char(std::tolower(static_cast<unsigned char>(c)));
    if (plain.empty() || plain == "none" || plain == "default" || plain == "noreverb" || campaign::native_switch("OMC_ROOM_ECHO_OLD")) return look;
    look.wet = kFitEchoWet;
    look.decay_seconds = kFitEchoDecaySeconds;
    if (!cat) return look;
    if (const auto v = cat->scalar_num("CReverb", name, "DecayTime"); v && *v > 0.0) look.decay_seconds = std::clamp(*v, 0.1, 10.0);
    return look;
}

void RoomLight::begin(const std::shared_ptr<const void>& match, const data::EnvLight& env) {
    *this = RoomLight{};
    owner_ = match;
    base_ = env;
}

void RoomLight::set_light(data::EnvLight env, double since, double ticks) {
    const double done = ticks_ > 0.0 ? std::clamp((since - since_) / ticks_, 0.0, 1.0) : 1.0;
    data::EnvLight seen = base_;
    if (done < 1.0 && !campaign::native_switch("OMC_LIGHT_TURN_OLD")) {
        seen = before_;
        apply_day_light({before_, base_}, done * kDaySeconds / 2.0, seen);
    }
    before_ = std::move(seen);
    since_ = since;
    ticks_ = ticks;
    if (!campaign::native_switch("OMC_ROOM_FOG_OLD"))
        for (const char* name : kFogParams)
            if (const auto had = base_.params.find(name); had != base_.params.end()) env.params[name] = had->second;
    base_ = std::move(env);
    shown_ = "light";
}

bool RoomLight::show(const data::Catalog& cat, const campaign::FogLook& fog, const campaign::RoomState& room, double tick, data::EnvLight& env) {
    const bool fog_drawn = !campaign::native_switch("OMC_ROOM_FOG_OLD");
    const bool day_drawn = room.day.set && !campaign::native_switch("OMC_ROOM_DAY_OLD");
    const double day = std::floor(room.day.at(tick) / kFitDayStepSeconds) * kFitDayStepSeconds;
    std::string now;
    if (fog_drawn && (room.fog_enabled >= 0 || fog.has_color || fog.has_density || fog.has_falloff || fog.has_start_height))
        for (const double v : {double(room.fog_enabled), double(fog.has_color), double(fog.color.r), double(fog.color.g), double(fog.color.b),
                               double(fog.has_density), fog.density, double(fog.has_falloff), fog.falloff, double(fog.has_start_height), fog.start_height})
            now += std::to_string(v) + " ";
    if (day_drawn) now += "day " + std::to_string(day);
    const double part = ticks_ > 0.0 ? std::floor(std::clamp((tick - since_) / ticks_, 0.0, 1.0) * kLightSteps) / kLightSteps : 1.0;
    if (part < 1.0) now += "from " + before_.light_id + std::to_string(part);
    if (now == shown_) return false;
    shown_ = now;
    if (part < 1.0) {
        env = before_;
        apply_day_light({before_, base_}, part * kDaySeconds / 2.0, env);
    } else {
        env = base_;
    }
    if (fog_drawn) apply_room_fog(fog, room.fog_enabled, env);
    if (!day_drawn) return true;
    if (frames_of_ != base_.light_id) {
        frames_of_ = base_.light_id;
        frames_ = data::environment_day_frames(cat, base_.light_id);
    }
    apply_day_light(frames_, day, env);
    return true;
}

}
