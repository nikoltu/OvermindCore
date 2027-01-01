#include <string>
#include <android/keycodes.h>
#include <android/native_window.h>
#include <time.h>

#ifndef VK_USE_PLATFORM_ANDROID_KHR
#define VK_USE_PLATFORM_ANDROID_KHR
#endif
#include <vulkan/vulkan.h>

#include <cstdlib>
#include <utility>

#include "omc/platform/app_host.hpp"
#include "omc/platform/app_window.hpp"
#include "omc/platform/window_surface.hpp"

namespace omc::platform {

namespace {

double mono_ms() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return double(ts.tv_sec) * 1000.0 + double(ts.tv_nsec) / 1e6;
}

void apply_host_key(WindowInput& in, const HostKey& k) {
    in.shift = k.shift;
    in.ctrl = k.ctrl;
    in.alt = k.alt;
    const bool down = k.down;
    const int c = k.code;
    const char* tok = nullptr;
    char fbuf[4] = {};
    if (c >= AKEYCODE_F1 && c <= AKEYCODE_F12) {
        const int n = c - AKEYCODE_F1 + 1;
        fbuf[0] = 'F';
        if (n >= 10) { fbuf[1] = '1'; fbuf[2] = char('0' + n - 10); }
        else fbuf[1] = char('0' + n);
        tok = fbuf;
    } else switch (c) {
        case AKEYCODE_TAB: tok = "Tab"; break;
        case AKEYCODE_DEL: tok = "Backspace"; break;
        case AKEYCODE_SPACE: tok = "Space"; break;
        case AKEYCODE_INSERT: tok = "Insert"; break;
        case AKEYCODE_FORWARD_DEL: tok = "Delete"; break;
        case AKEYCODE_MOVE_HOME: tok = "Home"; break;
        case AKEYCODE_MOVE_END: tok = "End"; break;
        case AKEYCODE_PAGE_UP: tok = "PageUp"; break;
        case AKEYCODE_PAGE_DOWN: tok = "PageDown"; break;
        case AKEYCODE_NUMPAD_ADD: tok = "NumPadPlus"; break;
        case AKEYCODE_NUMPAD_SUBTRACT: tok = "NumPadMinus"; break;
        case AKEYCODE_BREAK: tok = "Pause"; break;
        case AKEYCODE_ENTER: tok = "Enter"; break;
        case AKEYCODE_SLASH: tok = "Slash"; break;
        case AKEYCODE_BACKSLASH: tok = "BackSlash"; break;
        case AKEYCODE_LEFT_BRACKET: tok = "BracketOpen"; break;
        case AKEYCODE_RIGHT_BRACKET: tok = "BracketClose"; break;
        case AKEYCODE_APOSTROPHE: tok = "Apostrophe"; break;
        default: break;
    }
    std::string name = tok ? std::string(tok) : std::string();
    if (c >= AKEYCODE_A && c <= AKEYCODE_Z) name = std::string(1, char('A' + (c - AKEYCODE_A)));
    else if (c >= AKEYCODE_0 && c <= AKEYCODE_9) name = std::string(1, char('0' + (c - AKEYCODE_0)));
    else if (c >= AKEYCODE_NUMPAD_0 && c <= AKEYCODE_NUMPAD_9) name = "NumPad" + std::to_string(c - AKEYCODE_NUMPAD_0);
    else switch (c) {
        case AKEYCODE_DPAD_UP: name = "Up"; break;
        case AKEYCODE_DPAD_DOWN: name = "Down"; break;
        case AKEYCODE_DPAD_LEFT: name = "Left"; break;
        case AKEYCODE_DPAD_RIGHT: name = "Right"; break;
        case AKEYCODE_CTRL_LEFT: case AKEYCODE_CTRL_RIGHT: name = "Control"; break;
        case AKEYCODE_SHIFT_LEFT: case AKEYCODE_SHIFT_RIGHT: name = "Shift"; break;
        case AKEYCODE_ALT_LEFT: case AKEYCODE_ALT_RIGHT: name = "Alt"; break;
        default: break;
    }
    const char letter = c >= AKEYCODE_A && c <= AKEYCODE_Z ? char('A' + (c - AKEYCODE_A)) : char(0);
    take_key(in, {tok ? tok : "", std::move(name), letter, c == AKEYCODE_ESCAPE, down, k.repeat});
    if (c >= AKEYCODE_A && c <= AKEYCODE_Z) {
        const char up = char('A' + (c - AKEYCODE_A));
        if (down) in.text += k.shift ? up : char(up - 'A' + 'a');
        switch (up) {
            case 'T': in.train = down; break;
            case 'B': in.build = down; break;
            case 'H': in.hold = down; break;
            case 'X': in.stop = down; break;
            case 'P': in.patrol = down; break;
            default: break;
        }
    }
    if (c >= AKEYCODE_0 && c <= AKEYCODE_9) {
        in.num[c - AKEYCODE_0] = down;
        if (down) in.text += char('0' + (c - AKEYCODE_0));
    }
    if (down && c == AKEYCODE_SPACE) in.text += ' ';
    switch (c) {
        case AKEYCODE_DPAD_UP: in.pan_up = down; break;
        case AKEYCODE_DPAD_DOWN: in.pan_down = down; break;
        case AKEYCODE_DPAD_LEFT: in.pan_left = down; break;
        case AKEYCODE_DPAD_RIGHT: in.pan_right = down; break;
        case AKEYCODE_INSERT: in.orbit_left = down; break;
        case AKEYCODE_FORWARD_DEL: in.orbit_right = down; break;
        case AKEYCODE_F4: in.debug = down; break;
        case AKEYCODE_BACK: if (down && !k.repeat) in.esc = true; break;
        default: break;
    }
}

class AndroidWindow final : public AppWindow {
public:
    NativeHandle handle() const override { return NativeHandle{nullptr, host_window(), 0}; }

