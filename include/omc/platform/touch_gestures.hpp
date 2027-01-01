#pragma once

#include <deque>
#include <map>
#include <vector>

namespace omc::platform {

enum class PointerAction { Down, Move, Up, Cancel, HoverMove, HoverExit };
enum class PointerTool { Finger, Pen, Palm };

struct PointerEvent {
    PointerAction action = PointerAction::Move;
    int id = 0;
    PointerTool tool = PointerTool::Finger;
    float x = 0, y = 0;
    float contact_major = 0;
    float pressure = 0;
    bool pen_button = false;
    bool first = false;
};

inline constexpr float kDpMm = 25.4f / 160.0f;

struct TouchLimits {
    float slop_mm = 10.0f * kDpMm;
    float pen_slop_mm = 4.0f * kDpMm;
    float double_tap_mm = 32.0f * kDpMm;
    float palm_mm = 96.0f * kDpMm;
    float pan_slops = 3.0f;
    float pinch_start = 1.3f;
    double hold_ms = 250.0;
    double tap_ms = 300.0;
    bool late_tap = true;
    double double_tap_ms = 250.0;
    double pair_window_ms = 150.0;
    double pair_tap_ms = 250.0;
    double pen_guard_ms = 500.0;
    double pen_lost_ms = 5000.0;
};

float touch_contact_scale(float device_max, float view_w, float view_h);

struct TouchConfig {
    float slop_px = 24.0f;
    double long_press_ms = 400.0;
    float pinch_step = 1.18f;
    float palm_major_px = 0.0f;
    float rest_inset_px = 8.0f;

    bool gestures = false;
    float pen_slop_px = 0.0f;
    float pan_slop_px = 0.0f;
    float pinch_start = 1.0f;
    float double_tap_px = 0.0f;
    float contact_scale = 1.0f;
    double tap_ms = 0.0;
    bool late_tap = false;
    double double_tap_ms = 0.0;
    double pair_window_ms = 0.0;
    double pair_tap_ms = 0.0;
    double pen_guard_ms = 0.0;
    double pen_lost_ms = 0.0;
    bool has_pen = false;

    static TouchConfig for_density(float px_per_mm, const TouchLimits& limits = {});
};

enum class GestureKind {
    Press, PressCancel,
    Tap, DoubleTap, TwoFingerTap,
    LongPress, LongPressEnd,
    DragStart, DragMove, DragEnd, DragCancel,
    PanStart, PanMove, PanEnd,
    PinchStart, PinchMove, PinchEnd,
    Hover, HoverEnd
};

struct Gesture {
    GestureKind kind = GestureKind::Tap;
    bool pen = false, button = false;
    bool again = false, held = false;
    float x = 0, y = 0;
    float x0 = 0, y0 = 0;
    float dx = 0, dy = 0;
    float scale = 1.0f;
    double ms = 0;
};

struct TouchFrame {
    float x = 0, y = 0;
    bool left = false, right = false, middle = false;
    float wheel = 0;
};

class TouchGestures {
public:
    explicit TouchGestures(const TouchConfig& cfg = {});

    void set_view(float w, float h);
    void feed(const PointerEvent& ev, double now_ms);
    TouchFrame next_frame(double now_ms);

    void set_config(const TouchConfig& cfg, double now_ms);
    void cancel_all(double now_ms);
    std::vector<Gesture> take_gestures();
    std::vector<PointerEvent> take_raw();
    bool pen_last() const { return contact_pen_; }
    bool idle() const { return mode_ == Mode::Idle && fingers_.empty(); }

private:
    enum class Mode { Idle, Pending, Dragging, HeldRight, Multi, PenDown };
    struct Finger { float x = 0, y = 0, x0 = 0, y0 = 0; };

    void push();
    void rest(float x, float y);
    void drop_press();
    void finger_event(const PointerEvent& ev);
    void pen_event(const PointerEvent& ev);
    void enter_multi();
    void update_multi();
    void all_up();

    enum class Hold { None, Undecided, Moving, Held };
    void emit(GestureKind kind, float x, float y, float dx = 0, float dy = 0, float scale = 1.0f);
    void begin_contact(const PointerEvent& ev);
    void move_contact(float x, float y);
    void end_contact(float x, float y, bool cancelled);
    void check_hold();
    void hold_frames();
    bool admit(const PointerEvent& ev);
    void reject_fingers();
    void drop_pen();
    void lose_pen();
    bool is_palm(const PointerEvent& ev) const;
    void start_pair();
    void track_pair(bool may_start);
    void end_pair();

    TouchConfig cfg_;
    std::vector<PointerEvent> raw_;
    float view_w_ = 0, view_h_ = 0;
    Mode mode_ = Mode::Idle;
    std::map<int, Finger> fingers_;
    std::map<int, bool> palms_;
    bool pen_in_range_ = false;
    int primary_ = -1;
    float start_x_ = 0, start_y_ = 0;
    double start_ms_ = 0;
    float multi_x_ = 0, multi_y_ = 0, multi_d_ = 0;
    bool multi_panning_ = false;
    TouchFrame cur_;
    std::deque<TouchFrame> queue_;

    double now_ms_ = 0;
    Hold hold_ = Hold::None;
    bool contact_pen_ = false, contact_button_ = false;
    bool again_ = false;
    float at_x_ = 0, at_y_ = 0;
    bool pair_ = false, pan_on_ = false, pinch_on_ = false;
    bool pair_tap_ = false;
    double pair_ms_ = 0;
    float pan_x_ = 0, pan_y_ = 0, pinch_d_ = 0;
    double pen_seen_ms_ = 0;
    bool pen_seen_ = false, pen_known_ = false;
    bool tap_known_ = false, tap_pen_ = false;
    float tap_x_ = 0, tap_y_ = 0;
    double tap_ms_ = 0;
    std::vector<Gesture> gestures_;
};

}
