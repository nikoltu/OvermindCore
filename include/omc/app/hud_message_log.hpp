#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "omc/app/hud_render.hpp"
#include "omc/app/mission_text.hpp"
#include "omc/render/input.hpp"

namespace omc::app {

enum class MatchLogKind { Alert, Chat, Caption };

struct MatchLogLine {
    MatchLogKind kind = MatchLogKind::Alert;
    int tick = 0;
    std::string who;
    std::string text;
    std::string channel;
    int ink = -1;
};

class MatchLog {
    friend struct MatchBytes;
public:
    static constexpr std::size_t kMaxLines = 100;

    void add(MatchLogKind kind, int tick, std::string who, std::string text, std::string channel = std::string(), int ink = -1);
    void see_captions(int tick, const MissionText& now);
    const std::deque<MatchLogLine>& lines() const { return lines_; }
    std::uint64_t added() const { return added_; }

private:
    std::deque<MatchLogLine> lines_;
    std::vector<MissionCaption> on_screen_;
    std::uint64_t added_ = 0;
};

const char* resource_empty_text(bool gas);

using TextWidth = std::function<int(const std::string&)>;
std::vector<std::string> wrap_text(const std::string& text, int width, const TextWidth& measure);

struct MatchLogRow {
    std::size_t line = 0;
    bool first = false;
    std::string text;
    int y = 0;
    bool last = false;
};

struct MatchLogRows {
    std::vector<MatchLogRow> all;
    int height = 0;
};

struct MatchLogTexts {
    std::string title, empty, close;
};

struct MatchLogLayout {
    HudRect panel, list, close;
    int em = 0, title_em = 0, row_h = 0, time_w = 0, inset = 0, gap = 0;
};

class RetailGlue;

bool message_log_old();
MatchLogLayout match_log_layout(std::uint32_t view_w, std::uint32_t view_h);

class MatchLogWindow {
public:
    void show_newest();
    bool input(const render::InputState& in, const MatchLog& log);
    void draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, const MatchLog& log, float mouse_x, float mouse_y,
              RetailGlue* glue = nullptr, const MatchLogTexts& texts = {});
    int scrolled_up() const { return up_; }

private:
    MatchLogRows rows(const MatchLogLayout& l, const MatchLog& log) const;
    void settle(const MatchLogLayout& l, const MatchLog& log, const MatchLogRows& rows);

    int up_ = 0;
    std::uint64_t seen_ = 0;
    bool dragging_ = false;
    float drag_y_ = 0.0f;
};

}
