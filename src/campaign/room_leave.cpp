#include "omc/campaign/mission_natives_state.hpp"
#include "omc/campaign/mission_script.hpp"

namespace omc::campaign {

void MissionScript::note_window_left() {
    const auto view = room_.cameras.find(1);
    planet_panel_.left_view = view == room_.cameras.end() ? -1 : view->second.seq;
}

bool MissionScript::leave_room_window(std::int32_t script_player) {
    constexpr int kLongestWay = 4 * script::Vm::kTicksPerSecond;
    if (native_switch("OMC_ROOM_WINDOW_LEFT_OLD")) return true;
    const auto open = [this] { return planet_panel_shown() || story_panel_shown() != StoryPanel::Count; };
    if (!native_switch("OMC_ROOM_WAY_LEFT_OLD"))
        for (int k = 0; k < kLongestWay && !open() && !question_open() && click_handler_running(0, script_player); ++k) step_to(rt_.vm().now() + 1);
    const auto camera = [this, script_player] {
        const auto it = room_.cameras.find(script_player);
        return it == room_.cameras.end() ? std::int64_t(0) : it->second.seq;
    };
    if (!open() && planet_panel_.left_view >= 0 && camera() == planet_panel_.left_view && !native_switch("OMC_ROOM_STARS_LEFT_OLD")) {
        for (int k = 0; k < kLongestWay && !question_open() && camera() == planet_panel_.left_view; ++k) step_to(rt_.vm().now() + 1);
        if (!open()) return camera() != planet_panel_.left_view;
    }
    if (!open()) return true;
    const std::int64_t before = camera();
    if (planet_panel_shown() ? !cancel_planet_panel() : !story_input(story_panel_shown(), StoryAction::Close, 0, 0)) return false;
    for (int k = 0; k < kLongestWay && !question_open(); ++k) {
        step_to(rt_.vm().now() + 1);
        if (!open() && camera() != before) return true;
    }
    return false;
}

}
