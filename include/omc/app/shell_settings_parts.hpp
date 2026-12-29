#pragma once

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "omc/app/shell_retail.hpp"
#include "omc/app/shell_screens.hpp"
#include "omc/app/ui_settings.hpp"

namespace omc::app::shell::settings_ui {

namespace v2 = theme::v2;

enum Tab { kGameplay, kVideo, kAudio, kPerformance, kGameData, kTabCount };

struct RowInfo {
    std::string id;
    std::string name;
    std::string help;
    std::string dflt;
    std::string applies;
};

constexpr float kRowX = 88.0f;
constexpr float kRowW = 1301.0f;
constexpr float kRowY = 232.0f;
constexpr float kRowPitch = 72.0f;
constexpr float kRowH = 64.0f;
constexpr float kControlW = 560.0f;
constexpr float kPad = 24.0f;
constexpr float kGlueControlW = 700.0f;

struct Page {
    Ui& ui;
    ShellCtx& ctx;
    std::vector<RowInfo> rows;
    int line = 1;
    float control_w = kControlW;

    Rect row_rect(int i) const { return ui.at(kRowX, kRowY + kRowPitch * float(i), kRowW, kRowH); }
    Rect control_rect(int i) const { return ui.at(kRowX + kRowW - control_w - kPad, kRowY + kRowPitch * float(i), control_w, kRowH); }

    Rect row(const RowInfo& info) {
        const int i = int(rows.size());
        rows.push_back(info);
        const Rect r = row_rect(i);
        const Rect c = control_rect(i);
        ui.text(Rect{r.x0 + ui.px(kPad), r.y0, c.x0 - ui.px(kPad), r.y1}, info.name, v2::kBody, v2::kTextHi);
        ui.fill(Rect{r.x0, r.y1 + ui.px(4.0f), r.x1, r.y1 + ui.px(4.0f) + line}, v2::kLine1);
        ui.publish_region("settings/row/" + info.id, r, info.name);
        return c;
    }

    void changed(const std::string& id) {
        ui.state().str["settings/help"] = id;
        ctx.apply_settings();
    }
};

constexpr int kTabNone = -1;
constexpr int kTabHotkeys = -2;
constexpr int kTabClientPerf = 100;
constexpr int kTabClientGameplay = 101;
constexpr int kTabOverlay = 102;
constexpr int kTabInput = 110, kTabColor = 111, kTabSocial = 112, kTabLanguage = 113, kTabObserver = 114;

struct GameRow {
    const char* frame;
    const char* id;
};

bool options_controls_old();
bool options_sidebar_old();
bool graphics_levels_old();

void saved(ShellCtx& ctx, bool ok);
void gameplay(Page& p, bool client_only = false);
void video(Page& p);
void audio(Page& p);
void performance(Page& p, bool client_only = false);
void game_data(Page& p);
void overlay_page(Page& p);
std::vector<std::string> tab_keys(int tab);
std::vector<std::string> all_glue_keys();
std::vector<std::string> gfx_keys();
std::vector<GameRow> graphics_rows(bool gfx_new);
std::vector<std::string> graphics_page(Ui& ui, ShellCtx& ctx, RetailGlue& rg, const std::vector<GameRow>& rows, const std::map<std::string, Rect>& bound, bool gfx_new);
bool settings_glue(Ui& ui, ShellCtx& ctx);

}
