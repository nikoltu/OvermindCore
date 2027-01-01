#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

#include "omc/ui/layout.hpp"

namespace omc::app {

struct MissionInput;
struct MissionHooks;
class MissionMatch;

bool touch_live();
bool touch_room_old();
bool touch_tips_old();
bool touch_lists_old();
bool touch_guard_old();
bool touch_room_back_old();
bool talk_escape_old();
void hear_skips(MissionHooks& hooks, const std::shared_ptr<MissionMatch>& match);
bool touch_cover_old();
bool bar_toggle_old();

float touch_reach(std::uint32_t view_h);

inline float rect_gap(const ui::Rect& r, float x, float y) {
    return std::hypot(std::max({r.x - x, x - (r.x + r.w), 0.0f}), std::max({r.y - y, y - (r.y + r.h), 0.0f}));
}

float touch_reach_of(const ui::Rect& r, float reach);

template <class Hot, class Acts>
const Hot* touch_nearest(const std::vector<Hot>& hots, float x, float y, float reach, const Acts& acts) {
    const Hot* best = nullptr;
    float least = 0.0f;
    for (const Hot& h : hots) {
        const float gap = rect_gap(h.rect, x, y);
        if (reach <= 0.0f || gap > touch_reach_of(h.rect, reach) || (best && gap >= least) || !acts(h)) continue;
        best = &h;
        least = gap;
    }
    return best;
}

bool room_bar_tips_old();
bool touch_bar_share_old();
void share_row(std::vector<ui::Rect>& row, float least);

struct RoomTouch {
    struct Tap {
        float x = 0.0f, y = 0.0f;
        bool right = false;
    };
    static constexpr std::uint32_t kNothing = 0xFFFFFFFFu;

    bool on = false;
    bool click = false;
    bool echo = false;
    std::uint32_t target = kNothing;
    std::deque<Tap> taps;
    Tap held;
    bool holding = false;
    bool telling = false;
    Tap told;

    double now_ms = 0.0, act_ms = -1.0e9;
    std::int32_t act_item = 0;

    void forget() {
        on = click = holding = echo = telling = false;
        target = kNothing;
        taps.clear();
    }
    void note(const MissionInput& in);
    bool acted() const;
};

}