    bool client_size(int& w, int& h) const override {
        host_window_size(w, h);
        return true;
    }

    void pump() override {
        host_pump(host_paused() || !host_window() ? -1 : 0);
        if (host_quit_requested()) input.quit = true;
        for (const HostKey& k : host_take_keys()) apply_host_key(input, k);
    }

    WindowTraits traits() const override { return WindowTraits{false, true}; }
    bool ready() const override { return !host_paused() && host_window(); }

    void after_pump() override {
        if (touch_early_) read_touch();
    }

    void before_frame() override {
        if (!touch_early_) read_touch();
    }

    void on_surface_lost(std::function<void()> fn) override { host_on_surface_lost(std::move(fn)); }

private:
    void read_touch() {
        const TouchFrame tf = host_touch_frame(mono_ms());
        input.mouse_x = tf.x;
        input.mouse_y = tf.y;
        input.left = tf.left;
        input.right = tf.right;
        input.middle = tf.middle;
        input.wheel += tf.wheel;
    }

    const bool touch_early_ = std::getenv("OMC_TOUCH_FRAME_OLD") != nullptr;
};

}

bool host_wait_for_window() { return host_wait_for_surface(); }

std::unique_ptr<AppWindow> host_open_window(WindowKind, int, int, std::string&) { return std::make_unique<AndroidWindow>(); }

void host_hide_cursor(bool) {}

const char* host_surface_extension() { return VK_KHR_ANDROID_SURFACE_EXTENSION_NAME; }

VkSurfaceKHR host_create_surface(VkInstance instance, const NativeHandle& handle) {
    VkAndroidSurfaceCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
    sci.window = static_cast<ANativeWindow*>(handle.window);
    VkSurfaceKHR s = VK_NULL_HANDLE;
    if (vkCreateAndroidSurfaceKHR(instance, &sci, nullptr, &s) != VK_SUCCESS) return VK_NULL_HANDLE;
    return s;
}

}
