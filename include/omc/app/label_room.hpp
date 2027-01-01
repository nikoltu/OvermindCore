#pragma once

#include <vector>

#include "omc/ui/layout.hpp"

namespace omc::app {

inline constexpr float kLeastLabelFit = 0.6f;

bool label_fit_old();
void label_rooms(std::vector<ui::SolvedFrame>& frames, const std::vector<ui::PaintProps>& props, float canvas_w, float canvas_h);
void label_span(const ui::SolvedFrame& f, const ui::FontStyle& style, float k, int& x0, int& x1);
float label_height(const ui::SolvedFrame& f, const ui::FontStyle& style, float k, float box_h);

}
