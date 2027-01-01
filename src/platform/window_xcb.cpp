#include <poll.h>
#include <xcb/xcb.h>

#define VK_USE_PLATFORM_XCB_KHR
#include <vulkan/vulkan.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "omc/core/client_identity.hpp"
#include "omc/core/version.hpp"
#include "omc/platform/app_host.hpp"
#include "omc/platform/app_window.hpp"
#include "omc/platform/display_control.hpp"
#include "omc/platform/window_surface.hpp"

namespace omc::platform {

namespace {

std::atomic<bool> g_cursor_hidden{false};

template <class T>
using Reply = std::unique_ptr<T, decltype(&std::free)>;

template <class T>
Reply<T> owned(T* p) { return Reply<T>(p, &std::free); }

xcb_atom_t atom(xcb_connection_t* c, const char* name) {
    const auto r = owned(xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, std::uint16_t(std::strlen(name)), name), nullptr));
    return r ? r->atom : xcb_atom_t(XCB_ATOM_NONE);
}

xcb_screen_t* find_screen(xcb_connection_t* c, int number) {
    xcb_screen_iterator_t it = xcb_setup_roots_iterator(xcb_get_setup(c));
    for (; it.rem && number > 0; --number) xcb_screen_next(&it);
    return it.rem ? it.data : nullptr;
}

void put_utf8(std::string& out, std::uint32_t cp) {
    if (cp < 0x80u) out += char(cp);
    else if (cp < 0x800u) {
        out += char(0xC0u | (cp >> 6));
        out += char(0x80u | (cp & 0x3Fu));
    } else if (cp < 0x10000u) {
        out += char(0xE0u | (cp >> 12));
        out += char(0x80u | ((cp >> 6) & 0x3Fu));
        out += char(0x80u | (cp & 0x3Fu));
    } else {
        out += char(0xF0u | (cp >> 18));
        out += char(0x80u | ((cp >> 12) & 0x3Fu));
        out += char(0x80u | ((cp >> 6) & 0x3Fu));
        out += char(0x80u | (cp & 0x3Fu));
    }
}

enum Key : xcb_keysym_t {
    kBackspace = 0xFF08, kTab = 0xFF09, kReturn = 0xFF0D, kPause = 0xFF13, kEscape = 0xFF1B, kHome = 0xFF50, kLeft = 0xFF51, kUp = 0xFF52,
    kRight = 0xFF53, kDown = 0xFF54, kPageUp = 0xFF55, kPageDown = 0xFF56, kEnd = 0xFF57, kInsert = 0xFF63, kBackTab = 0xFE20, kPadEnter = 0xFF8D,
    kPadFirst = 0xFF80, kPadStar = 0xFFAA, kPadPlus = 0xFFAB, kPadMinus = 0xFFAD, kPad9 = 0xFFB9, kF1 = 0xFFBE, kF4 = 0xFFC1, kF12 = 0xFFC9,
    kShiftL = 0xFFE1, kShiftR = 0xFFE2, kCtrlL = 0xFFE3, kCtrlR = 0xFFE4, kAltL = 0xFFE9, kAltR = 0xFFEA, kDelete = 0xFFFF
};

std::string key_token(xcb_keysym_t s) {
    if (s >= kF1 && s <= kF12) return "F" + std::to_string(s - kF1 + 1);
    switch (s) {
        case kTab: case kBackTab: return "Tab";
        case kBackspace: return "Backspace";
        case ' ': return "Space";
        case kInsert: return "Insert";
        case kDelete: return "Delete";
        case kHome: return "Home";
        case kEnd: return "End";
        case kPageUp: return "PageUp";
        case kPageDown: return "PageDown";
        case kPadPlus: return "NumPadPlus";
        case kPadMinus: return "NumPadMinus";
        case kPause: return "Pause";
        case kReturn: case kPadEnter: return "Enter";
        case '/': return "Slash";
        case '\\': return "BackSlash";
        case '[': return "BracketOpen";
        case ']': return "BracketClose";
        case '\'': return "Apostrophe";
        default: return {};
    }
}

