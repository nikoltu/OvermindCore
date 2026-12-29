#pragma once

#include <cstdint>

#include "omc/app/menu_frame.hpp"
#include "omc/render/input.hpp"

namespace omc::app {

struct DisplayQuestion {
    enum class Answer { None, Keep, Back };
    struct Places {
        ui::Rect box, keep, back;
    };
    static Places places(std::uint32_t w, std::uint32_t h, int finger);
    Answer input(const render::InputState& in, const Places& at);
    void paint(const MenuFrameTarget& t, const Places& at, RetailGlue* glue, int left_ms) const;

private:
    float mouse_x_ = -1.0f, mouse_y_ = -1.0f;
};

}
