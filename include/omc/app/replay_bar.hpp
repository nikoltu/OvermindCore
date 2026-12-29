#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/app/menu_frame.hpp"
#include "omc/render/input.hpp"

namespace omc::app {

enum class ReplayAct : std::uint8_t { None, Pause, Slower, Faster, Restart, Back, Forward, Seek, List, View, Bars };

struct ReplaySeatRow {
    int seat = -1;
    std::string name;
    int minerals = 0, gas = 0;
    int supply_used = 0, supply_max = 0;
    int made = 0, lost = 0;
    std::uint8_t color[3] = {255, 255, 255};
};

struct ReplayBarView {
    int tick = 0, total = 0, per_second = 1;
    int view = -1;
    int target = -1;
    float progress = 1.0f;
    bool paused = false;
    bool complete = false;
    bool bars = false;
    std::vector<ReplaySeatRow> seats;
};

struct ReplayBarSpot {
    ReplayAct act = ReplayAct::None;
    int value = 0;
    ui::Rect rect{};
    std::string label, detail;
    bool on = false;
};

struct ReplayBarPlaces {
    ui::Rect panel{}, bar{}, touch{}, watched{};
    std::vector<ReplayBarSpot> spots;
};

struct ReplayBarCommand {
    ReplayAct act = ReplayAct::None;
    int value = 0;
};

class ReplayBar {
  public:
    static constexpr int kStepSeconds = 10;
    static std::string clock_text(int tick, int per_second);
    static bool own_row_old();

    ReplayBarPlaces places(std::uint32_t w, std::uint32_t h, const ui::Rect& panel, int finger, const omc::platform::ScreenCover& cover,
                           const ReplayBarView& v) const;
    ReplayBarCommand input(render::InputState& in, bool pressed, const ReplayBarPlaces& at, const ReplayBarView& v);
    void paint(RetailGlue* glue, const MenuFrameTarget& t, const ReplayBarPlaces& at, const ReplayBarView& v, bool bar_drawn) const;
    bool busy() const { return dragging_ || held_; }
    int shown_tick(const ReplayBarView& v) const;
    void reset() { *this = ReplayBar{}; }

  private:
    void paint_watched(RetailGlue* glue, const MenuFrameTarget& t, const ReplayBarPlaces& at, const ReplayBarView& v) const;
    ReplayBarCommand keys(render::InputState& in, const ReplayBarView& v);
    int tick_at(const ReplayBarPlaces& at, const ReplayBarView& v, float x) const;
    bool dragging_ = false;
    bool held_ = false;
    bool list_ = false;
    int drag_tick_ = 0;
    float mouse_x_ = -1.0f, mouse_y_ = -1.0f;
};

}
