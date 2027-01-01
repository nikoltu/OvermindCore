#include "omc/app/touch_controls.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace omc::app {

using omc::platform::Gesture;
using omc::platform::GestureKind;
using omc::platform::TouchLayout;

namespace {

using T = TouchTrigger;
using A = TouchAct;
using Rules = std::vector<TouchRule>;

Rules with_common(Rules rules) {
    static const Rules common = {
        {T::DoubleTap, kTouchOwnUnit, kTouchNoAim, false, A::SelectType},

        {T::Tap, kTouchMinimap, kTouchPlacing, false, A::RightClick},
        {T::Tap, kTouchPanel, kTouchAnyAim, false, A::LeftClick},
        {T::Tap, kTouchWorld, kTouchFiring, false, A::LeftClick},
        {T::Tap, kTouchWorld, kTouchPlacing, false, A::PlaceGhost},
        {T::Tap, kTouchWorld, kTouchNoAim, false, A::LeftClick},
        {T::HoldEnd, kTouchMinimap, kTouchPlacing, false, A::RightClick},
        {T::HoldEnd, kTouchTip | kTouchAuto, kTouchAnyAim, false, A::Nothing},
        {T::HoldEnd, kTouchTab, kTouchAnyAim, false, A::RightClick},
        {T::HoldEnd, kTouchPane, kTouchAnyAim, false, A::SelectType},
        {T::HoldEnd, kTouchPanel, kTouchAnyAim, false, A::LeftClick},
        {T::HoldEnd, kTouchWorld, kTouchFiring, false, A::LeftClick},
        {T::HoldEnd, kTouchWorld, kTouchPlacing, false, A::PlaceGhost},
        {T::TwoFingerTap, kTouchAnywhere, kTouchArmed, false, A::CancelCommand},
        {T::TwoFingerTap, kTouchAuto, kTouchAnyAim, false, A::RightClick},

        {T::Hold, kTouchWorld, kTouchPlacing, false, A::Nothing},
        {T::Hold, kTouchAnywhere, kTouchAnyAim, false, A::Point},

        {T::Drag, kTouchMinimap, kTouchNoAim, false, A::LeftDrag},
        {T::Drag, kTouchMinimap, kTouchArmed, false, A::RightDrag},
        {T::Drag, kTouchWorld, kTouchFiring, false, A::AimDrag},
        {T::Drag, kTouchWorld, kTouchPlacing, false, A::GhostDrag},
        {T::HoldDrag, kTouchMinimap, kTouchNoAim, false, A::LeftDrag},
        {T::HoldDrag, kTouchMinimap, kTouchArmed, false, A::RightDrag},
        {T::HoldDrag, kTouchWorld, kTouchFiring, false, A::AimDrag},
        {T::HoldDrag, kTouchWorld, kTouchPlacing, false, A::GhostDrag},

        {T::PenHover, kTouchAnywhere, kTouchAnyAim, false, A::Point},
        {T::PenButtonTap, kTouchAnywhere, kTouchAnyAim, false, A::RightClick},
        {T::PenButtonDrag, kTouchAnywhere, kTouchAnyAim, false, A::PanCamera},
        {T::TwoFingerPan, kTouchAnywhere, kTouchAnyAim, false, A::PanCamera},
        {T::Pinch, kTouchAnywhere, kTouchAnyAim, false, A::ZoomCamera},
    };
    rules.insert(rules.end(), common.begin(), common.end());
    return rules;
}

}

bool touch_board_old() {
    static const bool old = std::getenv("OMC_TOUCH_BOARD_OLD") != nullptr;
    return old;
}

