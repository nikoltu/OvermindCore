#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "omc/app/hud_render.hpp"
#include "omc/platform/key_move.hpp"
#include "omc/platform/touch_gestures.hpp"

namespace omc::app {

struct MissionHooks;

class TouchKeys {
public:
    struct Round {
        float x = 0.0f, y = 0.0f, r = 0.0f;
        bool on(float px, float py) const { return (px - x) * (px - x) + (py - y) * (py - y) <= r * r; }
    };
    enum class Part { None, Stick, Fire, Bomb };

    bool follow(const MissionHooks& hooks, bool camera_locked, float view_w, float view_h);
    void feed(const std::vector<omc::platform::PointerEvent>& raw, float sx, float sy, const std::vector<HudRect>& closed);
    void let_go();
    std::vector<omc::platform::KeyMove> moves();
    void draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h) const;

    bool shown() const { return shown_; }
    const Round& stick() const { return stick_; }
    const Round& fire() const { return fire_; }
    const Round& bomb() const { return bomb_; }

private:
    struct Finger {
        Part part = Part::None;
        float x0 = 0.0f, y0 = 0.0f, x = 0.0f, y = 0.0f;
    };
    Part part_at(float x, float y, const std::vector<HudRect>& closed) const;
    const Finger* holding(Part part) const;

    bool shown_ = false, has_fire_ = false, has_bomb_ = false;
    float w_ = 0.0f, h_ = 0.0f;
    Round stick_, fire_, bomb_;
    std::map<int, Finger> fingers_;
    std::vector<std::string> down_;
    std::vector<omc::platform::KeyMove> taps_;
};

bool touch_keys_old();

}
