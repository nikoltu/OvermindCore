#pragma once

#include <cstdint>
#include <deque>
#include <vector>

#include "omc/platform/touch_gestures.hpp"
#include "omc/platform/touch_input.hpp"

namespace omc::sim {
class World;
}

namespace omc::app {

bool touch_board_old();
bool touch_can_board(const sim::World& world, std::uint32_t unit, std::uint32_t transport);

enum TouchPlace : unsigned {
    kTouchMenu = 1u << 0,
    kTouchMinimap = 1u << 1,
    kTouchConsole = 1u << 2,
    kTouchOwnUnit = 1u << 3,
    kTouchField = 1u << 4,
    kTouchUsable = 1u << 5,
    kTouchTargetUnit = 1u << 6,
    kTouchOther = 1u << 7,
    kTouchTip = 1u << 8,
    kTouchTab = 1u << 9,
    kTouchPane = 1u << 10,
    kTouchAuto = 1u << 11,
    kTouchPanel = kTouchMenu | kTouchMinimap | kTouchConsole | kTouchTip | kTouchTab | kTouchPane | kTouchAuto,
    kTouchUnit = kTouchOwnUnit | kTouchUsable | kTouchTargetUnit | kTouchOther,
    kTouchWorld = kTouchUnit | kTouchField,
    kTouchOrderable = kTouchField | kTouchUsable | kTouchTargetUnit,
    kTouchAnywhere = 0xfffu
};

enum TouchAim : unsigned {
    kTouchNoAim = 1u << 0,
    kTouchTarget = 1u << 1,
    kTouchPing = 1u << 2,
    kTouchPlacing = 1u << 3,
    kTouchFiring = kTouchTarget | kTouchPing,
    kTouchArmed = kTouchFiring | kTouchPlacing,
    kTouchAnyAim = 0xffu
};

enum class TouchTrigger {
    Tap, DoubleTap, TwoFingerTap, Hold, HoldEnd, Drag, HoldDrag, PenButtonTap, PenButtonDrag, TwoFingerPan, Pinch, PenHover
};
enum class TouchAct {
    Nothing, LeftClick, RightClick, SelectType, HeldClick, PlaceGhost, ClearSelection, CancelCommand,
    LeftDrag, RightDrag, AimDrag, GhostDrag, Point, PanCamera, ZoomCamera
};

struct TouchRule {
    TouchTrigger trigger;
    unsigned place;
    unsigned aim;
    bool needs_units;
    TouchAct act;
};

const std::vector<TouchRule>& touch_rules(omc::platform::TouchLayout layout);
const char* touch_layout_help(omc::platform::TouchLayout layout);

inline constexpr std::uint32_t kTouchNoUnit = 0xffffffffu;

struct TouchScene {
    virtual ~TouchScene() = default;
    virtual TouchPlace place_at(float x, float y) = 0;
    virtual TouchAim aim() = 0;
    virtual bool units_selected() = 0;
    virtual std::uint32_t unit_at(float x, float y) = 0;
    virtual std::uint32_t nearest_unit(float x, float y, float reach) = 0;
    virtual bool unit_point(std::uint32_t id, float& x, float& y) = 0;
    virtual void order_point(std::uint32_t id, float& x, float& y) = 0;
    virtual bool to_ground(float x, float y, float& wx, float& wy) = 0;
    virtual bool to_screen(float wx, float wy, float& x, float& y) = 0;
};

TouchAct touch_act(omc::platform::TouchLayout layout, TouchTrigger trigger, float x, float y, TouchScene& scene);

struct TouchTick {
    double now_ms = 0;
    float view_w = 0, view_h = 0;
    float px_per_dp = 0;
    float pick_dp = 0;
    omc::platform::TouchLayout layout = omc::platform::TouchLayout::DoubleTap;
};

struct TouchMouse {
    float x = 0, y = 0;
    float dx = 0, dy = 0;
    float wheel = 0;
    float edge_x = 0, edge_y = 0;
    bool left_down = false, left_pressed = false, left_released = false;
    bool right_down = false, right_pressed = false, right_released = false;
    bool same_type = false;
    bool clear_selection = false, cancel_command = false;

    bool left_active() const { return left_down || left_pressed || left_released; }
};

inline constexpr float kTouchNowhere = -100000.0f;
inline constexpr float kTouchZoomStep = 1.4f;
inline constexpr int kTouchZoomBacklog = 5;
inline constexpr float kTouchGhostLiftDp = 56.0f;
inline constexpr float kTouchGhostReachDp = 48.0f;
inline constexpr float kTouchEdgeDp = 44.0f;
inline constexpr double kTouchEdgeRampMs = 200.0;

class TouchControls {
public:
    void add(const std::vector<omc::platform::Gesture>& gestures, float scale_x, float scale_y);
    TouchMouse next(TouchScene& scene, const TouchTick& tick);
    void reset();
    bool idle() const {
        return gestures_.empty() && !release_ && drag_ == TouchAct::Nothing && !left_ && !right_ && zoom_owed_ == 0 && !held_;
    }

private:
    struct Spot {
        float x = 0, y = 0;
        std::uint32_t unit = kTouchNoUnit;
    };

    TouchMouse mouse() const;
    TouchMouse press(TouchAct act, float x, float y, bool keep);
    TouchMouse release();
    void park();
    Spot spot(const omc::platform::Gesture& g, float x, float y, TouchScene& scene) const;
    Spot moved(const Spot& s, TouchScene& scene) const;
    TouchAct act(TouchTrigger trigger, float x, float y, TouchScene& scene) const;
    bool click(TouchAct what, const Spot& s, TouchScene& scene, TouchMouse& out);
    bool twice(const omc::platform::Gesture& g, TouchScene& scene, TouchMouse& out);
    void set_ghost(float x, float y, TouchScene& scene);
    void scroll(TouchMouse& m, double ms);

    TouchTick tick_;
    std::deque<omc::platform::Gesture> gestures_;
    bool release_ = false;
    TouchAct drag_ = TouchAct::Nothing;
    bool left_ = false, right_ = false, same_type_ = false;
    float x_ = kTouchNowhere, y_ = kTouchNowhere;
    float finger_x_ = 0, finger_y_ = 0, lift_ = 0;
    bool scrolls_ = false;
    double edge_ms_ = 0;
    bool held_ = false, held_wait_ = false;
    Spot held_at_;
    double held_ms_ = 0;
    bool ghost_ = false;
    float ghost_x_ = 0, ghost_y_ = 0;
    float pan_x_ = 0, pan_y_ = 0;
    float zoom_ = 1.0f;
    int zoom_owed_ = 0;
};

}
