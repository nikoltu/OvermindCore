#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace omc::platform {

enum class WindowKind { Game, Model };

struct WindowInput {
    float mouse_x = 0, mouse_y = 0;
    bool left = false, right = false, middle = false, shift = false;
    bool pan_left = false, pan_right = false, pan_up = false, pan_down = false;
    bool orbit_left = false, orbit_right = false;
    bool train = false;
    bool build = false;
    bool debug = false;
    bool hold = false;
    bool stop = false;
    bool patrol = false;
    bool ctrl = false;
    bool num[10] = {};
    float wheel = 0;
    bool quit = false;
    bool esc = false;
    char key_char = 0;
    std::vector<std::string> key_tokens;
    bool alt = false;
    std::string text;
    bool resized = false;
    bool minimized = false;
    bool active = true;
    bool screen_changed = false;
};

struct NativeHandle {
    void* system = nullptr;
    void* window = nullptr;
    std::uint32_t id = 0;
};

struct WindowTraits {
    bool vsync_live = true;
    bool keep_suboptimal = false;
};

class AppWindow {
public:
    AppWindow() = default;
    virtual ~AppWindow() = default;
    AppWindow(const AppWindow&) = delete;
    AppWindow& operator=(const AppWindow&) = delete;

    virtual NativeHandle handle() const = 0;
    virtual bool client_size(int& w, int& h) const = 0;
    virtual void pump() = 0;

    virtual WindowTraits traits() const { return {}; }
    virtual bool ready() const { return true; }
    virtual void after_pump() {}
    virtual void before_frame() {}
    virtual void open_display() {}
    virtual void close_display() {}
    virtual bool change_mode(int) { return false; }
    virtual void on_surface_lost(std::function<void()>) {}

    WindowInput input;
};

bool host_wait_for_window();
std::unique_ptr<AppWindow> host_open_window(WindowKind kind, int w, int h, std::string& error);
void host_hide_cursor(bool hidden);

}
