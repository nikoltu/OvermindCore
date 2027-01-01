#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "omc/app/mission_camera.hpp"
#include "omc/app/mission_hooks.hpp"
#include "omc/app/mission_text.hpp"
#include "omc/app/room_pointer.hpp"
#include "omc/session/replay.hpp"
#include "omc/render/camera_control.hpp"
#include "omc/render/input.hpp"
#include "omc/render/scene.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

struct StoryScene;
struct StoryWanted;

struct MissionView {
    std::shared_ptr<StoryWanted> story_wanted;
    std::function<MissionText(int)> text;
    int objectives_bottom = 0;
    MissionPortraitSource portrait;
    std::vector<MissionMark> marks;
    std::function<void(int)> tick_hook;
    MissionPresentation presentation;
    std::function<bool()> cinematic_skip;
    std::function<bool()> conversation_probe;
    MissionHooks hooks;
    RoomPointer room_pointer;
    bool feed = false;
    std::size_t cursor = 0;
    std::size_t answer_cursor = 0;
    MissionSample now;
    bool pointer_was_down = false;
    bool digit_was_down[10] = {};
    bool mouse_was_down[5] = {};
    bool escape_spent = false;
    std::set<std::string> keys_held;
    std::vector<std::string> keys_let_go;
    void keep_let_go(const render::InputState& in);
    bool story_view = false;
    MissionCamera script_camera;
    bool story_camera_set = false;
    render::CameraControl story_camera;
    float story_fov = 0.0f;
    std::uint32_t story_model_unit = sim::kNoTarget;
    render::Camera story_model_cam;
    std::string story_model_name;
    bool story_model_cam_set = false;
    std::string caption_text;
    std::string caption_shown;
    int caption_tick = 0;
    bool is_mission = false;
};

std::vector<MissionInput> mission_mouse(MissionView& view, const render::InputState& in, bool typing = false);
std::vector<MissionInput> mission_keys(MissionView& view, const render::InputState& in);

}
