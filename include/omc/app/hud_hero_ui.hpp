#pragma once

#include <cstdint>
#include <vector>

#include "omc/app/hud_render.hpp"
#include "omc/app/ui_icons.hpp"

namespace omc::app {

namespace hero_hud {

inline constexpr float kButtonFromRight = 64.0f;
inline constexpr float kButtonY = 541.0f;
inline constexpr float kButtonW = 56.0f;
inline constexpr float kButtonH = 50.0f;
inline constexpr float kButtonStackStep = 66.0f;
inline constexpr float kButtonRadius = 8.0f;
inline constexpr float kButtonBorder = 2.0f;
inline constexpr float kLifeBarGap = 3.0f;
inline constexpr float kLifeBarH = 6.0f;
inline constexpr float kKeyDx = 5.0f;
inline constexpr float kKeyDy = 3.0f;
inline constexpr float kKeyTextSize = 13.0f;
inline constexpr const char* kHotkey = "F3";

inline constexpr float kCellBorder = 2.0f;

inline constexpr std::uint8_t kCellRgb[3] = {255, 255, 255};
inline constexpr std::uint8_t kBorderRgb[3] = {90, 108, 124};
inline constexpr std::uint8_t kBorderLitRgb[3] = {190, 215, 235};
inline constexpr std::uint8_t kInsideRgb[3] = {14, 20, 27};
inline constexpr std::uint8_t kKeyRgb[3] = {235, 240, 236};
inline constexpr std::uint8_t kLifeRgb[3] = {40, 220, 60};
inline constexpr std::uint8_t kLifeBackRgb[3] = {10, 14, 12};

}

HudRect hero_button_rect(std::uint32_t view_w, std::uint32_t view_h, int index);
HudRect hero_button_touch_rect(std::uint32_t view_w, std::uint32_t view_h, const HudRect& button);
HudRect hero_life_rect(std::uint32_t view_h, const HudRect& button);
void hero_button_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const HudRect& r,
                      const IconAtlas::Icon* icon, const char* key, float life, bool lit);
void hero_cells_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const ConsolePanel* console,
                     const std::vector<bool>& heroes);

}