std::string move_name(xcb_keysym_t s, xcb_keysym_t pad) {
    if (pad > kPad9 - 10 && pad <= kPad9) return "NumPad" + std::to_string(pad + 9 - kPad9);
    if (s >= 'a' && s <= 'z') return std::string(1, char(s - 'a' + 'A'));
    if (s >= '0' && s <= '9') return std::string(1, char(s));
    switch (s) {
        case kUp: return "Up";
        case kDown: return "Down";
        case kLeft: return "Left";
        case kRight: return "Right";
        case kCtrlL: case kCtrlR: return "Control";
        case kShiftL: case kShiftR: return "Shift";
        case kAltL: case kAltR: return "Alt";
        default: return key_token(s);
    }
}

std::uint32_t code_point(xcb_keysym_t s) {
    if ((s >= 0x20 && s <= 0x7E) || (s >= 0xA0 && s <= 0xFF)) return s;
    if (s >= kPadStar && s <= kPad9) return s - kPadFirst;
    return (s & 0xFF000000u) == 0x01000000u ? s & 0x00FFFFFFu : 0;
}

class XcbWindow final : public AppWindow {
public:
    XcbWindow(xcb_connection_t* c, xcb_screen_t* screen, int w, int h, const std::string& title, bool centred)
        : c_(c), screen_(screen), id_(xcb_generate_id(c)), w_(w), h_(h) {
        const std::uint32_t mask = XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK;
        const std::uint32_t values[] = {screen->black_pixel, XCB_EVENT_MASK_KEY_PRESS | XCB_EVENT_MASK_KEY_RELEASE | XCB_EVENT_MASK_BUTTON_PRESS |
                                                                 XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_POINTER_MOTION |
                                                                 XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_FOCUS_CHANGE};
        xcb_create_window(c, XCB_COPY_FROM_PARENT, id_, screen->root, 0, 0, std::uint16_t(w), std::uint16_t(h), 0, XCB_WINDOW_CLASS_INPUT_OUTPUT,
                          screen->root_visual, mask, values);
        protocols_ = atom(c, "WM_PROTOCOLS");
        delete_ = atom(c, "WM_DELETE_WINDOW");
        state_ = atom(c, "_NET_WM_STATE");
        full_ = atom(c, "_NET_WM_STATE_FULLSCREEN");
        const std::string cls = std::string(identity::kSlug) + '\0' + identity::kName + '\0';
        put(XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 8, title.size(), title.data());
        put(atom(c, "_NET_WM_NAME"), atom(c, "UTF8_STRING"), 8, title.size(), title.data());
        put(XCB_ATOM_WM_CLASS, XCB_ATOM_STRING, 8, cls.size(), cls.data());
        put(protocols_, XCB_ATOM_ATOM, 32, 1, &delete_);
        read_keys();
        if (centred) {
            input.mouse_x = float(w) / 2.0f;
            input.mouse_y = float(h) / 2.0f;
        }
        xcb_map_window(c, id_);
        xcb_flush(c);
    }

    ~XcbWindow() override {
        if (blank_) xcb_free_cursor(c_, blank_);
        xcb_destroy_window(c_, id_);
        xcb_disconnect(c_);
    }

    NativeHandle handle() const override { return NativeHandle{c_, nullptr, id_}; }

    bool client_size(int& w, int& h) const override {
        w = w_;
        h = h_;
        return true;
    }

