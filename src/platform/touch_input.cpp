#include "omc/platform/touch_input.hpp"

#include "omc/platform/app_host.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace omc::platform {

namespace {

std::atomic<ControlMode> g_mode{kDefaultControlMode};
std::atomic<TouchLayout> g_layout{TouchLayout::DoubleTap};
std::atomic<int> g_pick{kTouchPickDefault};
TouchBatch g_batch;
bool g_unread = false;
bool g_source = false;
bool g_pen = false;

}

ControlMode control_mode() { return g_mode.load(); }
void set_control_mode(ControlMode mode) { g_mode.store(mode); }

bool touch_mode_on() {
    static const bool old = std::getenv("OMC_TOUCH_INPUT_OLD") != nullptr;
    return !old && control_mode() == ControlMode::Touch;
}

TouchLayout touch_layout() { return g_layout.load(); }
void set_touch_layout(TouchLayout layout) { g_layout.store(layout); }

TouchLimits touch_limits(TouchLayout layout) {
    TouchLimits l;
    l.late_tap = layout == TouchLayout::DoubleTap;
    if (layout == TouchLayout::Classic) l.hold_ms = l.tap_ms;
    return l;
}

int touch_pick_dp() { return g_pick.load(); }
void set_touch_pick_dp(int dp) { g_pick.store(std::clamp(dp, 0, kTouchPickMax)); }

void publish_touch(TouchBatch batch) {
    if (batch.px_per_dp > 0.0f && batch.view_h > 0.0f) set_screen_height_dp(batch.view_h / batch.px_per_dp);
    if (g_unread) batch.gap = true;
    g_pen = batch.pen;
    g_batch = std::move(batch);
    g_unread = true;
    g_source = true;
}

bool touch_source_present() { return g_source; }
bool touch_pen_last() { return g_pen; }
bool touch_hides_cursor() {
    return touch_mode_on() && (host_mobile() || (g_source && !g_pen));
}

float screen_dpi(float measured, float nominal) {
    return measured >= 0.6f * nominal && measured <= 1.7f * nominal ? measured : nominal;
}

int finger_px(float view_h) {
    const float mm = screen_height_mm();
    return mm > 0.0f ? int(std::ceil(kFingerMm * view_h / mm)) : 0;
}

static bool g_old_contact = false;

static bool begins_contact(const Gesture& g) { return g.kind == GestureKind::Press; }

void forget_touch() {
    g_old_contact = std::none_of(g_batch.gestures.begin(), g_batch.gestures.end(), begins_contact);
    g_batch = TouchBatch{};
    g_unread = false;
}

TouchBatch take_touch() {
    TouchBatch out = std::move(g_batch);
    g_batch = TouchBatch{};
    g_unread = false;
    if (!g_old_contact) return out;
    std::vector<Gesture>& all = out.gestures;
    const auto next = std::find_if(all.begin(), all.end(), begins_contact);
    g_old_contact = !out.gap && next == all.end();
    if (out.gap) return out;
    all.erase(std::remove_if(all.begin(), next, [](const Gesture& g) { return g.kind != GestureKind::Hover && g.kind != GestureKind::HoverEnd; }), next);
    return out;
}

}
