#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/app/shell_widgets.hpp"
#include "omc/platform/screen_size.hpp"
#include "omc/platform/touch_gestures.hpp"
#include "omc/render/input.hpp"

namespace omc::app {

omc::platform::ScreenCover menu_cover();

class ShellSettings;
}

namespace omc::app::shell {

inline constexpr char kShellScaleKey[] = "display.shell_scale";
inline constexpr int kShellScaleAuto = 0;
inline constexpr int kShellScaleOptions[3] = {100, 125, 150};

inline constexpr float kTouchRowMm = 9.0f;
inline constexpr float kTouchLeastMm = 7.0f;
inline constexpr float kListRowMm = 7.0f;
inline constexpr float kSmallLetterMm = 2.0f;
inline constexpr float kRowUnits = 56.0f;
inline constexpr float kSmallLetterUnits = 14.0f;
inline constexpr float kAutoScaleMax = 2.0f;
inline constexpr float kScaleMax = 3.0f;
inline constexpr float kPageAspect = 16.0f / 9.0f;
inline constexpr float kTouchRowDp = 48.0f;
inline constexpr float kTouchPageAspect = 1.6f;

int shell_scale_option(const ShellSettings& settings);
float shell_auto_scale(float screen_height_mm);
float shell_scale(float screen_height_mm, int option_percent);

int touch_list_row(float mm_per_px, bool touch);

struct ShellPage {
    std::uint32_t view_w = 0, view_h = 0, w = 0, h = 0;
    int x = 0, y = 0;
    std::uint32_t see_w = 0, see_h = 0;
    bool zoomed() const { return w != view_w || h != view_h || see_w != view_w || see_h != view_h; }
};

ShellPage shell_page(std::uint32_t view_w, std::uint32_t view_h, float scale);

bool page_tall_old();
bool touch_fit(bool touch, int option_percent);
ShellPage touch_page(std::uint32_t view_w, std::uint32_t view_h, float mm_per_px, bool own_rows, const omc::platform::ScreenCover& cover);

class TouchRest {
public:
    render::InputState map(const render::InputState& in, bool touch);

private:
    bool seen_ = false, down_ = false;
    float x_ = 0.0f, y_ = 0.0f;
};

class ShellPager {
public:
    render::InputState map(const render::InputState& in, const ShellPage& page, UiState& st, float mm_per_px, bool touch = false);
    void after_input(std::vector<Control> controls) { controls_ = std::move(controls); }
    void enter(int page_key);
    bool wants_rects(const UiState& st);
    void follow(const ShellPage& page, const UiState& st, const std::vector<Control>& controls);
    void show(const ShellPage& page, Rect r);
    bool measured(const ShellPage& page, const UiState& st, const std::vector<Control>& controls, int x0, int x1);
    Rect window(const ShellPage& page);
    void load(const ShellPage& page, const std::vector<std::uint8_t>& view, std::vector<std::uint8_t>& canvas);
    void bars(const ShellPage& page, std::vector<std::uint8_t>& view);
    void store(const ShellPage& page, const std::vector<std::uint8_t>& canvas, std::vector<std::uint8_t>& view);
    std::string signature() const;

private:
    enum class Drag { None, Undecided, Scroll, Control, Caught };
    void clamp(const ShellPage& page);
    bool can_scroll(const ShellPage& page, float dx, float dy) const;
    void sideways(const ShellPage& page, float& lo, float& hi) const;
    void scroll_by(const ShellPage& page, UiState& st, float dx, float dy, bool pass_on = true);
    void glide(const ShellPage& page, UiState& st, float dt);
    std::string list_under(const UiState& st, float x, float y) const;
    void scroll_drop(UiState& st, float dy);
    void snap(const UiState& st, float x, float y, float mm_per_px);

    float x_ = 0.0f, y_ = 0.0f;
    int page_key_ = -1;
    Drag drag_ = Drag::None;
    bool down_ = false;
    float start_x_ = 0.0f, start_y_ = 0.0f, last_x_ = 0.0f, last_y_ = 0.0f;
    float snap_x_ = 0.0f, snap_y_ = 0.0f;
    std::string list_;
    float list_rest_ = 0.0f;
    bool drop_ = false;
    float drop_at_ = 0.0f;
    float speed_x_ = 0.0f, speed_y_ = 0.0f, clock_ = 0.0f;
    std::uint32_t see_h_ = 0;
    std::uint32_t sized_w_ = 0, sized_h_ = 0;
    bool span_known_ = false, centred_ = false;
    int span_x0_ = 0, span_x1_ = 0;
    std::string span_modal_;
    std::uint32_t span_page_ = 0;
    std::string shown_key_;
    std::vector<Control> controls_;
};

}
