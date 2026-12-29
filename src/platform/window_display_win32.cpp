#include "omc/platform/window_display.hpp"

#include <algorithm>
#include <utility>

namespace omc::platform {

WindowDisplay::WindowDisplay(HWND window) : window_(window) {
    applied_.mode = kDisplayWindowed;
    GetWindowRect(window_, &windowed_);
    read_screen();
}

WindowDisplay::~WindowDisplay() { put_back(); }

void WindowDisplay::read_screen() {
    monitor_ = MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(monitor_, reinterpret_cast<MONITORINFO*>(&mi))) return;
    if (device_ != mi.szDevice) put_back();
    device_ = mi.szDevice;
    std::vector<ScreenMode> raw;
    const auto mode_of = [](const DEVMODEW& d) {
        return ScreenMode{int(d.dmPelsWidth), int(d.dmPelsHeight), d.dmDisplayFrequency > 1 ? int(d.dmDisplayFrequency) * 1000 : 0};
    };
    DEVMODEW d{};
    d.dmSize = sizeof d;
    for (DWORD i = 0; EnumDisplaySettingsW(device_.c_str(), i, &d); ++i) {
        if (d.dmBitsPerPel >= 24 && !(d.dmDisplayFlags & DM_INTERLACED)) raw.push_back(mode_of(d));
        d = DEVMODEW{};
        d.dmSize = sizeof d;
    }
    info_.modes = tidy_modes(std::move(raw));
    d = DEVMODEW{};
    d.dmSize = sizeof d;
    const bool own = force_ != ScreenMode{};
    if (EnumDisplaySettingsW(device_.c_str(), own ? ENUM_REGISTRY_SETTINGS : ENUM_CURRENT_SETTINGS, &d) && d.dmPelsWidth) info_.desktop = mode_of(d);
    if (!own) {
        RECT frame{0, 0, 0, 0};
        AdjustWindowRect(&frame, WS_OVERLAPPEDWINDOW, FALSE);
        info_.work_w = int(mi.rcWork.right - mi.rcWork.left - (frame.right - frame.left));
        info_.work_h = int(mi.rcWork.bottom - mi.rcWork.top - (frame.bottom - frame.top));
    }
    display_control().set_info(info_);
}

void WindowDisplay::read_client() {
    RECT r{};
    if (IsIconic(window_) || !GetClientRect(window_, &r)) return;
    const int w = int(r.right - r.left), h = int(r.bottom - r.top);
    if (w == info_.client_w && h == info_.client_h) return;
    info_.client_w = w;
    info_.client_h = h;
    display_control().set_info(info_);
}

bool WindowDisplay::set_screen(const ScreenMode& mode) {
    if (mode == info_.desktop || mode.w <= 0) {
        put_back();
        return true;
    }
    if (mode == force_) return true;
    DEVMODEW d{};
    d.dmSize = sizeof d;
    d.dmPelsWidth = DWORD(mode.w);
    d.dmPelsHeight = DWORD(mode.h);
    d.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
    if (mode.mhz > 0) {
        d.dmDisplayFrequency = DWORD(mode.mhz / 1000);
        d.dmFields |= DM_DISPLAYFREQUENCY;
    }
    if (ChangeDisplaySettingsExW(device_.c_str(), &d, nullptr, CDS_FULLSCREEN, nullptr) != DISP_CHANGE_SUCCESSFUL) return false;
    force_ = mode;
    return true;
}

void WindowDisplay::put_back() {
    if (force_ == ScreenMode{}) return;
    force_ = ScreenMode{};
    ChangeDisplaySettingsExW(device_.c_str(), nullptr, nullptr, 0, nullptr);
}

void WindowDisplay::cover() {
    if (!covers_) GetWindowRect(window_, &windowed_);
    covers_ = true;
    MONITORINFO mi{};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &mi);
    SetWindowLongPtrW(window_, GWL_STYLE, LONG_PTR(WS_POPUP | WS_VISIBLE));
    SetWindowPos(window_, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                 SWP_FRAMECHANGED | SWP_SHOWWINDOW);
}

void WindowDisplay::uncover() {
    if (!covers_) return;
    covers_ = false;
    SetWindowLongPtrW(window_, GWL_STYLE, LONG_PTR(WS_OVERLAPPEDWINDOW | WS_VISIBLE));
    SetWindowPos(window_, HWND_NOTOPMOST, windowed_.left, windowed_.top, windowed_.right - windowed_.left, windowed_.bottom - windowed_.top,
                 SWP_FRAMECHANGED | SWP_SHOWWINDOW);
}

void WindowDisplay::resize_window(int w, int h) {
    if (IsZoomed(window_)) ShowWindow(window_, SW_RESTORE);
    MONITORINFO mi{};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &mi);
    RECT frame{0, 0, LONG(w), LONG(h)};
    AdjustWindowRect(&frame, WS_OVERLAPPEDWINDOW, FALSE);
    const LONG fw = std::min(frame.right - frame.left, mi.rcWork.right - mi.rcWork.left), fh = std::min(frame.bottom - frame.top, mi.rcWork.bottom - mi.rcWork.top);
    SetWindowPos(window_, nullptr, (mi.rcWork.left + mi.rcWork.right - fw) / 2, (mi.rcWork.top + mi.rcWork.bottom - fh) / 2, fw, fh, SWP_NOZORDER | SWP_NOACTIVATE);
}

bool WindowDisplay::apply(const DisplayWish& wish) {
    if (wish.mode == kDisplayWindowed) {
        put_back();
        uncover();
        const bool sized = wish.window_w != applied_.window_w || wish.window_h != applied_.window_h || wish.window_pick != applied_.window_pick;
        if (sized && wish.window_w > 0 && wish.window_h > 0) resize_window(wish.window_w, wish.window_h);
        return true;
    }
    if (!covers_) GetWindowRect(window_, &windowed_);
    if (wish.mode != kDisplayExclusive || info_.modes.empty() || wish.screen.w <= 0) put_back();
    else if (!set_screen(fitting_mode(info_, wish.screen))) return false;
    cover();
    return true;
}

bool WindowDisplay::step(bool active, bool screen_changed) {
    if (screen_changed || (!IsIconic(window_) && MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST) != monitor_)) read_screen();
    read_client();
    const DisplayWish wish = display_control().current(display_clock_ms());
    if (away_ && !active && wish == applied_) return false;
    if (!active && force_ != ScreenMode{} && wish == applied_) {
        away_ = true;
        put_back();
        ShowWindow(window_, SW_MINIMIZE);
        return true;
    }
    if (wish.mode < 0 || (wish == applied_ && !away_)) return false;
    away_ = false;
    if (!apply(wish)) {
        display_control().failed();
        return false;
    }
    applied_ = wish;
    read_client();
    return true;
}

}
