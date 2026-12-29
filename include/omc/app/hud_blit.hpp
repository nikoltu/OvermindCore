#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "omc/app/ui_icons.hpp"

namespace omc::app::hud_blit {

struct Canvas {
    std::uint8_t* px = nullptr;
    int w = 0, h = 0;
};

struct Box {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

bool old_path();

void shrunk(const Canvas& c, const std::vector<double>& layer, const Box& at);
void tinted(const Canvas& c, const std::vector<float>& layer, const Box& at, const float tint[3]);
void nearest(const Canvas& c, const IconAtlas::Icon& ic, const Box& at);
void glow(const Canvas& c, const IconAtlas::Icon& ic, const Box& at, float strength, const float tint[3]);
void nine(const Canvas& c, const std::vector<float>& layer, const Box& at, const float mul[3], float add);
void ghost(const Canvas& c, const IconAtlas::Icon& ic, const Box& at);
void frame(const Canvas& c, const IconAtlas::Icon& ic, const Box& at, const int rgb[3]);

void over(std::uint8_t* base, const std::uint8_t* top, std::size_t pixels);

}
