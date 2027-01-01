#include "omc/platform/touch_gestures.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>

namespace omc::platform {

static constexpr std::size_t kRawMost = 256;

TouchConfig TouchConfig::for_density(float px_per_mm, const TouchLimits& limits) {
    TouchConfig c;
    c.gestures = true;
    c.slop_px = limits.slop_mm * px_per_mm;
    c.pen_slop_px = limits.pen_slop_mm * px_per_mm;
    c.pan_slop_px = limits.pan_slops * c.slop_px;
    c.pinch_start = limits.pinch_start;
    c.double_tap_px = limits.double_tap_mm * px_per_mm;
    c.palm_major_px = limits.palm_mm * px_per_mm;
    c.long_press_ms = limits.hold_ms;
    c.tap_ms = limits.tap_ms;
    c.late_tap = limits.late_tap;
    c.pair_window_ms = limits.pair_window_ms;
    c.pair_tap_ms = limits.pair_tap_ms;
    c.double_tap_ms = limits.double_tap_ms;
    c.pen_guard_ms = limits.pen_guard_ms;
    c.pen_lost_ms = limits.pen_lost_ms;
    return c;
}

float touch_contact_scale(float device_max, float view_w, float view_h) {
    const float diagonal = std::hypot(view_w, view_h);
    return diagonal > 0.0f && device_max > 1.5f * diagonal ? diagonal / device_max : 1.0f;
}

TouchGestures::TouchGestures(const TouchConfig& cfg) : cfg_(cfg) {}

void TouchGestures::set_config(const TouchConfig& cfg, double now_ms) {
    cancel_all(now_ms);
    cfg_ = cfg;
    if (!cfg_.gestures) palms_.clear();
}

void TouchGestures::cancel_all(double now_ms) {
    now_ms_ = now_ms;
    lose_pen();
    reject_fingers();
    pen_seen_ = false;
    tap_known_ = false;
}

void TouchGestures::lose_pen() {
    if (mode_ == Mode::PenDown) drop_pen();
    if (pen_in_range_) {
        contact_pen_ = true;
        contact_button_ = false;
        emit(GestureKind::HoverEnd, cur_.x, cur_.y);
    }
    pen_in_range_ = false;
}

bool TouchGestures::is_palm(const PointerEvent& ev) const {
    if (cfg_.palm_major_px <= 0.0f || (cfg_.gestures && !pen_known_ && !cfg_.has_pen)) return false;
    return ev.contact_major * cfg_.contact_scale >= cfg_.palm_major_px;
}

std::vector<PointerEvent> TouchGestures::take_raw() {
    std::vector<PointerEvent> out;
    out.swap(raw_);
    return out;
}

std::vector<Gesture> TouchGestures::take_gestures() {
    std::vector<Gesture> out;
    out.swap(gestures_);
    return out;
}

void TouchGestures::emit(GestureKind kind, float x, float y, float dx, float dy, float scale) {
    if (!cfg_.gestures) return;
    Gesture g;
    g.kind = kind;
    g.pen = contact_pen_;
    g.button = contact_button_;
    g.x = x;
    g.y = y;
    g.x0 = start_x_;
    g.y0 = start_y_;
    g.dx = dx;
    g.dy = dy;
    g.scale = scale;
    g.ms = now_ms_;
    gestures_.push_back(g);
}

void TouchGestures::begin_contact(const PointerEvent& ev) {
    if (!cfg_.gestures) return;
    contact_pen_ = ev.tool == PointerTool::Pen;
    contact_button_ = contact_pen_ && ev.pen_button;
    primary_ = ev.id;
    start_x_ = at_x_ = ev.x;
    start_y_ = at_y_ = ev.y;
    start_ms_ = now_ms_;
    hold_ = Hold::Undecided;
    again_ = tap_known_ && !contact_button_ && tap_pen_ == contact_pen_ && start_ms_ - tap_ms_ <= cfg_.double_tap_ms &&
             std::hypot(start_x_ - tap_x_, start_y_ - tap_y_) <= cfg_.double_tap_px;
    emit(GestureKind::Press, start_x_, start_y_);
    if (!gestures_.empty()) gestures_.back().again = again_;
}

void TouchGestures::move_contact(float x, float y) {
    if (hold_ == Hold::None) return;
    at_x_ = x;
    at_y_ = y;
    if (hold_ == Hold::Moving) {
        emit(GestureKind::DragMove, x, y);
    } else if (std::hypot(x - start_x_, y - start_y_) >= (contact_pen_ ? cfg_.pen_slop_px : cfg_.slop_px)) {
        const bool held = hold_ == Hold::Held;
        hold_ = Hold::Moving;
        tap_known_ = false;
        emit(GestureKind::DragStart, x, y);
        if (!gestures_.empty()) gestures_.back().held = held;
    }
}

void TouchGestures::end_contact(float x, float y, bool cancelled) {
    if (!cancelled && (hold_ == Hold::Undecided || hold_ == Hold::Held)) move_contact(x, y);
    const Hold was = hold_;
    hold_ = Hold::None;
    if (was == Hold::Moving) {
        emit(cancelled ? GestureKind::DragCancel : GestureKind::DragEnd, x, y);
    } else if (was != Hold::None && cancelled) {
        tap_known_ = false;
        emit(GestureKind::PressCancel, x, y);
    } else if (was != Hold::None && (now_ms_ - start_ms_ > cfg_.tap_ms || (was == Hold::Held && !cfg_.late_tap))) {
        tap_known_ = false;
        emit(was == Hold::Held ? GestureKind::LongPressEnd : GestureKind::PressCancel, start_x_, start_y_);
    } else if (was != Hold::None) {
        const bool twice = again_;
        emit(twice ? GestureKind::DoubleTap : GestureKind::Tap, start_x_, start_y_);
        if (twice && !gestures_.empty()) {
            gestures_.back().x0 = tap_x_;
            gestures_.back().y0 = tap_y_;
        }
        tap_known_ = !twice && !contact_button_;
        tap_pen_ = contact_pen_;
        tap_x_ = start_x_;
        tap_y_ = start_y_;
        tap_ms_ = now_ms_;
    }
}

void TouchGestures::check_hold() {
    if (hold_ != Hold::Undecided || contact_button_ || now_ms_ - start_ms_ < cfg_.long_press_ms) return;
    hold_ = Hold::Held;
    emit(GestureKind::LongPress, start_x_, start_y_);
}

bool TouchGestures::admit(const PointerEvent& ev) {
    const PointerAction a = ev.action;
    if (ev.tool == PointerTool::Pen) {
        pen_seen_ = pen_known_ = true;
        pen_seen_ms_ = now_ms_;
        if (mode_ == Mode::PenDown) {
            if (ev.id != primary_ || a == PointerAction::HoverExit) return false;
            if (a != PointerAction::Down && a != PointerAction::HoverMove) return true;
            drop_pen();
        }
        if (a == PointerAction::HoverExit) return pen_in_range_;
        if (a != PointerAction::Down && a != PointerAction::HoverMove) return false;
        reject_fingers();
        return true;
    }
    if (a == PointerAction::HoverMove || a == PointerAction::HoverExit) return false;
    if (a == PointerAction::Down) {
        if (ev.first || fingers_.count(ev.id)) reject_fingers();
        if (ev.first) palms_.clear();
        palms_.erase(ev.id);
        if (now_ms_ - pen_seen_ms_ >= cfg_.pen_lost_ms) lose_pen();
        const bool pen_near = pen_in_range_ || mode_ == Mode::PenDown || (pen_seen_ && now_ms_ - pen_seen_ms_ < cfg_.pen_guard_ms);
        if (ev.tool == PointerTool::Palm || pen_near) {
            palms_[ev.id] = true;
            return false;
        }
        return true;
    }
    const bool grown = hold_ == Hold::Undecided && ev.id == primary_ && is_palm(ev);
    if (fingers_.count(ev.id) && (ev.tool == PointerTool::Palm || grown)) reject_fingers();
    return true;
}

void TouchGestures::reject_fingers() {
    end_pair();
    if (!contact_pen_ && hold_ != Hold::None) end_contact(at_x_, at_y_, true);
    for (const auto& f : fingers_) palms_[f.first] = true;
    fingers_.clear();
    if (mode_ == Mode::Pending) {
        mode_ = Mode::Idle;
        primary_ = -1;
    } else if (mode_ != Mode::PenDown) {
        if (mode_ == Mode::Dragging) {
            drop_press();
            mode_ = Mode::HeldRight;
        }
        all_up();
    }
}

void TouchGestures::drop_pen() {
    end_contact(at_x_, at_y_, true);
    drop_press();
    rest(cur_.x, cur_.y);
    mode_ = Mode::Idle;
    primary_ = -1;
    pen_in_range_ = false;
}

void TouchGestures::start_pair() {
    if (!cfg_.gestures) return;
    pair_tap_ = hold_ == Hold::Undecided && now_ms_ - start_ms_ <= cfg_.pair_window_ms;
    pair_ms_ = now_ms_;
    if (hold_ != Hold::None) end_contact(at_x_, at_y_, true);
    tap_known_ = false;
    contact_pen_ = contact_button_ = false;
    const Finger a = fingers_.begin()->second;
    const Finger b = std::next(fingers_.begin())->second;
    pan_x_ = (a.x + b.x) * 0.5f;
    pan_y_ = (a.y + b.y) * 0.5f;
    pinch_d_ = std::max(1.0f, std::hypot(a.x - b.x, a.y - b.y));
    pair_ = true;
    pan_on_ = pinch_on_ = false;
}

void TouchGestures::track_pair(bool may_start) {
    if (!pair_ || fingers_.size() != 2 || (!may_start && !pan_on_ && !pinch_on_)) return;
    const Finger a = fingers_.begin()->second;
    const Finger b = std::next(fingers_.begin())->second;
    const float mx = (a.x + b.x) * 0.5f, my = (a.y + b.y) * 0.5f;
    const float d = std::max(1.0f, std::hypot(a.x - b.x, a.y - b.y));
    const float shift = std::hypot(mx - pan_x_, my - pan_y_);
    if (pan_on_) {
        if (mx != pan_x_ || my != pan_y_) emit(GestureKind::PanMove, mx, my, mx - pan_x_, my - pan_y_);
        pan_x_ = mx;
        pan_y_ = my;
    } else if (pinch_on_) {
        if (d != pinch_d_) emit(GestureKind::PinchMove, mx, my, 0, 0, d / pinch_d_);
        pinch_d_ = d;
    } else if (shift > cfg_.pan_slop_px && shift > std::fabs(d - pinch_d_)) {
        pan_on_ = true;
        pan_x_ = mx;
        pan_y_ = my;
        emit(GestureKind::PanStart, mx, my);
    } else if (std::max(d / pinch_d_, pinch_d_ / d) >= cfg_.pinch_start) {
        pinch_on_ = true;
        pinch_d_ = d;
        emit(GestureKind::PinchStart, mx, my);
    }
}

void TouchGestures::end_pair() {
    if (pan_on_) emit(GestureKind::PanEnd, pan_x_, pan_y_);
    if (pinch_on_) emit(GestureKind::PinchEnd, pan_x_, pan_y_);
    pair_ = pan_on_ = pinch_on_ = false;
}

void TouchGestures::set_view(float w, float h) {
    if (view_w_ == 0.0f && view_h_ == 0.0f) {
        cur_.x = w * 0.5f;
        cur_.y = h * 0.5f;
    }
    view_w_ = w;
    view_h_ = h;
}

void TouchGestures::push() {
    queue_.push_back(cur_);
    cur_.wheel = 0;
}

void TouchGestures::rest(float x, float y) {
    if (view_w_ > 0.0f && view_h_ > 0.0f) {
        const float inset = cfg_.rest_inset_px;
        x = std::clamp(x, inset, std::max(inset, view_w_ - inset));
        y = std::clamp(y, inset, std::max(inset, view_h_ - inset));
    }
    cur_.x = x;
    cur_.y = y;
}

void TouchGestures::drop_press() {
    static const bool old = std::getenv("OMC_TOUCH_CANCEL_OLD") != nullptr;
    const float x = cur_.x, y = cur_.y;
    if (cfg_.gestures && !old) cur_.x = cur_.y = -1.0f;
    cur_.left = cur_.right = false;
    push();
    cur_.x = x;
    cur_.y = y;
}

void TouchGestures::enter_multi() {
    if (mode_ == Mode::Dragging) drop_press();
    mode_ = Mode::Multi;
    auto it = fingers_.begin();
    const Finger a = it->second;
    const Finger b = std::next(it)->second;
    multi_x_ = (a.x + b.x) * 0.5f;
    multi_y_ = (a.y + b.y) * 0.5f;
    multi_d_ = std::hypot(a.x - b.x, a.y - b.y);
    multi_panning_ = false;
}

void TouchGestures::update_multi() {
    if (fingers_.size() < 2) return;
    auto it = fingers_.begin();
    const Finger a = it->second;
    const Finger b = std::next(it)->second;
    const float mx = (a.x + b.x) * 0.5f, my = (a.y + b.y) * 0.5f;
    const float d = std::hypot(a.x - b.x, a.y - b.y);
    if (multi_d_ > 0.0f && d > 0.0f) {
        while (d / multi_d_ >= cfg_.pinch_step) {
            cur_.wheel += 1.0f;
            push();
            multi_d_ *= cfg_.pinch_step;
        }
        while (multi_d_ / d >= cfg_.pinch_step) {
            cur_.wheel -= 1.0f;
            push();
            multi_d_ /= cfg_.pinch_step;
        }
    }
    if (!multi_panning_ && std::hypot(mx - multi_x_, my - multi_y_) >= cfg_.slop_px) {
        multi_panning_ = true;
        cur_.x = mx;
        cur_.y = my;
        push();
        cur_.middle = true;
        push();
    }
    if (multi_panning_) {
        cur_.x = mx;
        cur_.y = my;
    }
}

void TouchGestures::all_up() {
    switch (mode_) {
        case Mode::Dragging:
            cur_.left = false;
            push();
            break;
        case Mode::HeldRight:
            break;
        case Mode::Multi:
            if (cur_.middle) {
                cur_.middle = false;
                push();
            }
            break;
        default:
            break;
    }
    if (mode_ != Mode::Idle) rest(cur_.x, cur_.y);
    mode_ = Mode::Idle;
    primary_ = -1;
}

void TouchGestures::finger_event(const PointerEvent& ev) {
    if (ev.action == PointerAction::Down) {
        if (pen_in_range_ || mode_ == Mode::PenDown ||
            is_palm(ev)) {
            palms_[ev.id] = true;
            return;
        }
        if (fingers_.size() >= 2) {
            pair_tap_ = false;
            palms_[ev.id] = true;
            return;
        }
        fingers_[ev.id] = {ev.x, ev.y, ev.x, ev.y};
        if (fingers_.size() == 2) start_pair();
        if (fingers_.size() == 1 && mode_ == Mode::Idle) {
            mode_ = Mode::Pending;
            primary_ = ev.id;
            start_x_ = ev.x;
            start_y_ = ev.y;
            begin_contact(ev);
        } else if (fingers_.size() == 2 && (mode_ == Mode::Pending || mode_ == Mode::Dragging)) {
            enter_multi();
        }
        return;
    }
    if (palms_.count(ev.id)) {
        if (ev.action == PointerAction::Up || ev.action == PointerAction::Cancel) palms_.erase(ev.id);
        return;
    }
    auto it = fingers_.find(ev.id);
    if (it == fingers_.end()) return;
    if (ev.action == PointerAction::Move) {
        it->second.x = ev.x;
        it->second.y = ev.y;
        if (std::hypot(ev.x - it->second.x0, ev.y - it->second.y0) >= cfg_.slop_px) pair_tap_ = false;
        if (ev.id == primary_) move_contact(ev.x, ev.y);
        if (mode_ == Mode::Pending && ev.id == primary_ &&
            std::hypot(ev.x - start_x_, ev.y - start_y_) >= cfg_.slop_px) {
            mode_ = Mode::Dragging;
            cur_.x = start_x_;
            cur_.y = start_y_;
            push();
            cur_.left = true;
            push();
            cur_.x = ev.x;
            cur_.y = ev.y;
        } else if (mode_ == Mode::Dragging && ev.id == primary_) {
            cur_.x = ev.x;
            cur_.y = ev.y;
        }
        return;
    }
    const bool cancelled = ev.action == PointerAction::Cancel;
    const float ux = cancelled ? it->second.x : ev.x, uy = cancelled ? it->second.y : ev.y;
    if (cancelled || std::hypot(ux - it->second.x0, uy - it->second.y0) >= cfg_.slop_px) pair_tap_ = false;
    track_pair(false);
    end_pair();
    if (ev.id == primary_) end_contact(ux, uy, cancelled);
    fingers_.erase(it);
    if (fingers_.empty() && pair_tap_) {
        pair_tap_ = false;
        if (now_ms_ - pair_ms_ <= cfg_.pair_tap_ms) emit(GestureKind::TwoFingerTap, start_x_, start_y_);
    }
    if (mode_ == Mode::Pending && ev.id == primary_) {
        mode_ = Mode::Idle;
        primary_ = -1;
        if (!cancelled) {
            cur_.x = start_x_;
            cur_.y = start_y_;
            push();
            cur_.left = true;
            push();
            cur_.left = false;
            push();
            rest(start_x_, start_y_);
        }
        return;
    }
    if (mode_ == Mode::Dragging && ev.id == primary_) {
        cur_.x = ux;
        cur_.y = uy;
        if (cancelled) {
            drop_press();
            mode_ = Mode::HeldRight;
        }
    }
    if (fingers_.empty()) all_up();
}

void TouchGestures::pen_event(const PointerEvent& ev) {
    switch (ev.action) {
        case PointerAction::HoverMove:
            pen_in_range_ = true;
            cur_.x = ev.x;
            cur_.y = ev.y;
            contact_pen_ = true;
            contact_button_ = ev.pen_button;
            emit(GestureKind::Hover, ev.x, ev.y);
            break;
        case PointerAction::HoverExit:
            pen_in_range_ = false;
            contact_pen_ = true;
            contact_button_ = ev.pen_button;
            emit(GestureKind::HoverEnd, ev.x, ev.y);
            break;
        case PointerAction::Down:
            if (pen_in_range_) emit(GestureKind::HoverEnd, ev.x, ev.y);
            pen_in_range_ = true;
            if (mode_ == Mode::Pending) {
                mode_ = Mode::Idle;
                fingers_.clear();
            } else if (mode_ != Mode::Idle) {
                all_up();
                fingers_.clear();
            }
            mode_ = Mode::PenDown;
            begin_contact(ev);
            cur_.x = ev.x;
            cur_.y = ev.y;
            push();
            (ev.pen_button ? cur_.right : cur_.left) = true;
            push();
            break;
        case PointerAction::Move:
            cur_.x = ev.x;
            cur_.y = ev.y;
            move_contact(ev.x, ev.y);
            break;
        case PointerAction::Up:
        case PointerAction::Cancel:
            if (cfg_.gestures) {
                const bool cancelled = ev.action == PointerAction::Cancel;
                end_contact(cancelled ? at_x_ : ev.x, cancelled ? at_y_ : ev.y, cancelled);
                pen_in_range_ = false;
                primary_ = -1;
            }
            if (ev.action == PointerAction::Cancel) {
                drop_press();
            } else {
                cur_.left = false;
                cur_.right = false;
                push();
            }
            rest(cur_.x, cur_.y);
            mode_ = Mode::Idle;
            break;
    }
}

void TouchGestures::feed(const PointerEvent& ev, double now_ms) {
    now_ms_ = now_ms;
    if (cfg_.gestures) {
        check_hold();
        if (!admit(ev)) return;
        if (raw_.size() < kRawMost || ev.action != PointerAction::Move) raw_.push_back(ev);
    }
    if (ev.tool == PointerTool::Pen) {
        pen_event(ev);
        return;
    }
    const Mode before = mode_;
    finger_event(ev);
    if (mode_ == Mode::Pending && before != Mode::Pending) start_ms_ = now_ms;
}

void TouchGestures::hold_frames() {
    mode_ = Mode::HeldRight;
    cur_.x = start_x_;
    cur_.y = start_y_;
    push();
    cur_.right = true;
    push();
    cur_.right = false;
    push();
}

TouchFrame TouchGestures::next_frame(double now_ms) {
    now_ms_ = now_ms;
    check_hold();
    if (mode_ == Mode::Pending && !cfg_.gestures && now_ms - start_ms_ >= cfg_.long_press_ms) hold_frames();
    if (mode_ == Mode::Multi) update_multi();
    track_pair(true);
    if (!queue_.empty()) {
        const TouchFrame f = queue_.front();
        queue_.pop_front();
        return f;
    }
    TouchFrame f = cur_;
    cur_.wheel = 0;
    return f;
}

}