const std::vector<TouchRule>& touch_rules(TouchLayout layout) {
    static const Rules double_tap = with_common({
        {T::DoubleTap, kTouchOrderable, kTouchNoAim, true, A::RightClick},
        {T::Tap, touch_board_old() ? unsigned(kTouchTargetUnit) : unsigned(kTouchTargetUnit | kTouchUsable), kTouchNoAim, true, A::HeldClick},
        {T::HoldEnd, kTouchField, kTouchNoAim, false, A::ClearSelection},
        {T::HoldEnd, kTouchUnit, kTouchNoAim, false, A::LeftClick},
        {T::Drag, kTouchWorld, kTouchNoAim, false, A::PanCamera},
        {T::HoldDrag, kTouchWorld, kTouchNoAim, false, A::LeftDrag},
    });
    static const Rules classic = with_common({
        {T::Hold, kTouchOrderable, kTouchNoAim, true, A::RightClick},
        {T::Hold, kTouchWorld, kTouchNoAim, false, A::LeftClick},
        {T::Drag, kTouchWorld, kTouchNoAim, false, A::LeftDrag},
    });
    static const Rules smart = with_common({
        {T::Tap, kTouchOrderable, kTouchNoAim, true, A::RightClick},
        {T::HoldEnd, kTouchField, kTouchNoAim, false, A::ClearSelection},
        {T::HoldEnd, kTouchUnit, kTouchNoAim, false, A::LeftClick},
        {T::Drag, kTouchWorld, kTouchNoAim, false, A::PanCamera},
        {T::HoldDrag, kTouchWorld, kTouchNoAim, false, A::LeftDrag},
    });
    return layout == TouchLayout::Classic ? classic : layout == TouchLayout::Smart ? smart : double_tap;
}

const char* touch_layout_help(TouchLayout layout) {
    switch (layout) {
        case TouchLayout::Classic: return "Tap selects. Double tap takes all units of that kind. Hold gives the order. Drag draws a box. The plus button queues orders and adds to the selection. Two fingers on a command button let its ability work by itself or stop it.";
        case TouchLayout::Smart: return "Tap gives the order or selects. Double tap takes all units of that kind. Hold clears the selection, hold and drag draws a box. The plus button queues orders and adds to the selection. Two fingers on a command button let its ability work by itself or stop it.";
        default: return "Tap selects. Double tap gives the order, or takes all units of that kind. Hold clears the selection, hold and drag draws a box. The plus button queues orders and adds to the selection. Two fingers on a command button let its ability work by itself or stop it.";
    }
}

TouchAct touch_act(TouchLayout layout, TouchTrigger trigger, float x, float y, TouchScene& scene) {
    unsigned place = 0;
    for (const TouchRule& r : touch_rules(layout)) {
        if (r.trigger != trigger) continue;
        if (r.place != kTouchAnywhere) {
            if (!place) place = scene.place_at(x, y);
            if (!(r.place & place)) continue;
        }
        if ((r.aim & scene.aim()) && (!r.needs_units || scene.units_selected())) return r.act;
    }
    return TouchAct::Nothing;
}

void TouchControls::add(const std::vector<Gesture>& gestures, float scale_x, float scale_y) {
    for (Gesture g : gestures) {
        g.x *= scale_x;
        g.x0 *= scale_x;
        g.dx *= scale_x;
        g.y *= scale_y;
        g.y0 *= scale_y;
        g.dy *= scale_y;
        gestures_.push_back(g);
    }
}

void TouchControls::reset() {
    const TouchTick tick = tick_;
    *this = TouchControls{};
    tick_ = tick;
}

void TouchControls::park() { x_ = y_ = kTouchNowhere; }

TouchMouse TouchControls::mouse() const {
    TouchMouse m;
    m.x = x_;
    m.y = y_;
    m.left_down = left_;
    m.right_down = right_;
    return m;
}

TouchMouse TouchControls::press(TouchAct what, float x, float y, bool keep) {
    x_ = x;
    y_ = y;
    same_type_ = what == TouchAct::SelectType;
    right_ = what == TouchAct::RightClick || what == TouchAct::RightDrag;
    left_ = !right_;
    release_ = !keep;
    TouchMouse m = mouse();
    m.left_pressed = left_;
    m.right_pressed = right_;
    m.same_type = same_type_;
    return m;
}

TouchMouse TouchControls::release() {
    TouchMouse m = mouse();
    m.left_released = left_;
    m.right_released = right_;
    m.left_down = m.right_down = false;
    m.same_type = same_type_;
    left_ = right_ = same_type_ = release_ = false;
    park();
    return m;
}

