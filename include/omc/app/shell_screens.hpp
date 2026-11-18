#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "omc/app/platform.hpp"
#include "omc/app/screen_router.hpp"
#include "omc/app/shell_ui.hpp"
#include "omc/app/shell_widgets.hpp"
#include "omc/app/ui_icons.hpp"
#include "omc/campaign/flow.hpp"
#include "omc/app/shell_retail.hpp"

namespace omc::app {
class FrontEnd;
class RetailGlue;
class PortraitCatalog;
struct PortraitRef;
struct ScoreRow;
struct MissionPanelRows {
    bool shown = false;
    std::map<std::string, std::string> text;
    std::vector<std::pair<std::string, std::string>> stats;
};

struct MissionObjectiveRow {
    std::string name;
    int state = 0;
    bool primary = true;
};
struct MatchPlayerCard {
    Race race = Race::Terran;
    int team = -1;
    MeleeSlot::Controller controller = MeleeSlot::Controller::AI;
    int difficulty = 0;
    bool won = false;
};
}

namespace omc::app::shell {

struct ShellCtx {
    FrontEnd& fe;
    ShellSettings& settings;
    ShellFx& fx;
    ScreenRouter& router;

    const std::vector<platform::MapEntry>& maps() const;
    int selected_map() const;
    void select_map(int index);
    const IconAtlas::Icon* map_preview(int index);
    const IconAtlas::Icon* map_thumb(int index);
    void warm_map_thumbs(int budget);
    void pick_maps_folder();
    bool team_color(int slot, theme::Rgb& out);
    int first_real_map() const;
    int setup_map() const;
    std::string map_title(int index) const;
    std::string map_display_name(int index);
    std::string stored_map_label() const;
    int map_by_title(const std::string& title) const;
    bool start_match(const char* via);
    bool start_selected_match(const char* via);
    const std::string& match_error() const;
    bool watch_replay(const std::string& path, const char* via);
    int ticks_per_second() const;
    struct LoadView {
        std::string map, stage;
        int map_index = 0;
        Race race[2] = {Race::Terran, Race::Terran};
        std::vector<MeleeSlot> players;
        bool replay = false;
        std::size_t done = 0, total = 0;
        float elapsed_ms = 0.0f;
        const campaign::MissionInfo* mission = nullptr;
    };
    LoadView loading() const;
    struct ResultView {
        bool decided = false, victory = false;
        std::string map, replay;
        long long ticks = 0;
        Race race[2] = {Race::Terran, Race::Terran};
        int tier = 0;
        const std::vector<ScoreRow>* score = nullptr;
        const std::vector<MatchPlayerCard>* players = nullptr;
        const campaign::MissionInfo* mission = nullptr;
        const std::vector<MissionObjectiveRow>* objectives = nullptr;
        const MissionPanelRows* panel = nullptr;
    };
    ResultView result() const;
    int lobby_format() const;
    bool set_lobby_format(int format);
    int lobby_rows() const;
    void lobby_row(int i, int& controller, int& race, int& difficulty, int& team) const;
    void set_lobby_row(int i, int controller, int race, int difficulty, int team);
    void prepare_custom_lobby();
    bool custom_match() const;
    const std::vector<std::string>& campaign_titles();
    const std::vector<campaign::CampaignFlow>& campaign_flows();
    int selected_campaign() const;
    void select_campaign(int index);
    const campaign::MissionInfo* picked_mission() const;
    void pick_mission(const std::string& id);
    bool mission_open(const std::string& id) const;
    bool mission_done(const std::string& id) const;
    int campaign_difficulty() const;
    void set_campaign_difficulty(int d);
    bool start_mission(const char* via);
    bool leave_mission(const char* via);
    const IconAtlas::Icon* data_image(const std::string& path);
    struct RecordingRow {
        std::string path, name, date, map, matchup;
        long long ticks = 0;
        bool readable = false, map_missing = false;
    };
    std::vector<RecordingRow> recordings(bool saves);
    int selected_recording() const;
    void select_recording(int index);
    const std::string& replays_dir() const;
    const std::string& saves_dir() const;
    bool delete_recording(const std::string& path);
    bool resume_save(const std::string& path, const char* via);
    const std::string& about_notice() const;
    const std::string& config_file() const;
    bool open_folder(const std::string& path);
    bool has_folder_opener() const;
    int map_start_count(int index);
    std::string player_name() const;
    Race player_default_race() const;
    const IconAtlas::Icon* player_portrait();
    const IconAtlas::Icon* portrait(const PortraitRef& ref);
    const IconAtlas::Icon* portrait_texture(const std::string& name);
    const IconAtlas::Icon* ai_avatar();
    const IconAtlas::Icon* race_mark(LobbyRace race);
    PortraitCatalog& portraits();
    bool scan_portraits(int budget);
    void quit();
    void apply_settings();
    bool in_match() const;
    bool result_over_match() const;
    void close_result_dialog();
    const char* version() const;
    bool has_maps_folder_picker() const;
    bool has_arena() const;
    struct GameData {
        std::string version;
        bool valid = false, verified = false;
    };
    GameData game_data();
    RetailGlue* retail();
};

inline std::vector<std::vector<int>> team_columns(const std::vector<int>& teams) {
    std::vector<int> keys;
    std::vector<std::vector<int>> cols;
    for (std::size_t p = 0; p < teams.size(); ++p) {
        const int key = teams[p] >= 0 ? teams[p] : -(int(p) + 2);
        std::size_t c = 0;
        while (c < keys.size() && keys[c] != key) ++c;
        if (c == keys.size()) {
            keys.push_back(key);
            cols.emplace_back();
        }
        cols[c].push_back(int(p));
    }
    return cols;
}
inline std::string format_label(const std::vector<std::vector<int>>& cols) {
    bool singles = true;
    for (const auto& c : cols) singles = singles && c.size() == 1;
    if (singles && cols.size() > 2) return "FFA";
    std::string s;
    for (std::size_t i = 0; i < cols.size(); ++i) s += (i ? "V" : "") + std::to_string(cols[i].size());
    return s;
}

using ScreenFn = bool (*)(Ui&, ShellCtx&);
ScreenFn screen_fn(ScreenId id);

enum ChromeFlag : unsigned {
    kChromeBack = 1u,
    kChromePlate = 2u,
    kChromeHome = 4u,
    kChromeBare = 8u,
};
bool chrome(Ui& ui, ShellCtx& ctx, const std::string& title, unsigned flags, const std::string& legend = {});
void toasts(Ui& ui, ShellCtx& ctx);

enum class Confirm { None, Yes, No };
Confirm confirm(Ui& ui, const std::string& id, const std::string& title, const std::string& body, const std::string& no_label,
                const std::string& yes_label, bool danger = false);

bool screen_home(Ui&, ShellCtx&);
bool screen_setup(Ui&, ShellCtx&);
bool screen_loading(Ui&, ShellCtx&);
bool screen_result(Ui&, ShellCtx&);
bool screen_score(Ui&, ShellCtx&);
bool screen_result_dialog(Ui&, ShellCtx&);
bool result_dialog_old();
bool screen_loading_glue(Ui&, ShellCtx&);
bool loading_glue_old();
bool home_glue_old();
bool nav_edges_old();
bool lobby_glue_old();
bool lobby_glue_layout(Ui& ui, ShellCtx& ctx);
bool screen_score_glue(Ui&, ShellCtx&);
bool score_glue_old();
bool screen_settings(Ui&, ShellCtx&);
bool screen_profile(Ui&, ShellCtx&);
bool screen_portraits(Ui&, ShellCtx&);
bool screen_replays(Ui&, ShellCtx&);
bool screen_about(Ui&, ShellCtx&);
bool screen_widgets(Ui&, ShellCtx&);
bool screen_custom(Ui&, ShellCtx&);
bool screen_campaign(Ui&, ShellCtx&);
bool screen_campaign_difficulty(Ui&, ShellCtx&);
bool screen_lan(Ui&, ShellCtx&);

std::string plain_text(const std::string& s);
int text_block(Ui& ui, Rect r, const std::string& s, theme::Type role, theme::Rgb c, int line_h);
bool campaign_layout_old();
Rect frame_rect(const ui::Rect& r);
ui::FontStyle campaign_style(RetailGlue& rg, const std::string& name);
int retail_text(Ui& ui, RetailGlue& rg, Rect r, const std::string& s, const std::string& style, bool wrap,
                const theme::Rgb* ink = nullptr, const Align* align = nullptr);
void paint_campaign_scene(Ui& ui, RetailGlue& rg, const RetailGlue::Scene& sc, const std::vector<std::string>& skip,
                          const std::map<std::string, ui::FrameLook>& looks = {}, int only_subtree = -1);
void campaign_labels(Ui& ui, RetailGlue& rg, const RetailGlue::Scene& sc, const std::map<std::string, std::string>& text);
bool map_picker(Ui& ui, ShellCtx& ctx, const std::string& key);
void slot_rows(Ui& ui, ShellCtx& ctx, bool custom);
std::string team_matchup(const ShellCtx& ctx);

}
