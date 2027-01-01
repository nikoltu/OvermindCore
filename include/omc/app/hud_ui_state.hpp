#pragma once

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/window_film.hpp"
#include "omc/app/tech_pages.hpp"
#include "omc/ui/layout.hpp"

namespace omc::render {
struct InputState;
}

namespace omc::app {

struct MissionHooks;

inline bool hud_switch_set(const char* name) {
    const char* e = std::getenv(name);
    return e && *e && *e != '0';
}

struct HudMinimapUi {
    bool show_terrain = true;
    bool alliance_colors = false;
    bool ping_armed = false;
    struct Ping {
        float x = 0.0f, y = 0.0f;
        float age_s = 0.0f;
    };
    std::vector<Ping> pings;
};

struct HudSelectionUi {
    float glow_t = 0.0f;
    int alert_cycle = 0;
    int alert_count = 0;
};

struct HudTopbarUi {
    bool alliance_open = false;
};

struct HelpTutorials {
    int page = 0;
    std::int64_t chosen = 0, seen = 0;
    ui::Rect tabs[2];
    std::vector<std::pair<std::int64_t, ui::Rect>> rows;
    std::unique_ptr<WindowFilm> film;
    ui::Rect film_box;
    int shown_page(const MissionHooks& hooks) const;
    std::int64_t take(const render::InputState& in, const MissionHooks& hooks, bool& turned);
};

struct HudMenuUi {
    bool paused_by_key = false;
    bool message_log_open = false;
    bool help_open = false;
    std::int64_t tip_shown = 0;
    int tip_first = 0, tip_from = 0;
    float tip_drag_y = -1.0f;
    bool tip_more = false;
    float tip_pitch_px = 0.0f;
    int chat_close_px[4] = {0, 0, 0, 0};
    void show_help(std::int64_t tip, int page = 0);
    HelpTutorials tutorials;
    TechPages tech;
    void scroll_tips(const render::InputState& in);
    bool social_open = false;
    bool chat_panel_open = false;
    struct LogLine {
        std::string text;
        float game_seconds = 0.0f;
    };
    std::vector<LogLine> history;
};

enum class ChatRecipient { All, Allies };

struct HudChatUi {
    bool open = false;
    bool recipient_chosen = false;
    ChatRecipient recipient = ChatRecipient::All;
    std::string buffer;
    struct Line {
        int player = -1;
        ChatRecipient recipient = ChatRecipient::All;
        std::string text;
        float ttl_s = 0.0f;
        float ttl0_s = 0.0f;
    };
    std::vector<Line> lines;
};

struct HudUiState {
    HudMinimapUi minimap;
    HudSelectionUi selection;
    HudTopbarUi topbar;
    HudMenuUi menu;
    HudChatUi chat;
};

}
