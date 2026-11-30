#include "omc/platform/touch_gestures.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace omc::platform {

TouchGestures::TouchGestures(const TouchConfig& cfg) : cfg_(cfg) {}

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

void TouchGestures::enter_multi() {
    if (mode_ == Mode::Dragging) {
        cur_.left = false;
        push();
    }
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
            (cfg_.palm_major_px > 0.0f && ev.contact_major >= cfg_.palm_major_px)) {
            palms_[ev.id] = true;
            return;
        }
        if (fingers_.size() >= 2) {
            palms_[ev.id] = true;
            return;
        }
        fingers_[ev.id] = {ev.x, ev.y};
        if (fingers_.size() == 1 && mode_ == Mode::Idle) {
            mode_ = Mode::Pending;
            primary_ = ev.id;
            start_x_ = ev.x;
            start_y_ = ev.y;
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
        it->second = {ev.x, ev.y};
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
    fingers_.erase(it);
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
    }
    if (fingers_.empty()) all_up();
}

void TouchGestures::pen_event(const PointerEvent& ev) {
    switch (ev.action) {
        case PointerAction::HoverMove:
            pen_in_range_ = true;
            cur_.x = ev.x;
            cur_.y = ev.y;
            break;
        case PointerAction::HoverExit:
            pen_in_range_ = false;
            break;
        case PointerAction::Down:
            pen_in_range_ = true;
            if (mode_ == Mode::Pending) {
                mode_ = Mode::Idle;
                fingers_.clear();
            } else if (mode_ != Mode::Idle) {
                all_up();
                fingers_.clear();
            }
            mode_ = Mode::PenDown;
            cur_.x = ev.x;
            cur_.y = ev.y;
            push();
            (ev.pen_button ? cur_.right : cur_.left) = true;
            push();
            break;
        case PointerAction::Move:
            cur_.x = ev.x;
            cur_.y = ev.y;
            break;
        case PointerAction::Up:
        case PointerAction::Cancel:
            cur_.left = false;
            cur_.right = false;
            push();
            rest(cur_.x, cur_.y);
            mode_ = Mode::Idle;
            break;
    }
}

void TouchGestures::feed(const PointerEvent& ev, double now_ms) {
    if (ev.tool == PointerTool::Pen) {
        pen_event(ev);
        return;
    }
    const Mode before = mode_;
    finger_event(ev);
    if (mode_ == Mode::Pending && before != Mode::Pending) start_ms_ = now_ms;
}

TouchFrame TouchGestures::next_frame(double now_ms) {
    if (mode_ == Mode::Pending && now_ms - start_ms_ >= cfg_.long_press_ms) {
        mode_ = Mode::HeldRight;
        cur_.x = start_x_;
        cur_.y = start_y_;
        push();
        cur_.right = true;
        push();
        cur_.right = false;
        push();
    }
    if (mode_ == Mode::Multi) update_multi();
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
