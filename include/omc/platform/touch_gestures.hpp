#pragma once

#include <deque>
#include <map>

namespace omc::platform {

enum class PointerAction { Down, Move, Up, Cancel, HoverMove, HoverExit };
enum class PointerTool { Finger, Pen };

struct PointerEvent {
    PointerAction action = PointerAction::Move;
    int id = 0;
    PointerTool tool = PointerTool::Finger;
    float x = 0, y = 0;
    float contact_major = 0;
    bool pen_button = false;
};

struct TouchConfig {
    float slop_px = 24.0f;
    double long_press_ms = 400.0;
    float pinch_step = 1.18f;
    float palm_major_px = 0.0f;
    float rest_inset_px = 8.0f;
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

private:
    enum class Mode { Idle, Pending, Dragging, HeldRight, Multi, PenDown };
    struct Finger { float x = 0, y = 0; };

    void push();
    void rest(float x, float y);
    void finger_event(const PointerEvent& ev);
    void pen_event(const PointerEvent& ev);
    void enter_multi();
    void update_multi();
    void all_up();

    TouchConfig cfg_;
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
};

}