TouchAct TouchControls::act(TouchTrigger trigger, float x, float y, TouchScene& scene) const {
    return touch_act(tick_.layout, trigger, x, y, scene);
}

TouchControls::Spot TouchControls::spot(const Gesture& g, float x, float y, TouchScene& scene) const {
    Spot s{x, y, kTouchNoUnit};
    const TouchPlace place = scene.place_at(x, y);
    if (place & kTouchUnit) {
        s.unit = scene.unit_at(x, y);
    } else if (place == kTouchField && !g.pen && scene.aim() == kTouchNoAim && tick_.pick_dp > 0.0f) {
        const std::uint32_t id = scene.nearest_unit(x, y, tick_.pick_dp * tick_.px_per_dp);
        if (id != kTouchNoUnit && scene.unit_point(id, s.x, s.y)) s.unit = id;
    }
    return s;
}

TouchControls::Spot TouchControls::moved(const Spot& s, TouchScene& scene) const {
    Spot at = s;
    if (s.unit != kTouchNoUnit && scene.unit_at(s.x, s.y) != s.unit) scene.unit_point(s.unit, at.x, at.y);
    return at;
}

void TouchControls::set_ghost(float x, float y, TouchScene& scene) {
    float wx = 0, wy = 0;
    ghost_ = (scene.place_at(x, y) & kTouchWorld) && scene.to_ground(x, y, wx, wy);
    ghost_x_ = wx;
    ghost_y_ = wy;
}

bool TouchControls::click(TouchAct what, const Spot& s, TouchScene& scene, TouchMouse& out) {
    switch (what) {
        case TouchAct::LeftClick:
        case TouchAct::RightClick:
        case TouchAct::SelectType: {
            float x = s.x, y = s.y;
            if (what == TouchAct::RightClick && s.unit != kTouchNoUnit) scene.order_point(s.unit, x, y);
            out = press(what, x, y, false);
            return true;
        }
        case TouchAct::ClearSelection:
        case TouchAct::CancelCommand:
            out = mouse();
            out.clear_selection = what == TouchAct::ClearSelection;
            out.cancel_command = what == TouchAct::CancelCommand;
            return true;
        case TouchAct::HeldClick:
            held_ = true;
            held_wait_ = false;
            held_at_ = s;
            return false;
        case TouchAct::PlaceGhost: {
            float gx = 0, gy = 0;
            if (ghost_ && scene.to_screen(ghost_x_, ghost_y_, gx, gy) &&
                std::hypot(s.x - gx, s.y - gy) <= kTouchGhostReachDp * tick_.px_per_dp && (scene.place_at(gx, gy) & kTouchWorld)) {
                out = press(TouchAct::LeftClick, gx, gy, false);
                return true;
            }
            set_ghost(s.x, s.y, scene);
            return false;
        }
        default:
            return false;
    }
}

bool TouchControls::twice(const Gesture& g, TouchScene& scene, TouchMouse& out) {
    if (!(scene.place_at(g.x, g.y) & kTouchWorld)) return false;
    const Spot first = held_ ? moved(held_at_, scene) : spot(g, g.x0, g.y0, scene);
    const Spot second = spot(g, g.x, g.y, scene);
    const TouchAct at_first = act(TouchTrigger::DoubleTap, first.x, first.y, scene);
    const TouchAct at_second = act(TouchTrigger::DoubleTap, second.x, second.y, scene);
    if (at_second == TouchAct::SelectType) return click(at_second, second, scene, out);
    if (at_first == TouchAct::SelectType) return click(at_first, first, scene, out);
    if (held_ && at_first != TouchAct::Nothing && !(scene.place_at(second.x, second.y) & kTouchTargetUnit)) return click(at_first, first, scene, out);
    return click(at_second, second, scene, out);
}

void TouchControls::scroll(TouchMouse& m, double ms) {
    const float zone = kTouchEdgeDp * tick_.px_per_dp;
    int x = 0, y = 0;
    if (scrolls_ && drag_ != TouchAct::Nothing && tick_.view_w > 2.0f * zone && tick_.view_h > 2.0f * zone) {
        x = finger_x_ < zone ? -1 : finger_x_ >= tick_.view_w - zone ? 1 : 0;
        y = finger_y_ < zone ? 1 : finger_y_ >= tick_.view_h - zone ? -1 : 0;
    }
    if (!x && !y) {
        edge_ms_ = 0;
        return;
    }
    edge_ms_ += ms;
    const float speed = float(std::min(1.0, edge_ms_ / kTouchEdgeRampMs) * ms / 1000.0);
    m.edge_x = float(x) * speed;
    m.edge_y = float(y) * speed;
}

