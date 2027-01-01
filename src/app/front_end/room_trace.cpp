#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "omc/app/front_end.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/room_sight.hpp"
#include "omc/core/env_once.hpp"
#include "omc/render/project.hpp"

namespace omc::app {

namespace {

struct Stand {
    std::uint32_t unit = 0;
    float ahead = 0.0f, across = 0.0f, down = 0.0f;
};

float ahead_of(const render::Camera& cam, float x, float y, float z) {
    const render::Vec3 way = render::normalize(render::sub(cam.center, cam.eye));
    return (x - cam.eye.x) * way.x + (y - cam.eye.y) * way.y + (z - cam.eye.z) * way.z;
}

std::string said(const char* what, std::initializer_list<float> values) {
    std::string out = what;
    char word[32];
    for (const float v : values) {
        std::snprintf(word, sizeof word, " %.3f", double(v));
        out += word;
    }
    return out;
}

}

std::string room_sight(MeleeGame& game, const render::Camera& cam, const campaign::MissionScript::CameraRequest& asked, bool of_model) {
    constexpr std::uint32_t kWide = 1600, kTall = 900;
    constexpr std::size_t kMost = 12;
    const render::Vec3 aim = of_model ? cam.center : game.camera_control().target();
    std::string out = std::string("camera ") + (of_model ? "of a model" : "placed") + said(" eye", {cam.eye.x, cam.eye.y, cam.eye.z}) + said(" aim", {aim.x, aim.y, aim.z}) +
                      said(" up", {cam.up.x, cam.up.y, cam.up.z}) + said(" lens down", {cam.fovy * 57.29578f}) + said(" clip", {cam.znear, cam.zfar});
    if (!of_model)
        for (const auto& [name, value] : asked.values) out += said((" " + name).c_str(), {value});
    for (const char* name : {"Distance", "Pitch", "Yaw", "FieldOfView", "NearClip", "FarClip"})
        if (!of_model && std::none_of(asked.values.begin(), asked.values.end(), [&](const auto& v) { return v.first == name; })) out += std::string(" not named ") + name;
    out += said("; under the aim: ground", {game.ground_z_at(aim.x, aim.y)}) + said(" drawn", {game.vertex_ground_at(aim.x, aim.y)}) +
           said(" smoothed", {game.air_z_at(aim.x, aim.y)}) +
           (game.mission_hooks().smooth_height ? " (the script wants it smoothed)" : " (the script wants it plain)") + said("; under the eye: ground", {game.ground_z_at(cam.eye.x, cam.eye.y)}) + "\n";
    const render::Mat4 view = cam.view_proj(float(kWide) / float(kTall));
    const auto& units = game.world().units();
    const auto& poses = game.pick_poses();
    std::vector<Stand> seen;
    for (std::uint32_t i = 0; i < std::min(units.size(), poses.size()); ++i) {
        if (!poses[i].model || !units[i].alive || units[i].hidden || poses[i].model->sequences.empty()) continue;
        const auto& at = poses[i].world.m;
        Stand s;
        s.unit = i;
        s.ahead = ahead_of(cam, at[12], at[13], at[14]);
        if (s.ahead <= 0.0f || !render::project(view, at[12], at[13], at[14], kWide, kTall, s.across, s.down)) continue;
        if (s.across >= 0.0f && s.across <= float(kWide) && s.down >= 0.0f && s.down <= 2.0f * float(kTall)) seen.push_back(s);
    }
    std::stable_sort(seen.begin(), seen.end(), [](const Stand& a, const Stand& b) { return a.ahead < b.ahead; });
    if (seen.size() > kMost) seen.resize(kMost);
    for (const Stand& s : seen) {
        const auto& at = poses[s.unit].world.m;
        const float x = at[12], y = at[13], ground = game.ground_z_at(x, y);
        out += "  " + std::to_string(s.unit) + " " + units[s.unit].catalog_id + said(" stands", {x, y, at[14]}) + said(" ground", {ground}) + said(" drawn", {game.vertex_ground_at(x, y)}) +
               said(" over the ground", {at[14] - ground}) + said(" under the eye", {cam.eye.z - at[14]}) + said(" ahead", {s.ahead}) + said(" at", {s.across / float(kWide), s.down / float(kTall)}) + "\n";
    }
    return out;
}

void FrontEnd::trace_room(const render::Camera& cam) {
    if (!OMC_ENV_ONCE("OMC_ROOM_VIEW_TRACE") || !campaign_.mission_match || !skirmish_ || !skirmish_->story_view()) return;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    const campaign::MissionScript::Presentation& shown = script.presentation();
    const std::int32_t player = script.script_player(std::max(0, skirmish_->human_player()));
    const std::uint32_t unit = skirmish_->story_model_unit();
    const auto& units = skirmish_->world().units();
    const auto& poses = skirmish_->pick_poses();
    const bool drawn = unit < poses.size() && poses[unit].model;
    std::string now = "light '" + script.story_lighting() + "' camera '" + skirmish_->story_model_name() + "' of ";
    now += unit < units.size() ? std::to_string(unit) + " " + units[unit].catalog_id : std::string("nothing");
    now += drawn ? "" : " (no model)";
    now += campaign_.room_seen ? "" : " (camera not in the model)";
    const double fade = shown.fade(double(script.runtime().vm().now()));
    now += fade <= 0.0 ? " clear" : fade >= 1.0 ? " covered" : " fading";
    now += shown.world_visible ? "" : " world hidden";
    now += " planets " + std::to_string(script.planet_panel().planets.size());
    now += script.panel_frame_shown("c_syncFrameTypePlanetPanel", 8) ? " frame" : " no frame";
    now += script.planet_panel_shown() ? " window" : " no window";
    if (script.story_panel_shown() != campaign::StoryPanel::Count) now += " panel " + std::to_string(int(script.story_panel_shown()));
    now += script.click_handler_running(0, player) ? " click runs" : "";
    now += script.question_open() ? " question" : "";
    if (campaign_.room_seen || !script.camera_request().values.empty()) {
        std::size_t people = 0;
        for (const auto& pose : poses) people += pose.model != nullptr;
        const bool of_model = skirmish_->story_model_camera() != nullptr;
        const std::string key = now + std::to_string(of_model ? 0 : script.camera_request().seq) + "|" + std::to_string(people);
        static std::string told;
        if (key != told) std::fprintf(stderr, "[room sight] %s", room_sight(*skirmish_, cam, script.camera_request(), of_model).c_str());
        told = key;
    }
    if (now == campaign_.room_told) return;
    campaign_.room_told = now;
    std::fprintf(stderr, "[room view] tick %lld %s, last map '%s'\n", static_cast<long long>(script.runtime().vm().now()), now.c_str(), campaign_.last_transition.next_map.c_str());
}

}
