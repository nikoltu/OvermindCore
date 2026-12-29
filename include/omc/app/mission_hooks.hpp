#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "omc/app/hud_render.hpp"
#include "omc/campaign/camera_steps.hpp"
#include "omc/campaign/room_state.hpp"
#include "omc/campaign/screen_state.hpp"
#include "omc/session/replay.hpp"

namespace omc::formats {
struct Model;
}

namespace omc::render {
struct SceneInstance;
}

namespace omc::app {

class MeleeModels;

struct MissionHooks {
    std::function<bool(const MissionInput&)> input;
    std::function<void(std::uint32_t, bool)> pointer;
    std::optional<HudRect> subtitle_box;
    std::function<std::string(std::uint32_t)> unit_cursor;
    std::function<bool(std::uint32_t)> cursorable;
    std::string pointer_cursor;
    std::function<bool(const std::string&, int)> wants_key;
    campaign::RoomState room;
    std::map<std::uint32_t, campaign::RingFlash> ring_flashes;
    double room_tick = 0.0;
    std::vector<campaign::HelpTip> tips;
    std::int64_t tips_made = 0;
    std::vector<const campaign::HelpTip*> tip_alerts() const;
    void take_tips(const campaign::ScreenState& screens, int player);
    const campaign::CameraSteps* camera_steps = nullptr;
    double room_part = 0.0;
    bool smooth_height = true;
    double room_now() const { return room_tick + room_part; }
    bool ring_shown(std::uint32_t unit, bool selected, double tick) const {
        const auto it = ring_flashes.find(unit);
        return it == ring_flashes.end() ? selected : it->second.lit(tick);
    }
};

bool push_unit_instance(std::vector<render::SceneInstance>& scene, const render::SceneInstance& inst, bool hidden, const MeleeModels* story_models,
                        const formats::Model* fallback, const std::string& type);

}
