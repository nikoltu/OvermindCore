#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "omc/script/state.hpp"

namespace omc::campaign {

struct ScriptBoard {
    std::int32_t cols = 0, rows = 0;
    std::string name;
    std::uint32_t players = 0;
    std::map<std::pair<std::int32_t, std::int32_t>, std::string> text;
};

struct ScriptTimerWindow {
    std::int64_t timer = 0;
    std::string title;
    bool shown = false, elapsed = false;
};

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