    void pump() override {
        const std::size_t waited = events_.size();
        while (xcb_generic_event_t* e = xcb_poll_for_event(c_)) events_.push_back(owned(e));
        static const bool old = std::getenv("OMC_KEY_AGAIN_OLD") != nullptr, quick_old = std::getenv("OMC_QUICK_CLICK_OLD") != nullptr;
        const std::size_t later = !old && events_.size() > waited && (events_.back()->response_type & 0x7F) == XCB_KEY_RELEASE;
        std::uint32_t turned = 0;
        while (events_.size() > later) {
            if (!quick_old && next_frame(*events_.front(), turned)) break;
            const Reply<xcb_generic_event_t> e = std::move(events_.front());
            events_.pop_front();
            if (events_.size() > later && repeats(e.get(), events_.front().get())) {
                take_key(*reinterpret_cast<const xcb_key_press_event_t*>(events_.front().get()), true, true);
                events_.pop_front();
            } else {
                take(e.get());
            }
        }
        if (xcb_connection_has_error(c_)) input.quit = true;
    }

    void after_pump() override {
        show_cursor();
        if (display_modes_old() || !display_) return;
        if (info_.client_w != w_ || info_.client_h != h_) read_display();
        const DisplayWish wish = display_control().current(display_clock_ms());
        if (wish.mode < 0 || wish == applied_) return;
        const bool sized = wish.window_w != applied_.window_w || wish.window_h != applied_.window_h || wish.window_pick != applied_.window_pick;
        set_full(wish.mode != kDisplayWindowed);
        if (wish.mode == kDisplayWindowed && sized && wish.window_w > 0 && wish.window_h > 0) {
            const std::uint32_t size[] = {std::uint32_t(wish.window_w), std::uint32_t(wish.window_h)};
            xcb_configure_window(c_, id_, XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, size);
        }
        applied_ = wish;
        input.resized = true;
        xcb_flush(c_);
    }

    void open_display() override {
        display_ = true;
        applied_.mode = kDisplayWindowed;
        read_display();
    }

    void close_display() override { display_ = false; }

    bool change_mode(int mode) override {
        if (!display_modes_old() || mode < 0 || mode == mode_) return false;
        set_full(mode != kDisplayWindowed);
        xcb_flush(c_);
        mode_ = mode;
        return true;
    }

private:
    void put(xcb_atom_t name, xcb_atom_t type, std::uint8_t format, std::size_t n, const void* data) {
        xcb_change_property(c_, XCB_PROP_MODE_REPLACE, id_, name, type, format, std::uint32_t(n), data);
    }

    void read_keys() {
        const xcb_setup_t* setup = xcb_get_setup(c_);
        first_key_ = setup->min_keycode;
        const auto r = owned(xcb_get_keyboard_mapping_reply(
            c_, xcb_get_keyboard_mapping(c_, setup->min_keycode, std::uint8_t(setup->max_keycode - setup->min_keycode + 1)), nullptr));
        if (!r) return;
        per_key_ = r->keysyms_per_keycode;
        const xcb_keysym_t* s = xcb_get_keyboard_mapping_keysyms(r.get());
        syms_.assign(s, s + xcb_get_keyboard_mapping_keysyms_length(r.get()));
    }

    xcb_keysym_t sym(xcb_keycode_t key, int column) const {
        const std::size_t at = std::size_t(key - first_key_) * std::size_t(per_key_) + std::size_t(column);
        return key >= first_key_ && column < per_key_ && at < syms_.size() ? syms_[at] : 0;
    }

    xcb_keysym_t typed(xcb_keycode_t key, std::uint16_t state) const {
        const xcb_keysym_t pad = sym(key, 1);
        if (pad >= kPadFirst && pad <= kPad9 && (state & XCB_MOD_MASK_2)) return pad;
        const int base = state & XCB_MOD_MASK_5 ? 4 : (state >> 13) & 3 ? 2 : 0;
        const bool shift = (state & XCB_MOD_MASK_SHIFT) != 0;
        xcb_keysym_t s = sym(key, base + int(shift));
        if (!s) s = sym(key, base);
        if (!s && base == 4) s = sym(key, int(shift));
        if (!(state & XCB_MOD_MASK_LOCK)) return s;
        if (s >= 'a' && s <= 'z') return s - 'a' + 'A';
        if (s >= 'A' && s <= 'Z') return s - 'A' + 'a';
        return s;
    }

