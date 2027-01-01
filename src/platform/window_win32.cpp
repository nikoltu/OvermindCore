#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <windowsx.h>

#define VK_USE_PLATFORM_WIN32_KHR
#include <vulkan/vulkan.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>

#include "omc/core/client_identity.hpp"
#include "omc/core/version.hpp"
#include "omc/platform/app_window.hpp"
#include "omc/platform/window_display.hpp"
#include "omc/platform/window_surface.hpp"

namespace omc::platform {

namespace {

std::atomic<bool> g_os_cursor_hidden{false};

void press(WindowInput* in, LPARAM lp, bool WindowInput::*button, bool down) {
    if (!in) return;
    static const bool old = std::getenv("OMC_QUICK_CLICK_OLD") != nullptr;
    if (!old) {
        in->mouse_x = float(GET_X_LPARAM(lp));
        in->mouse_y = float(GET_Y_LPARAM(lp));
    }
    in->*button = down;
}

LRESULT CALLBACK game_wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto* in = reinterpret_cast<WindowInput*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    switch (msg) {
        case WM_CLOSE:
            if (in) in->quit = true;
            PostQuitMessage(0);
            return 0;
        case WM_SIZE:
            if (in) {
                if (wp == SIZE_MINIMIZED) {
                    in->minimized = true;
                } else {
                    in->minimized = false;
                    in->resized = true;
                }
            }
            return 0;
        case WM_ACTIVATEAPP:
            if (in) in->active = wp != 0;
            break;
        case WM_DISPLAYCHANGE:
            if (in) in->screen_changed = true;
            break;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT && g_os_cursor_hidden.load()) {
                SetCursor(nullptr);
                return TRUE;
            }
            break;
        case WM_MOUSEMOVE:
            if (in) { in->mouse_x = float(GET_X_LPARAM(lp)); in->mouse_y = float(GET_Y_LPARAM(lp)); }
            return 0;
        case WM_LBUTTONDOWN: press(in, lp, &WindowInput::left, true); return 0;
        case WM_LBUTTONUP:   press(in, lp, &WindowInput::left, false); return 0;
        case WM_RBUTTONDOWN: press(in, lp, &WindowInput::right, true); return 0;
        case WM_RBUTTONUP:   press(in, lp, &WindowInput::right, false); return 0;
        case WM_MBUTTONDOWN: press(in, lp, &WindowInput::middle, true); return 0;
        case WM_MBUTTONUP:   press(in, lp, &WindowInput::middle, false); return 0;
        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP:
            if (in) {
                in->mouse_x = float(GET_X_LPARAM(lp));
                in->mouse_y = float(GET_Y_LPARAM(lp));
                in->side[GET_XBUTTON_WPARAM(wp) == XBUTTON2 ? 1 : 0] = msg == WM_XBUTTONDOWN;
            }
            return TRUE;
        case WM_MOUSEWHEEL:
            if (in) in->wheel += float(GET_WHEEL_DELTA_WPARAM(wp)) / 120.0f;
            return 0;
        case WM_CHAR: {
            static std::uint32_t high = 0;
            std::uint32_t cp = std::uint32_t(wp) & 0xFFFFu;
            if (cp >= 0xD800u && cp <= 0xDBFFu) { high = cp; return 0; }
            if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                if (!high) return 0;
                cp = 0x10000u + ((high - 0xD800u) << 10) + (cp - 0xDC00u);
            }
            high = 0;
            if (!in || cp < 0x20u || cp == 0x7Fu) return 0;
            if (cp < 0x80u) in->text += char(cp);
            else if (cp < 0x800u) { in->text += char(0xC0u | (cp >> 6)); in->text += char(0x80u | (cp & 0x3Fu)); }
            else if (cp < 0x10000u) {
                in->text += char(0xE0u | (cp >> 12));
                in->text += char(0x80u | ((cp >> 6) & 0x3Fu));
                in->text += char(0x80u | (cp & 0x3Fu));
            } else {
                in->text += char(0xF0u | (cp >> 18));
                in->text += char(0x80u | ((cp >> 12) & 0x3Fu));
                in->text += char(0x80u | ((cp >> 6) & 0x3Fu));
                in->text += char(0x80u | (cp & 0x3Fu));
            }
            return 0;
        }
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP: {
            const bool down = (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN);
            const bool fresh = down && (lp & (LPARAM(1) << 30)) == 0;
            if (in) {
                const char* tok = nullptr;
                char fbuf[4] = {};
                if (wp >= VK_F1 && wp <= VK_F12) {
                    const int n = int(wp - VK_F1) + 1;
                    fbuf[0] = 'F';
                    if (n >= 10) { fbuf[1] = '1'; fbuf[2] = char('0' + n - 10); }
                    else fbuf[1] = char('0' + n);
                    tok = fbuf;
                } else switch (wp) {
                    case VK_TAB: tok = "Tab"; break;
                    case VK_BACK: tok = "Backspace"; break;
                    case VK_SPACE: tok = "Space"; break;
                    case VK_INSERT: tok = "Insert"; break;
                    case VK_DELETE: tok = "Delete"; break;
                    case VK_HOME: tok = "Home"; break;
                    case VK_END: tok = "End"; break;
                    case VK_PRIOR: tok = "PageUp"; break;
                    case VK_NEXT: tok = "PageDown"; break;
                    case VK_ADD: tok = "NumPadPlus"; break;
                    case VK_SUBTRACT: tok = "NumPadMinus"; break;
                    case VK_PAUSE: tok = "Pause"; break;
                    case VK_RETURN: tok = "Enter"; break;
                    case VK_OEM_2: tok = "Slash"; break;
                    case VK_OEM_5: tok = "BackSlash"; break;
                    case VK_OEM_4: tok = "BracketOpen"; break;
                    case VK_OEM_6: tok = "BracketClose"; break;
                    case VK_OEM_7: tok = "Apostrophe"; break;
                    default: break;
                }
                std::string name = tok ? std::string(tok) : std::string();
                if ((wp >= 'A' && wp <= 'Z') || (wp >= '0' && wp <= '9')) name = std::string(1, char(wp));
                else if (wp >= VK_NUMPAD0 && wp <= VK_NUMPAD9) name = "NumPad" + std::to_string(int(wp - VK_NUMPAD0));
                else switch (wp) {
                    case VK_UP: name = "Up"; break;
                    case VK_DOWN: name = "Down"; break;
                    case VK_LEFT: name = "Left"; break;
                    case VK_RIGHT: name = "Right"; break;
                    case VK_CONTROL: name = "Control"; break;
                    case VK_SHIFT: name = "Shift"; break;
                    case VK_MENU: name = "Alt"; break;
                    default: break;
                }
                const char letter = wp >= 'A' && wp <= 'Z' ? char(wp) : char(0);
                take_key(*in, {tok ? tok : "", std::move(name), letter, wp == VK_ESCAPE && fresh, down, down && !fresh});
            }
            if (in && wp == VK_MENU) in->alt = down;
            if (in) switch (wp) {
                case VK_UP: in->pan_up = down; break;
                case VK_DOWN: in->pan_down = down; break;
                case VK_LEFT: in->pan_left = down; break;
                case VK_RIGHT: in->pan_right = down; break;
                case VK_INSERT: in->orbit_left = down; break;
                case VK_DELETE: in->orbit_right = down; break;
                case 'T': in->train = down; break;
                case 'B': in->build = down; break;
                case 'H': in->hold = down; break;
                case 'X': in->stop = down; break;
                case 'P': in->patrol = down; break;
                case VK_F4: in->debug = down; break;
                case VK_CONTROL: in->ctrl = down; break;
                case VK_SHIFT: in->shift = down; break;
                default:
                    if (wp >= '0' && wp <= '9') in->num[wp - '0'] = down;
                    break;
            }
            if ((msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP) && wp != VK_F10) break;
            return 0;
        }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

LRESULT CALLBACK model_wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CLOSE) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(h, msg, wp, lp);
}

