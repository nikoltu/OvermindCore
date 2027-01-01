#pragma once

#include <atomic>

namespace omc::platform {

inline std::atomic<float>& screen_height_mm_ref() {
    static std::atomic<float> mm{0.0f};
    return mm;
}

inline float screen_height_mm() { return screen_height_mm_ref().load(); }

inline void set_screen_height_mm(float mm) { screen_height_mm_ref().store(mm > 0.0f ? mm : 0.0f); }

inline std::atomic<float>& screen_height_dp_ref() {
    static std::atomic<float> dp{0.0f};
    return dp;
}

inline float screen_height_dp() { return screen_height_dp_ref().load(); }

inline void set_screen_height_dp(float dp) { screen_height_dp_ref().store(dp > 0.0f ? dp : 0.0f); }

inline std::atomic<float>& screen_keyboard_ref() {
    static std::atomic<float> part{0.0f};
    return part;
}

inline float screen_keyboard() { return screen_keyboard_ref().load(); }

inline void set_screen_keyboard(float part) { screen_keyboard_ref().store(part > 0.0f && part < 0.9f ? part : 0.0f); }

inline std::atomic<float>& screen_corner_ref() {
    static std::atomic<float> part{0.0f};
    return part;
}

inline float screen_corner() { return screen_corner_ref().load(); }

inline void set_screen_corner(float part) { screen_corner_ref().store(part > 0.0f && part < 0.2f ? part : 0.0f); }

struct ScreenCover {
    float left = 0.0f, top = 0.0f, right = 0.0f, bottom = 0.0f;
};

inline std::atomic<float>& screen_cover_ref(int side) {
    static std::atomic<float> part[4] = {{0.0f}, {0.0f}, {0.0f}, {0.0f}};
    return part[side];
}

inline ScreenCover screen_cover() { return {screen_cover_ref(0), screen_cover_ref(1), screen_cover_ref(2), screen_cover_ref(3)}; }

inline void set_screen_cover(const ScreenCover& c) {
    const float v[4] = {c.left, c.top, c.right, c.bottom};
    for (int i = 0; i < 4; ++i) screen_cover_ref(i).store(v[i] > 0.0f && v[i] < 0.2f ? v[i] : 0.0f);
}

}