    static bool repeats(const xcb_generic_event_t* a, const xcb_generic_event_t* b) {
        if ((a->response_type & 0x7F) != XCB_KEY_RELEASE || (b->response_type & 0x7F) != XCB_KEY_PRESS) return false;
        const auto* up = reinterpret_cast<const xcb_key_release_event_t*>(a);
        const auto* down = reinterpret_cast<const xcb_key_press_event_t*>(b);
        return up->detail == down->detail && up->time == down->time;
    }

    static bool next_frame(const xcb_generic_event_t& e, std::uint32_t& turned) {
        const int type = e.response_type & 0x7F;
        if (type == XCB_MOTION_NOTIFY) return turned != 0;
        if (type != XCB_BUTTON_PRESS && type != XCB_BUTTON_RELEASE) return false;
        const int button = reinterpret_cast<const xcb_button_press_event_t&>(e).detail;
        if ((button >= 4 && button <= 7) || button > 9) return false;
        const std::uint32_t bit = 1u << button;
        if (turned & bit) return true;
        turned |= bit;
        return false;
    }

    void take(const xcb_generic_event_t* e) {
        switch (e->response_type & 0x7F) {
            case XCB_KEY_PRESS: take_key(*reinterpret_cast<const xcb_key_press_event_t*>(e), true, false); break;
            case XCB_KEY_RELEASE: take_key(*reinterpret_cast<const xcb_key_press_event_t*>(e), false, false); break;
            case XCB_BUTTON_PRESS: take_button(reinterpret_cast<const xcb_button_press_event_t*>(e)->detail, true); break;
            case XCB_BUTTON_RELEASE: take_button(reinterpret_cast<const xcb_button_press_event_t*>(e)->detail, false); break;
            case XCB_MOTION_NOTIFY: {
                const auto* m = reinterpret_cast<const xcb_motion_notify_event_t*>(e);
                input.mouse_x = float(m->event_x);
                input.mouse_y = float(m->event_y);
                break;
            }
            case XCB_CONFIGURE_NOTIFY: {
                const auto* r = reinterpret_cast<const xcb_configure_notify_event_t*>(e);
                if (r->width != w_ || r->height != h_) input.resized = true;
                w_ = r->width;
                h_ = r->height;
                break;
            }
            case XCB_UNMAP_NOTIFY: input.minimized = true; break;
            case XCB_MAP_NOTIFY:
                input.minimized = false;
                input.resized = true;
                break;
            case XCB_FOCUS_IN: input.active = true; break;
            case XCB_FOCUS_OUT: release_all(); break;
            case XCB_MAPPING_NOTIFY: read_keys(); break;
            case XCB_CLIENT_MESSAGE: {
                const auto* m = reinterpret_cast<const xcb_client_message_event_t*>(e);
                if (m->type == protocols_ && m->data.data32[0] == delete_) input.quit = true;
                break;
            }
            default: break;
        }
    }

    void take_button(int button, bool down) {
        switch (button) {
            case 1: input.left = down; break;
            case 2: input.middle = down; break;
            case 3: input.right = down; break;
            case 4: if (down) input.wheel += 1.0f; break;
            case 5: if (down) input.wheel -= 1.0f; break;
            case 8: input.side[0] = down; break;
            case 9: input.side[1] = down; break;
            default: break;
        }
    }

    void take_key(const xcb_key_press_event_t& e, bool down, bool repeat) {
        const xcb_keysym_t s = sym(e.detail, 0);
        if (down && !(e.state & (XCB_MOD_MASK_CONTROL | XCB_MOD_MASK_1)))
            if (const std::uint32_t cp = code_point(typed(e.detail, e.state))) put_utf8(input.text, cp);
        omc::platform::take_key(input, {key_token(s), move_name(s, sym(e.detail, 1)), s >= 'a' && s <= 'z' ? char(s - 'a' + 'A') : char(0), s == kEscape, down, repeat});
        hold(s, down);
    }

