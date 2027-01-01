#include "omc/app/touch_reach.hpp"

#include <cstdlib>

#include "omc/app/mission_overlay.hpp"
#include "omc/app/mission_view.hpp"
#include "omc/campaign/dialog_system.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/platform/touch_input.hpp"

namespace omc::app {

bool touch_live() { return omc::platform::touch_mode_on() && omc::platform::touch_source_present(); }

bool touch_room_old() {
    static const bool old = std::getenv("OMC_TOUCH_ROOM_OLD") != nullptr;
    return old;
}

bool touch_tips_old() {
    static const bool old = std::getenv("OMC_TOUCH_TIPS_OLD") != nullptr;
    return old || !touch_live();
}

bool touch_lists_old() {
    static const bool old = std::getenv("OMC_TOUCH_LISTS_OLD") != nullptr;
    return old || !touch_live();
}

bool touch_guard_old() {
    static const bool old = std::getenv("OMC_TOUCH_GUARD_OLD") != nullptr;
    return old || !touch_live();
}

bool talk_escape_old() {
    static const bool old = std::getenv("OMC_TALK_ESCAPE_OLD") != nullptr;
    return old;
}

void hear_skips(MissionHooks& hooks, const std::shared_ptr<MissionMatch>& match) {
    const std::weak_ptr<MissionMatch> weak = match;
    hooks.skippable = [weak] {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        return live && live->script().skippable() && !campaign::native_switch("OMC_SKIP_OPEN_VIEW_OLD");
    };
    hooks.talk_by_line = [weak] {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        return live && live->script().talk_by_line() && !talk_escape_old();
    };
}

bool touch_room_back_old() {
    static const bool old = std::getenv("OMC_TOUCH_ROOM_BACK_OLD") != nullptr;
    return old;
}

bool bar_toggle_old() {
    static const bool kOld = std::getenv("OMC_BAR_TOGGLE_OLD") != nullptr;
    return kOld;
}

bool touch_cover_old() {
    static const bool old = std::getenv("OMC_TOUCH_COVER_OLD") != nullptr;
    return old || !touch_live();
}

float touch_reach(std::uint32_t view_h) {
    static const bool old = std::getenv("OMC_TOUCH_REACH_OLD") != nullptr;
    return old || !touch_live() ? 0.0f : 0.5f * float(omc::platform::finger_px(float(view_h)));
}

float touch_reach_of(const ui::Rect& r, float reach) {
    static const bool old = std::getenv("OMC_TOUCH_LEAST_OLD") != nullptr;
    constexpr float kLeastOfFinger = 14.0f / 9.0f;
    return old || reach <= 0.0f ? reach : std::max(reach, reach * kLeastOfFinger - std::min(r.w, r.h));
}

bool touch_bar_share_old() {
    static const bool old = std::getenv("OMC_TOUCH_BAR_SHARE_OLD") != nullptr;
    return old || !touch_live();
}

void share_row(std::vector<ui::Rect>& row, float least) {
    const std::vector<ui::Rect> drawn = row;
    std::vector<float> at;
    for (std::size_t i = 0; i + 1 < row.size(); ++i) at.push_back(0.5f * (row[i].x + row[i].w + row[i + 1].x));
    const auto wide = [&](std::size_t i) {
        const float from = i == 0 ? std::min(drawn[i].x, drawn[i].x + drawn[i].w - least) : at[i - 1];
        const float to = i + 1 == drawn.size() ? std::max(drawn[i].x + drawn[i].w, drawn[i].x + least) : at[i];
        return to - from;
    };
    constexpr int kRounds = 32;
    for (int round = 0; round < kRounds; ++round)
        for (std::size_t i = 0; i < at.size(); ++i) {
            const float a = std::min(wide(i), least), b = std::min(wide(i + 1), least);
            at[i] = std::clamp(at[i] + 0.5f * (b - a), drawn[i].x + drawn[i].w, std::max(drawn[i].x + drawn[i].w, drawn[i + 1].x));
        }
    for (std::size_t i = 0; i < at.size(); ++i) {
        row[i].w = at[i] - row[i].x;
        row[i + 1].w += row[i + 1].x - at[i];
        row[i + 1].x = at[i];
    }
}

bool room_bar_tips_old() {
    static const bool old = std::getenv("OMC_ROOM_BAR_TIPS_OLD") != nullptr;
    return old;
}

void RoomTouch::note(const MissionInput& in) {
    std::int32_t item = 0;
    if (in.kind == MissionInputKind::DialogControl) {
        campaign::DialogInput d;
        if (!campaign::decode_dialog_input(std::int32_t(in.id), in.value, in.text, d) || d.type != campaign::DialogEventType::Clicked) return;
        item = d.item;
    } else if (in.kind != MissionInputKind::StoryPanel && in.kind != MissionInputKind::UnitClick && in.kind != MissionInputKind::PlanetSelect &&
               in.kind != MissionInputKind::PlanetCancel && in.kind != MissionInputKind::PlanetContact && in.kind != MissionInputKind::PlanetLaunch) {
        return;
    }
    act_ms = now_ms;
    act_item = item;
}

bool RoomTouch::acted() const {
    return !touch_guard_old() && now_ms - act_ms < omc::platform::touch_limits(omc::platform::touch_layout()).double_tap_ms;
}

}