TouchMouse TouchControls::next(TouchScene& scene, const TouchTick& tick) {
    if (tick_.now_ms > 0.0 && tick.layout != tick_.layout) reset();
    const double ms = tick_.now_ms > 0.0 ? std::clamp(tick.now_ms - tick_.now_ms, 0.0, 100.0) : 0.0;
    tick_ = tick;
    if (release_) return release();
    const bool placing = scene.aim() == kTouchPlacing;
    if (!placing && ghost_) {
        ghost_ = false;
        if (drag_ == TouchAct::Nothing) park();
    }
    if ((drag_ == TouchAct::GhostDrag && !placing) || (drag_ == TouchAct::AimDrag && !(scene.aim() & kTouchFiring))) {
        drag_ = TouchAct::Nothing;
        park();
    }
    float dx = 0, dy = 0;
    bool stop = false;
    TouchMouse out;
    while (!stop) {
        const bool camera = dx != 0.0f || dy != 0.0f || zoom_owed_ != 0;
        if (held_) {
            const GestureKind k = gestures_.empty() ? GestureKind::Hover : gestures_.front().kind;
            const bool hover = k == GestureKind::Hover || k == GestureKind::HoverEnd;
            const bool second = k == GestureKind::DoubleTap || (k == GestureKind::Press && gestures_.front().again) ||
                                (k == GestureKind::LongPress && held_wait_);
            const bool over = gestures_.empty() && !held_wait_ && tick_.now_ms - held_ms_ > omc::platform::touch_limits(tick_.layout).double_tap_ms;
            if (over || (!hover && !second)) {
                held_ = false;
                const Spot s = moved(held_at_, scene);
                if (scene.aim() == kTouchNoAim) return press(TouchAct::LeftClick, s.x, s.y, false);
            }
        }
        if (gestures_.empty()) break;
        const Gesture g = gestures_.front();
        const bool moves_camera = g.kind == GestureKind::DragMove || g.kind == GestureKind::PanMove || g.kind == GestureKind::PinchMove;
        if (camera && !moves_camera) break;
        gestures_.pop_front();
        switch (g.kind) {
            case GestureKind::Press:
                if (held_) held_wait_ = true;
                break;
            case GestureKind::PressCancel:
                drag_ = TouchAct::Nothing;
                park();
                break;
            case GestureKind::Tap:
            case GestureKind::DoubleTap: {
                const bool two = g.kind == GestureKind::DoubleTap && twice(g, scene, out);
                held_ = false;
                drag_ = TouchAct::Nothing;
                if (two) return out;
                const Spot s = spot(g, g.x, g.y, scene);
                held_ms_ = g.ms;
                if (click(act(g.button ? TouchTrigger::PenButtonTap : TouchTrigger::Tap, s.x, s.y, scene), s, scene, out)) return out;
                park();
                break;
            }
            case GestureKind::TwoFingerTap:
                if (click(act(TouchTrigger::TwoFingerTap, g.x, g.y, scene), Spot{g.x, g.y, kTouchNoUnit}, scene, out)) return out;
                break;
            case GestureKind::LongPress: {
                const Spot s = spot(g, g.x, g.y, scene);
                const TouchAct what = act(TouchTrigger::Hold, s.x, s.y, scene);
                if (click(what, s, scene, out)) return out;
                if (what == TouchAct::Point) {
                    x_ = g.x;
                    y_ = g.y;
                }
                break;
            }
            case GestureKind::LongPressEnd: {
                park();
                const Spot s = spot(g, g.x, g.y, scene);
                if (click(act(TouchTrigger::HoldEnd, s.x, s.y, scene), s, scene, out)) return out;
                break;
            }
            case GestureKind::DragStart: {
                park();
                edge_ms_ = 0;
                drag_ = act(g.button ? TouchTrigger::PenButtonDrag : g.held ? TouchTrigger::HoldDrag : TouchTrigger::Drag, g.x0, g.y0, scene);
                scrolls_ = (drag_ == TouchAct::LeftDrag && (scene.place_at(g.x0, g.y0) & kTouchWorld)) || drag_ == TouchAct::AimDrag ||
                           drag_ == TouchAct::GhostDrag;
                lift_ = drag_ == TouchAct::GhostDrag && !g.pen ? kTouchGhostLiftDp * tick_.px_per_dp : 0.0f;
                finger_x_ = pan_x_ = g.x;
                finger_y_ = pan_y_ = g.y;
                const bool button = drag_ == TouchAct::LeftDrag || drag_ == TouchAct::RightDrag;
                if (button) out = press(drag_, g.x0, g.y0, true);
                if (button || drag_ == TouchAct::AimDrag || drag_ == TouchAct::GhostDrag) {
                    x_ = g.x;
                    y_ = g.y - lift_;
                }
                if (button) return out;
                break;
            }
            case GestureKind::DragMove:
            case GestureKind::DragEnd:
            case GestureKind::DragCancel: {
                const TouchAct was = drag_;
                if (was == TouchAct::PanCamera) {
                    dx += g.x - pan_x_;
                    dy += g.y - pan_y_;
                    pan_x_ = g.x;
                    pan_y_ = g.y;
                } else if (was != TouchAct::Nothing) {
                    finger_x_ = g.x;
                    finger_y_ = g.y;
                    x_ = g.x;
                    y_ = g.y - lift_;
                }
                if (g.kind == GestureKind::DragMove) break;
                drag_ = TouchAct::Nothing;
                if (g.kind == GestureKind::DragEnd) {
                    if (left_ || right_) return release();
                    if (was == TouchAct::AimDrag && (scene.place_at(x_, y_) & kTouchWorld)) return press(TouchAct::LeftClick, x_, y_, false);
                    if (was == TouchAct::GhostDrag) set_ghost(x_, y_, scene);
                }
                stop = left_ || right_;
                left_ = right_ = false;
                park();
                break;
            }
            case GestureKind::Hover:
                if (scene.aim() == kTouchPlacing) {
                    set_ghost(g.x, g.y, scene);
                }
                if (!ghost_ && act(TouchTrigger::PenHover, g.x, g.y, scene) == TouchAct::Point) {
                    x_ = g.x;
                    y_ = g.y;
                }
                break;
            case GestureKind::HoverEnd:
                park();
                break;
            case GestureKind::PanMove:
                if (act(TouchTrigger::TwoFingerPan, g.x, g.y, scene) == TouchAct::PanCamera) {
                    dx += g.dx;
                    dy += g.dy;
                }
                break;
            case GestureKind::PinchMove:
                if (act(TouchTrigger::Pinch, g.x, g.y, scene) != TouchAct::ZoomCamera) break;
                zoom_ *= g.scale;
                for (; zoom_ >= kTouchZoomStep; zoom_ /= kTouchZoomStep) ++zoom_owed_;
                for (; zoom_ * kTouchZoomStep <= 1.0f; zoom_ *= kTouchZoomStep) --zoom_owed_;
                zoom_owed_ = std::clamp(zoom_owed_, -kTouchZoomBacklog, kTouchZoomBacklog);
                break;
            case GestureKind::PinchStart:
            case GestureKind::PinchEnd:
                zoom_ = 1.0f;
                break;
            case GestureKind::PanStart:
            case GestureKind::PanEnd:
                break;
        }
    }
    if (ghost_ && drag_ == TouchAct::Nothing && !scene.to_screen(ghost_x_, ghost_y_, x_, y_)) park();
    TouchMouse m = mouse();
    m.dx = dx;
    m.dy = dy;
    if (zoom_owed_ != 0) {
        m.wheel = zoom_owed_ > 0 ? 1.0f : -1.0f;
        zoom_owed_ += zoom_owed_ > 0 ? -1 : 1;
    }
    scroll(m, ms);
    return m;
}

}