    void hold(xcb_keysym_t s, bool down) {
        switch (s) {
            case kUp: input.pan_up = down; break;
            case kDown: input.pan_down = down; break;
            case kLeft: input.pan_left = down; break;
            case kRight: input.pan_right = down; break;
            case kInsert: input.orbit_left = down; break;
            case kDelete: input.orbit_right = down; break;
            case 't': input.train = down; break;
            case 'b': input.build = down; break;
            case 'h': input.hold = down; break;
            case 'x': input.stop = down; break;
            case 'p': input.patrol = down; break;
            case kF4: input.debug = down; break;
            case kCtrlL: case kCtrlR: input.ctrl = down; break;
            case kShiftL: case kShiftR: input.shift = down; break;
            case kAltL: case kAltR: input.alt = down; break;
            default:
                if (s >= '0' && s <= '9') input.num[s - '0'] = down;
                break;
        }
    }

    void release_all() {
        input.active = false;
        for (const xcb_keysym_t s : {kUp, kDown, kLeft, kRight, kInsert, kDelete, kF4, kCtrlL, kShiftL, kAltL}) hold(s, false);
        for (const char s : {'t', 'b', 'h', 'x', 'p', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9'}) hold(xcb_keysym_t(s), false);
        input.left = input.right = input.middle = input.side[0] = input.side[1] = false;
    }

    void show_cursor() {
        const bool hidden = g_cursor_hidden.load();
        if (hidden == cursor_hidden_) return;
        cursor_hidden_ = hidden;
        if (hidden && !blank_) {
            const xcb_pixmap_t bits = xcb_generate_id(c_);
            const xcb_gcontext_t gc = xcb_generate_id(c_);
            const xcb_rectangle_t dot{0, 0, 1, 1};
            const std::uint32_t zero = 0;
            xcb_create_pixmap(c_, 1, bits, id_, 1, 1);
            xcb_create_gc(c_, gc, bits, XCB_GC_FOREGROUND, &zero);
            xcb_poly_fill_rectangle(c_, bits, gc, 1, &dot);
            blank_ = xcb_generate_id(c_);
            xcb_create_cursor(c_, blank_, bits, bits, 0, 0, 0, 0, 0, 0, 0, 0);
            xcb_free_gc(c_, gc);
            xcb_free_pixmap(c_, bits);
        }
        const std::uint32_t cursor = hidden ? blank_ : std::uint32_t(XCB_CURSOR_NONE);
        xcb_change_window_attributes(c_, id_, XCB_CW_CURSOR, &cursor);
        xcb_flush(c_);
    }

    void set_full(bool full) {
        xcb_client_message_event_t m{};
        m.response_type = XCB_CLIENT_MESSAGE;
        m.format = 32;
        m.window = id_;
        m.type = state_;
        m.data.data32[0] = full ? 1 : 0;
        m.data.data32[1] = full_;
        m.data.data32[3] = 1;
        xcb_send_event(c_, 0, screen_->root, XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY, reinterpret_cast<const char*>(&m));
    }

    void read_display() {
        info_.desktop = ScreenMode{screen_->width_in_pixels, screen_->height_in_pixels, 0};
        info_.work_w = info_.desktop.w;
        info_.work_h = info_.desktop.h;
        const auto r = owned(xcb_get_property_reply(c_, xcb_get_property(c_, 0, screen_->root, atom(c_, "_NET_WORKAREA"), XCB_ATOM_CARDINAL, 0, 4), nullptr));
        if (r && r->format == 32 && xcb_get_property_value_length(r.get()) == 16) {
            const auto* area = static_cast<const std::uint32_t*>(xcb_get_property_value(r.get()));
            info_.work_w = int(area[2]);
            info_.work_h = int(area[3]);
        }
        info_.client_w = w_;
        info_.client_h = h_;
        display_control().set_info(info_);
    }

    xcb_connection_t* c_;
    xcb_screen_t* screen_;
    xcb_window_t id_;
    int w_, h_;
    xcb_atom_t protocols_ = 0, delete_ = 0, state_ = 0, full_ = 0;
    xcb_cursor_t blank_ = 0;
    bool cursor_hidden_ = false, display_ = false;
    int mode_ = kDisplayWindowed;
    xcb_keycode_t first_key_ = 0;
    int per_key_ = 0;
    std::vector<xcb_keysym_t> syms_;
    std::deque<Reply<xcb_generic_event_t>> events_;
    DisplayInfo info_;
    DisplayWish applied_;
};

bool wait_event(xcb_connection_t* c, std::chrono::steady_clock::time_point until) {
    const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()).count();
    pollfd p{xcb_get_file_descriptor(c), POLLIN, 0};
    return left > 0 && ::poll(&p, 1, int(left)) > 0;
}

std::string read_selection(xcb_connection_t* c, xcb_window_t window) {
    const xcb_atom_t text = atom(c, "UTF8_STRING"), into = atom(c, "OMC_CLIPBOARD");
    xcb_convert_selection(c, window, atom(c, "CLIPBOARD"), text, into, XCB_CURRENT_TIME);
    xcb_flush(c);
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    for (;;) {
        const auto e = owned(xcb_poll_for_event(c));
        if (!e) {
            if (xcb_connection_has_error(c) || !wait_event(c, until)) return {};
            continue;
        }
        if ((e->response_type & 0x7F) != XCB_SELECTION_NOTIFY) continue;
        if (reinterpret_cast<const xcb_selection_notify_event_t*>(e.get())->property == XCB_ATOM_NONE) return {};
        const auto r = owned(xcb_get_property_reply(c, xcb_get_property(c, 1, window, into, text, 0, UINT32_MAX / 4), nullptr));
        if (!r || r->type != text) return {};
        return std::string(static_cast<const char*>(xcb_get_property_value(r.get())), std::size_t(xcb_get_property_value_length(r.get())));
    }
}

}