WNDCLASSEXW window_class(HINSTANCE hinst, WNDPROC proc, const wchar_t* name) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = name;
    return wc;
}

bool register_class(const WNDCLASSEXW& wc) { return RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS; }

const wchar_t* game_window_class(HINSTANCE hinst) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc = window_class(hinst, game_wndproc, identity::kGameWindowClass);
        wc.hIcon = static_cast<HICON>(LoadImageW(hinst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                 0, 0, LR_DEFAULTSIZE | LR_SHARED));
        wc.hIconSm = static_cast<HICON>(LoadImageW(hinst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                   16, 16, LR_SHARED));
        registered = register_class(wc);
    }
    return registered ? identity::kGameWindowClass : nullptr;
}

const wchar_t* model_window_class(HINSTANCE hinst) {
    static bool registered = false;
    if (!registered) registered = register_class(window_class(hinst, model_wndproc, identity::kRenderWindowClass));
    return registered ? identity::kRenderWindowClass : nullptr;
}

HWND create_window(HINSTANCE hinst, const wchar_t* cls, const wchar_t* title, int w, int h) {
    RECT rc{0, 0, LONG(w), LONG(h)};
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    return CreateWindowExW(0, cls, title, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                           CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
                           nullptr, nullptr, hinst, nullptr);
}

class Win32Window final : public AppWindow {
public:
    Win32Window(HINSTANCE hinst, HWND window) : hinst_(hinst), window_(window) {}
    ~Win32Window() override { DestroyWindow(window_); }

