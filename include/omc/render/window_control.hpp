#pragma once

#include <atomic>
#include <cstdint>
#include <cstdlib>

namespace omc::render {

enum class WindowMode : int { Unset = -1, Windowed = 0, Borderless = 1, Exclusive = 2 };

enum class PresentChoice : int { Fifo = 0, Mailbox = 1, Immediate = 2 };

struct WindowControl {
    std::atomic<int> mode{int(WindowMode::Unset)};
    std::atomic<int> vsync{1};
    std::atomic<float> gamma{1.0f};
    std::atomic<bool> gamma_works{true};
};

inline WindowControl& window_control() {
    static WindowControl c;
    return c;
}

inline std::uint32_t overlay_cap_height() {
    static const std::uint32_t h = [] {
        const char* e = std::getenv("OMC_UI_CAP_HEIGHT");
        const int v = e ? std::atoi(e) : 0;
        return v >= 360 ? std::uint32_t(v) : std::uint32_t(900);
    }();
    return h;
}

inline bool overlay_cap_old() {
    static const bool old = std::getenv("OMC_UI_CAP_OLD") != nullptr;
    return old;
}

inline void overlay_extent(std::uint32_t w, std::uint32_t h, std::uint32_t& out_w, std::uint32_t& out_h) {
    out_w = w;
    out_h = h;
    if (overlay_cap_old() || h <= overlay_cap_height() || w == 0) return;
    out_h = overlay_cap_height();
    out_w = std::uint32_t((std::uint64_t(w) * overlay_cap_height() + h / 2) / h);
    if (out_w == 0) out_w = 1;
}

inline bool window_mode_covers_monitor(int mode) { return mode == int(WindowMode::Borderless) || mode == int(WindowMode::Exclusive); }

inline PresentChoice choose_present_mode(bool vsync, bool has_mailbox, bool has_immediate) {
    if (vsync) return PresentChoice::Fifo;
    if (has_immediate) return PresentChoice::Immediate;
    if (has_mailbox) return PresentChoice::Mailbox;
    return PresentChoice::Fifo;
}

}
