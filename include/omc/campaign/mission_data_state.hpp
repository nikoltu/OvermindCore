#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "omc/campaign/per_player.hpp"
#include "omc/script/state.hpp"

namespace omc::script {
class Vm;
}

namespace omc::campaign {

inline constexpr std::int32_t kBoardHeaderRow = -1;
inline constexpr std::int32_t kBoardEvery = -2;
inline constexpr std::int32_t kBoardGroupColumn = -3;
inline constexpr std::int32_t kBoardMostCells = 256;
inline constexpr PlayerMask kEveryPlayer = ~PlayerMask(0);

enum class BoardPart : std::uint8_t { Title = 1, MinimizeButton = 2, Minimized = 3, Header = 4, Sorted = 5 };

struct ScriptBoardLook {
    std::int64_t text_color = 0;
    std::int32_t font_size = 0, align = 0;
    std::string icon_left, icon_right;
    bool bar = false;
    std::int64_t bar_min = 0, bar_max = 0, bar_value = 0;
    std::map<std::int32_t, std::int64_t> bar_colors;
};

struct ScriptBoard {
    std::int32_t cols = 0, rows = 0;
    std::string name;
    std::uint32_t players = 0;
    std::map<std::pair<std::int32_t, std::int32_t>, std::string> text;
    std::array<PlayerMask, 5> parts{kEveryPlayer, kEveryPlayer, 0, kEveryPlayer, 0};
    std::int64_t name_color = 0;
    std::int32_t groups = 0;
    std::map<std::int32_t, std::int32_t> column_widths;
    std::map<std::int32_t, std::int32_t> row_groups;
    std::map<std::pair<std::int32_t, std::int32_t>, ScriptBoardLook> looks;

    PlayerMask& part(BoardPart p) { return parts[std::size_t(p) - 1]; }
    bool has(BoardPart p, int player) const { return (parts[std::size_t(p) - 1] & player_bit(player)) != 0; }
};

struct ScriptTimerWindow {
    std::int64_t timer = 0;
    std::string title;
    bool shown = false, elapsed = false;
    PlayerMask players = 0;
    std::int32_t style = 0;
    std::string format;
    std::map<std::int32_t, std::pair<std::int64_t, std::int64_t>> colors;
};

bool timer_window_seconds(const script::Vm& vm, const ScriptTimerWindow& w, double& seconds);
std::string timer_window_clock(double seconds);

struct MissionDataState {
    std::map<std::string, std::string> catalog_values;
    std::map<std::int32_t, ScriptBoard> boards;
    std::map<std::int32_t, ScriptTimerWindow> timer_windows;
    std::int32_t next_board = 1, last_board = 0;
    std::int32_t next_window = 1, last_window = 0;

    bool empty() const { return catalog_values.empty() && boards.empty() && timer_windows.empty() && next_board == 1 && next_window == 1; }
    void save(script::StateWriter& w) const;
    bool restore(script::StateReader& r);
};

}
