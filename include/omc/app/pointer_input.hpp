#pragma once

#include <cmath>
#include <cstdint>
#include "omc/app/touch_keys.hpp"

namespace omc::app {

struct PointerInput {
    enum class CursorState {
        Normal,
        TargetNormal, TargetAllied, TargetEnemy, TargetInvalid,
        SelectNormal, SelectAllied, SelectEnemy,
        EdgeScrollTop, EdgeScrollBottom, EdgeScrollLeft, EdgeScrollRight,
        EdgeScrollTopLeft, EdgeScrollTopRight, EdgeScrollBottomLeft, EdgeScrollBottomRight,
    };
    struct EdgeKeys {
        bool train = false, build = false, hold = false, stop = false, patrol = false;
    };

    CursorState cursor = CursorState::Normal;
    std::uint32_t hover_unit = 0xFFFFFFFFu;

    bool dragging = false;
    float drag_x0 = 0, drag_y0 = 0;
    bool minimap_drag = false;
    bool minimap_rdrag = false;

    double last_click_ms = -1e9;
    float last_click_x = -1e9f, last_click_y = -1e9f;
    bool select_click = false;
    bool select_rules_672 = true;

    EdgeKeys prev_keys;
    bool repeats_old = false;

    bool touch_on = false, touch_box = false;
    float touch_box_x = 0.0f, touch_box_y = 0.0f;
    bool touch_held = false, touch_covered = false, touch_plus = false;
    TouchKeys touch_keys;

    void begin_drag(float x, float y) {
        dragging = true;
        drag_x0 = x;
        drag_y0 = y;
    }
    bool dragged_to(float x, float y) const { return std::fabs(x - drag_x0) >= 6.0f || std::fabs(y - drag_y0) >= 6.0f; }
    bool second_click(double now_ms, double within_ms, float x, float y) const {
        return now_ms - last_click_ms <= within_ms && std::fabs(x - last_click_x) <= 6.0f &&
               std::fabs(y - last_click_y) <= 6.0f;
    }
    void keep_click(double now_ms, float x, float y) {
        last_click_ms = now_ms;
        last_click_x = x;
        last_click_y = y;
    }
    void forget_click() { last_click_ms = -1e9; }
};

}
