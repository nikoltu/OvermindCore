#pragma once

#include <windows.h>

#include <string>

#include "omc/platform/display_control.hpp"

namespace omc::platform {

class WindowDisplay {
public:
    explicit WindowDisplay(HWND window);
    ~WindowDisplay();
    WindowDisplay(const WindowDisplay&) = delete;
    WindowDisplay& operator=(const WindowDisplay&) = delete;

    bool step(bool active, bool screen_changed);
    ScreenMode in_force() const { return force_; }

private:
    void read_screen();
    void read_client();
    bool set_screen(const ScreenMode& mode);
    void put_back();
    void cover();
    void uncover();
    void resize_window(int w, int h);
    bool apply(const DisplayWish& wish);

    HWND window_;
    HMONITOR monitor_ = nullptr;
    std::wstring device_;
    DisplayInfo info_;
    DisplayWish applied_;
    ScreenMode force_;
    RECT windowed_{};
    bool covers_ = false, away_ = false;
};

}
