#pragma once

#include <atomic>

namespace omc::platform {

inline std::atomic<float>& screen_height_mm_ref() {
    static std::atomic<float> mm{0.0f};
    return mm;
}

inline float screen_height_mm() { return screen_height_mm_ref().load(); }

inline void set_screen_height_mm(float mm) { screen_height_mm_ref().store(mm > 0.0f ? mm : 0.0f); }

}
