#pragma once

#include <cstdlib>
#include <string>
#include <vector>

namespace omc::app {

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

struct HudMenuUi {
    bool paused_by_key = false;
    bool message_log_open = false;
    bool help_open = false;
    std::int64_t tip_shown = 0;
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
