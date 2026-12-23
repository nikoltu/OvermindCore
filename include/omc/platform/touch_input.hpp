#pragma once

#include <vector>

#include "omc/platform/screen_size.hpp"
#include "omc/platform/touch_gestures.hpp"

namespace omc::platform {

enum class ControlMode { KeyboardMouse, Touch };

#if defined(__ANDROID__)
inline constexpr ControlMode kDefaultControlMode = ControlMode::Touch;
#else
inline constexpr ControlMode kDefaultControlMode = ControlMode::KeyboardMouse;
#endif
ControlMode control_mode();
void set_control_mode(ControlMode mode);
bool touch_mode_on();

enum class TouchLayout { DoubleTap, Classic, Smart };

inline constexpr int kTouchPickMax = 48;
inline constexpr int kTouchPickDefault = 20;

TouchLayout touch_layout();
void set_touch_layout(TouchLayout layout);
TouchLimits touch_limits(TouchLayout layout);
int touch_pick_dp();
void set_touch_pick_dp(int dp);

struct TouchBatch {
    std::vector<Gesture> gestures;
    float view_w = 0, view_h = 0;
    float px_per_dp = 0;
    double now_ms = 0;
    bool gap = false;
    bool pen = false;
};

void publish_touch(TouchBatch batch);
bool touch_source_present();
bool touch_hides_cursor();

inline constexpr float kFingerMm = 9.0f;

float screen_dpi(float measured, float nominal);
int finger_px(float view_h);
TouchBatch take_touch();

}
