#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>

namespace omc::app {

struct UiRepaint {
    bool partial = false;
    bool abort = false;
    bool bd_noted = false;
    bool check_pending = false;
    bool timed = false;
    std::uint64_t bd_notes = 0, scene_renders = 0;
    const void* bd_seen = nullptr;
    double bd_seen_t = -1.0;
    std::uint32_t bd_seen_w = 0, bd_seen_h = 0;
    const void* bd_full = nullptr;
    double bd_full_t = -1.0;
    std::uint32_t bd_full_w = 0, bd_full_h = 0;
    bool anim_any = false;
    int anim_x0 = 0, anim_y0 = 0, anim_x1 = 0, anim_y1 = 0;
    std::uint64_t full_count = 0, part_count = 0, verify_frames = 0, verify_px = 0;

    void note_backdrop(const void* f, double t, std::uint32_t w, std::uint32_t h) {
        bd_seen = f;
        bd_seen_t = t;
        bd_seen_w = w;
        bd_seen_h = h;
        bd_noted = true;
        ++bd_notes;
        if (partial && (f != bd_full || t != bd_full_t || w != bd_full_w || h != bd_full_h)) abort = true;
    }
    void keep_backdrop() {
        bd_full = bd_seen;
        bd_full_t = bd_seen_t;
        bd_full_w = bd_seen_w;
        bd_full_h = bd_seen_h;
    }
    void note_anim(int x0, int y0, int x1, int y1) {
        if (x1 <= x0 || y1 <= y0) return;
        if (!anim_any) {
            anim_x0 = x0, anim_y0 = y0, anim_x1 = x1, anim_y1 = y1;
            anim_any = true;
            return;
        }
        anim_x0 = std::min(anim_x0, x0);
        anim_y0 = std::min(anim_y0, y0);
        anim_x1 = std::max(anim_x1, x1);
        anim_y1 = std::max(anim_y1, y1);
    }
};

inline UiRepaint& ui_repaint() {
    static UiRepaint r;
    return r;
}

inline bool ui_repaint_old() {
    static const bool old = std::getenv("OMC_UI_REPAINT_OLD") != nullptr;
    return old;
}

inline bool ui_repaint_verify() {
    static const bool on = std::getenv("OMC_UI_REPAINT_VERIFY") != nullptr;
    return on;
}

}