    NativeHandle handle() const override { return NativeHandle{hinst_, window_, 0}; }

    bool client_size(int& w, int& h) const override {
        RECT r;
        if (!GetClientRect(window_, &r)) return false;
        w = int(r.right - r.left);
        h = int(r.bottom - r.top);
        return true;
    }

    void pump() override {
        static const bool quick_click_old = std::getenv("OMC_QUICK_CLICK_OLD") != nullptr;
        MSG m;
        bool turned[5] = {};
        while (PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE)) {
            const int button = m.message == WM_LBUTTONDOWN || m.message == WM_LBUTTONUP   ? 0
                               : m.message == WM_RBUTTONDOWN || m.message == WM_RBUTTONUP ? 1
                               : m.message == WM_MBUTTONDOWN || m.message == WM_MBUTTONUP ? 2
                               : m.message == WM_XBUTTONDOWN || m.message == WM_XBUTTONUP ? (GET_XBUTTON_WPARAM(m.wParam) == XBUTTON2 ? 4 : 3)
                                                                                          : -1;
            if (button >= 0 && !quick_click_old) {
                if (turned[button]) break;
                turned[button] = true;
            }
            if (m.message == WM_MOUSEMOVE && !quick_click_old && (turned[0] || turned[1] || turned[2] || turned[3] || turned[4])) break;
            if (!PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) break;
            TranslateMessage(&m);
            DispatchMessageW(&m);
            if (m.message == WM_QUIT) input.quit = true;
        }
    }

    void after_pump() override {
        if (!display_modes_old() && display_ && display_->step(input.active, std::exchange(input.screen_changed, false))) input.resized = true;
    }

    void open_display() override {
        GetWindowRect(window_, &windowed_);
        display_.emplace(window_);
    }

    void close_display() override { display_.reset(); }

    bool change_mode(int mode) override {
        if (!display_modes_old() || mode == mode_ || mode == -1) return false;
        if (covers(mode)) {
            if (!covers(mode_)) GetWindowRect(window_, &windowed_);
            MONITORINFO mi{};
            mi.cbSize = sizeof mi;
            GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &mi);
            SetWindowLongPtrW(window_, GWL_STYLE, WS_POPUP | WS_VISIBLE);
            SetWindowPos(window_, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        } else {
            SetWindowLongPtrW(window_, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
            SetWindowPos(window_, HWND_NOTOPMOST, windowed_.left, windowed_.top, windowed_.right - windowed_.left,
                         windowed_.bottom - windowed_.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        }
        mode_ = mode;
        return true;
    }

private:
    static bool covers(int mode) { return mode == kDisplayBorderless || mode == kDisplayExclusive; }

    HINSTANCE hinst_;
    HWND window_;
    int mode_ = kDisplayWindowed;
    RECT windowed_{};
    std::optional<WindowDisplay> display_;
};

}

bool host_wait_for_window() { return true; }

std::unique_ptr<AppWindow> host_open_window(WindowKind kind, int w, int h, std::string& error) {
    const HINSTANCE hinst = GetModuleHandleW(nullptr);
    const bool game = kind == WindowKind::Game;
    const wchar_t* cls = game ? game_window_class(hinst) : model_window_class(hinst);
    if (!cls) {
        error = "RegisterClassEx failed";
        return nullptr;
    }
    std::wstring title(game ? identity::kGameWindowTitle : identity::kRenderWindowTitle);
    if (game)
        for (const char* p = kVersion; *p; ++p) title.push_back(wchar_t(*p));
    const HWND raw = create_window(hinst, cls, title.c_str(), w, h);
    if (!raw) {
        error = "CreateWindowEx failed";
        return nullptr;
    }
    auto window = std::make_unique<Win32Window>(hinst, raw);
    if (game) {
        window->input.mouse_x = float(w) / 2.0f;
        window->input.mouse_y = float(h) / 2.0f;
        SetWindowLongPtrW(raw, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&window->input));
    }
    ShowWindow(raw, SW_SHOWNA);
    return window;
}

void host_hide_cursor(bool hidden) { g_os_cursor_hidden.store(hidden); }

const char* host_surface_extension() { return VK_KHR_WIN32_SURFACE_EXTENSION_NAME; }

VkSurfaceKHR host_create_surface(VkInstance instance, const NativeHandle& handle) {
    VkWin32SurfaceCreateInfoKHR wsci{};
    wsci.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    wsci.hinstance = static_cast<HINSTANCE>(handle.system);
    wsci.hwnd = static_cast<HWND>(handle.window);
    VkSurfaceKHR s = VK_NULL_HANDLE;
    if (vkCreateWin32SurfaceKHR(instance, &wsci, nullptr, &s) != VK_SUCCESS) return VK_NULL_HANDLE;
    return s;
}

}