bool host_wait_for_window() { return true; }

std::unique_ptr<AppWindow> host_open_window(WindowKind kind, int w, int h, std::string& error) {
    int number = 0;
    xcb_connection_t* c = xcb_connect(nullptr, &number);
    xcb_screen_t* screen = xcb_connection_has_error(c) ? nullptr : find_screen(c, number);
    if (!screen) {
        xcb_disconnect(c);
        error = "no X display to open a window on";
        return nullptr;
    }
    const bool game = kind == WindowKind::Game;
    const std::string title = game ? std::string(identity::kName) + " " + kVersion : std::string(identity::kName) + " render";
    return std::make_unique<XcbWindow>(c, screen, w, h, title, game);
}

void host_hide_cursor(bool hidden) { g_cursor_hidden.store(hidden); }

std::string host_clipboard() {
    int number = 0;
    xcb_connection_t* c = xcb_connect(nullptr, &number);
    std::string out;
    if (xcb_screen_t* screen = xcb_connection_has_error(c) ? nullptr : find_screen(c, number)) {
        const xcb_window_t window = xcb_generate_id(c);
        xcb_create_window(c, XCB_COPY_FROM_PARENT, window, screen->root, 0, 0, 1, 1, 0, XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT, 0, nullptr);
        out = read_selection(c, window);
    }
    xcb_disconnect(c);
    return out;
}

const char* host_surface_extension() { return VK_KHR_XCB_SURFACE_EXTENSION_NAME; }

VkSurfaceKHR host_create_surface(VkInstance instance, const NativeHandle& handle) {
    VkXcbSurfaceCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR;
    sci.connection = static_cast<xcb_connection_t*>(handle.system);
    sci.window = handle.id;
    VkSurfaceKHR s = VK_NULL_HANDLE;
    if (vkCreateXcbSurfaceKHR(instance, &sci, nullptr, &s) != VK_SUCCESS) return VK_NULL_HANDLE;
    return s;
}

}
