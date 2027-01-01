#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "omc/campaign/dialog_system.hpp"
#include "omc/ui/layout.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::render {
class OverlayFont;
}

namespace omc::app {

struct UiWords {
    std::string text, style;
    campaign::DialogColor color;
    const char* across = "Left";
    const char* down = "Top";
    bool off = false, dull = false, wrap = true, tail = false;
    int height = 0;
    int shadow = -1;
};

struct UiPageHost {
    std::function<ui::PaintImage(const std::string& ref)> image;
    std::function<const render::OverlayFont*(const std::string& font)> font;
    const ui::StyleSet* styles = nullptr;
    std::string text_style;
};

struct UiSize {
    float w = 0.0f, h = 0.0f;
};

ui::Rect place_rect(const ui::Rect& in, campaign::DialogAnchor at, campaign::DialogAnchor own, float x, float y, float w, float h);
ui::Rect place_inside(const ui::Rect& in, campaign::DialogAnchor at, float x, float y, float w, float h);
UiSize measure_words(const UiPageHost& host, const UiWords& words, float scale, float most_width);

float script_canvas_scale(std::uint32_t view_w, std::uint32_t view_h);

class UiPage {
public:
    void image(const ui::Rect& r, const campaign::DialogImage& image, float alpha, const campaign::DialogColor& tint, bool grey);
    void fill(const ui::Rect& r, std::uint8_t red, std::uint8_t green, std::uint8_t blue, float alpha);
    void box(const ui::Rect& r, const campaign::DialogImage& image, float alpha, const campaign::DialogColor& tint, bool grey, int shade);
    void words(const ui::Rect& r, UiWords words, float alpha);
    void paint(const UiPageHost& host, float scale, std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h) const;

private:
    std::vector<ui::SolvedFrame> frames_;
    std::vector<ui::PaintProps> props_;
    std::vector<UiWords> words_;
};

}
