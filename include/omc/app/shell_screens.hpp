#pragma once

#include "omc/platform/display_control.hpp"
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/platform.hpp"
#include "omc/app/screen_router.hpp"
#include "omc/app/collection_data.hpp"
#include "omc/app/shell_ui.hpp"
#include "omc/app/shell_widgets.hpp"
#include "omc/app/ui_icons.hpp"
#include "omc/campaign/flow.hpp"
#include "omc/campaign/screen_state.hpp"
#include "omc/app/shell_retail.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::app {
class FrontEnd;
class RetailGlue;
enum class MapKind;
class PortraitCatalog;
struct PortraitRef;
struct ScoreRow;
struct ChallengeInfo {
    std::string name, tip;
    int category = 0;
};
struct UnitTally;
enum class ScorePage;
struct MissionPanelRows {
    bool shown = false;
    std::map<std::string, std::string> text;
    std::vector<std::pair<std::string, std::string>> stats;
    std::vector<std::string> achievements;
    std::vector<std::string> uncounted;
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
    bool has_game_folder_picker() const;
    bool has_replays_folder_picker() const;
    std::string pick_game_folder();
    std::string pick_replays_folder();
    bool team_color(int slot, theme::Rgb& out);
    bool player_color(int player, theme::Rgb& out);
    int own_seat() const;
    std::string seat_name(int seat) const;
    int rival_seat() const;
    int first_real_map() const;
    int setup_map() const;
    std::string map_title(int index) const;
    std::string map_display_name(int index);
    std::string map_doc_info(int index, const std::string& key);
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
        float bar = 0.0f;
        const campaign::MissionInfo* mission = nullptr;
        std::string help;
    };
    LoadView loading() const;
    struct ResultView {
        bool decided = false, victory = false, draw = false, undecided = false;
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
    int colour_count();
    int seat_colour(int row) const;
    void set_seat_colour(int row, int colour);
    bool start_countdown() const;
    void lobby_row(int i, int& controller, int& race, int& difficulty, int& team) const;
    void set_lobby_row(int i, int controller, int race, int difficulty, int team);
    void prepare_custom_lobby();
    bool custom_match() const;
    bool custom_lobby_open() const;
    void set_custom_lobby_open(bool open);
    const std::vector<std::string>& campaign_titles();
    using ChallengeEntry = ChallengeInfo;
    const std::vector<ChallengeEntry>& challenges();
    const std::vector<campaign::CampaignFlow>& campaign_flows();
    const campaign::CampaignShown* campaign_shown(const std::string& campaign);
    AchievementCatalog& achievements();
    CollectionCatalog& collection();
    int selected_campaign() const;
    int campaign_view() const;
    void set_campaign_view(int view);
    void set_campaign_hover(int hero);
    bool campaign_hero_front(std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h);
    void select_campaign(int index);
    const campaign::MissionInfo* picked_mission() const;
    void pick_mission(const std::string& id);
    bool mission_open(const std::string& id) const;
    bool mission_done(const std::string& id) const;
    int campaign_difficulty() const;
    void set_campaign_difficulty(int d);
    bool start_mission(const char* via);
    std::string campaign_room();
    bool in_picked_campaign(const std::string& map_path);
    std::string left_game();
    bool continue_left_game();
    bool continue_to_room(const char* via = "Continue to story");
    bool begin_campaign(int difficulty);
    bool leave_mission(const char* via);
    bool can_play_again() const;
    bool play_mission_again();
    bool restart_mission();
    bool quit_campaign();
    bool open_saves_after_defeat();
    const IconAtlas::Icon* data_image(const std::string& path);
    struct RecordingRow {
        std::string path, name, date, map, matchup;
        long long ticks = 0;
        bool readable = false, map_missing = false;
        bool foreign = false;  // a file of the installed game in the player's own folder: listed, not playable here
        std::string kind;      // Campaign, Challenge, Multiplayer or empty
        std::string difficulty, image, version, campaign;
        bool other_campaign = false;
        std::string reason;
        bool autosave = false;
        bool old_build = false;
        struct Player {
            std::string name, race;
            int colour = 0;
        };
        std::vector<Player> players;
    };
    const IconAtlas::Icon* glue_image(const std::string& ref);
    const IconAtlas::Icon* achievement_image(const std::string& icon);
    std::vector<RecordingRow> recordings(bool saves);
    int selected_recording() const;
    void select_recording(int index);
    const std::string& replays_dir() const;
    const std::string& saves_dir() const;
    bool delete_recording(const std::string& path);
    void rescan_recordings();
    bool recordings_fresh() const;
    bool resume_save(const std::string& path, const char* via, std::string* why = nullptr);
    std::string save_as(const std::string& name, std::string* why);
    bool saves_over_match() const;
    std::string match_title() const;
    bool copy_save_to_replays(const std::string& path);
    const std::string& about_notice() const;
    const std::string& config_file() const;
    bool open_folder(const std::string& path);
    bool has_folder_opener() const;
    int map_start_count(int index);
    MapKind map_kind(int index);
    bool map_kind_known(int index) const;
    bool warm_map_kinds(int budget);
    bool can_import_maps() const;
    void import_maps();
    std::string player_name() const;
    Race player_default_race() const;
    const IconAtlas::Icon* player_portrait();
    const IconAtlas::Icon* player_portrait_framed();
    const IconAtlas::Icon* portrait(const PortraitRef& ref);
    const IconAtlas::Icon* portrait_texture(const std::string& name);
    const IconAtlas::Icon* ai_avatar();
    const IconAtlas::Icon* race_mark(LobbyRace race);
    PortraitCatalog& portraits();
    bool scan_portraits(int budget);
    void quit();
    void apply_settings();
    omc::platform::DisplayWish display_wish() const;
    void pick_display(const omc::platform::DisplayWish& wish);
    bool in_match() const;
    Race match_race() const;
    bool result_over_match() const;
    MatchResult::Outcome outcome() const;
    void close_result_dialog();
    float result_dialog_ms() const;
    void return_to_game();
    ScorePage score_page() const;
    void set_score_page(ScorePage p);
    const std::map<std::string, UnitTally>& score_units() const;
    const StatLog& match_statistics() const;
    std::string statistics_name(int player) const;
    int statistics_race(int player) const;
    std::string statistics_item_name(const std::string& id, StatKind kind) const;
    const IconAtlas::Icon* statistics_icon(const std::string& id, StatKind kind);
    std::string unit_name(const std::string& id) const;
    bool rename_last_replay(const std::string& name);
    const char* version() const;
    bool has_maps_folder_picker() const;
    bool has_arena() const;
    struct GameData {
        std::string version;
        bool valid = false, verified = false;
    };
    GameData game_data();
    RetailGlue* retail();
    const data::Catalog& catalog() const;
    bool install_has(const std::string& path) const;
    bool start_install_map(const std::string& map_path, const char* via);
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

const std::vector<std::pair<std::string, std::string>>& help_faq();

using ScreenFn = bool (*)(Ui&, ShellCtx&);
ScreenFn screen_fn(ScreenId id);

enum ChromeFlag : unsigned {
    kChromeBack = 1u,
    kChromePlate = 2u,
    kChromeHome = 4u,
    kChromeBare = 8u,
    kChromeFrame = 16u,
    kChromeEsc = 32u,
    kChromeNoHint = 64u,
};
unsigned menu_chrome_flags(bool with_back = false);
bool menu_chrome_old();
bool chrome(Ui& ui, ShellCtx& ctx, const std::string& title, unsigned flags, const std::string& legend = {});
// Draws the foreground layout's clock text again, above whatever has been painted since (a dialog's dimming layer).
void chrome_clock_on_top(Ui& ui, ShellCtx& ctx);
void chrome_front(Ui& ui, ShellCtx& ctx);
void chrome_chat_front(Ui& ui, ShellCtx& ctx);
void toasts(Ui& ui, ShellCtx& ctx);
bool undrawn_answers_old();
bool profile_old();
bool social_old();
void social_overlay(Ui& ui, ShellCtx& ctx);
bool screen_profile_window(Ui& ui, ShellCtx& ctx);
bool glue_menu_panel(Ui& ui, ShellCtx& ctx);
void menu_panel(Ui& ui, ShellCtx& ctx);
void open_menu_panel(Ui& ui);

enum class Confirm { None, Yes, No };
Confirm confirm(Ui& ui, const std::string& id, const std::string& title, const std::string& body, const std::string& no_label,
                const std::string& yes_label, bool danger = false);

bool load_failed_window(Ui& ui, std::string& text, bool start = false);
bool load_question_window(Ui& ui, std::string& text);
bool save_window_old();
bool data_setup_old();
bool folder_buttons_old();
bool screen_data_setup(Ui&, ShellCtx&);
bool screen_home(Ui&, ShellCtx&);
bool screen_setup(Ui&, ShellCtx&);
bool screen_loading(Ui&, ShellCtx&);
bool screen_result(Ui&, ShellCtx&);
bool screen_score(Ui&, ShellCtx&);
bool screen_result_dialog(Ui&, ShellCtx&);
bool screen_result_windows(Ui&, ShellCtx&);
bool result_dialog_old();
bool screen_loading_glue(Ui&, ShellCtx&);
bool loading_glue_old();
bool home_glue_old();
bool home_rows_old();
bool home_news_old();
bool home_party_old();
bool home_chat_old();
bool campaign_hub_old();
bool nav_edges_old();
bool vignette_old();
bool lobby_glue_old();
bool lobby_glue_layout(Ui& ui, ShellCtx& ctx);
bool screen_score_glue(Ui&, ShellCtx&);
bool score_glue_old();
bool options_glue_old();
bool options_chrome_old();
bool screen_settings(Ui&, ShellCtx&);
void apply_variables_graphics(ShellSettings& st);
int first_start_graphics(ShellSettings& st, const render::FirstLevel& pick);
bool screen_profile(Ui&, ShellCtx&);
bool screen_portraits(Ui&, ShellCtx&);
bool screen_replays(Ui&, ShellCtx&);
bool screen_about(Ui&, ShellCtx&);
bool screen_widgets(Ui&, ShellCtx&);
bool screen_custom(Ui&, ShellCtx&);
bool screen_campaign(Ui&, ShellCtx&);
bool screen_campaign_difficulty(Ui&, ShellCtx&);
bool screen_lan(Ui&, ShellCtx&);
int lobby_seated(const ShellCtx& ctx);
int lobby_teams_mode(const ShellCtx& ctx);
void lobby_set_teams_mode(ShellCtx& ctx, int mode);
bool lobby_window(Ui& ui, ShellCtx& ctx, bool versus = false);
bool lobby_window_old();
bool versus_old();
bool custom_pages_old();
bool screen_versus_ai(Ui&, ShellCtx&);
bool screen_custom_melee(Ui&, ShellCtx&);
bool screen_versus_training(Ui&, ShellCtx&);
bool screen_versus_teams(Ui&, ShellCtx&);
bool screen_versus_tournaments(Ui&, ShellCtx&);
bool screen_custom_lobbies(Ui&, ShellCtx&);
bool screen_custom_arcade(Ui&, ShellCtx&);
bool screen_custom_campaigns(Ui&, ShellCtx&);
bool screen_map_info(Ui&, ShellCtx&);
bool screen_collection(Ui&, ShellCtx&);
bool screen_coop(Ui&, ShellCtx&);
bool screen_coop_missions(Ui&, ShellCtx&);
// Collection and Co-op pages with the sub-navigation row in the chrome; the first drafts stay behind OMC_COLLECTION_PAGES_OLD / OMC_COOP_PAGES_OLD.
bool screen_collection_pages(Ui&, ShellCtx&);
bool screen_coop_pages(Ui&, ShellCtx&);
bool collection_pages_old();
bool coop_pages_old();
bool screen_help(Ui&, ShellCtx&);
bool screen_tutorial(Ui&, ShellCtx&);
bool screen_hotkeys(Ui&, ShellCtx&);
bool screen_friends(Ui&, ShellCtx&);
bool screen_challenges(Ui&, ShellCtx&);
bool screen_archives(Ui&, ShellCtx&);
bool screen_achievements(Ui&, ShellCtx&);
bool screen_ladders(Ui&, ShellCtx&);
bool screen_match_history(Ui&, ShellCtx&);
bool screen_load_game(Ui&, ShellCtx&);
const IconAtlas::Icon* file_row_icon(ShellCtx& ctx, const ShellCtx::RecordingRow& r, bool save);
void place_button_icon(RetailGlue& rg, RetailGlue::Scene& s, const char* button, const char* fallback_texture);

std::string plain_text(const std::string& s);
int text_block(Ui& ui, Rect r, const std::string& s, theme::Type role, theme::Rgb c, int line_h);
bool campaign_layout_old();
Rect frame_rect(const ui::Rect& r);
ui::FontStyle campaign_style(RetailGlue& rg, const std::string& name);
int retail_text(Ui& ui, RetailGlue& rg, Rect r, const std::string& s, const std::string& style, bool wrap,
                const theme::Rgb* ink = nullptr, const Align* align = nullptr);
void placed_text(Ui& ui, RetailGlue& rg, Rect r, const std::string& text);
void paint_campaign_scene(Ui& ui, RetailGlue& rg, const RetailGlue::Scene& sc, const std::vector<std::string>& skip,
                          const std::map<std::string, ui::FrameLook>& looks = {}, int only_subtree = -1);
bool mission_award_old();
void keep_awards(ShellSettings& settings, const std::vector<std::string>& awarded, long long when);
void keep_award_counts(ShellSettings& settings, const AchievementCatalog& catalog, const std::map<std::string, std::int64_t>& counts, long long when);
inline constexpr const char* kHiddenAward = "Hidden achievement";
inline constexpr const char* kHiddenAwardText = "Keep playing to find out.";
bool award_frames_old();
bool award_hidden(const AchievementDef& d, bool earned);
std::string award_progress(const ShellSettings& settings, const AchievementDef& d);
Rect caption_in_band(Rect r, const ui::FontStyle& style, std::uint32_t view_h, RetailGlue* glue = nullptr);
struct PictureCover {
    std::vector<int> before, after;
};
PictureCover over_picture(const RetailGlue& rg, const RetailGlue::Scene& sc, int border, const ui::Rect& picture, const std::vector<std::string>& skip = {});
RetailGlue::Scene victory_scene(RetailGlue& rg, const RetailGlue::Scene& sc);
void victory_captions(Ui& ui, RetailGlue& rg, const RetailGlue::Scene& sc, const std::map<std::string, std::string>& text, const Align* align = nullptr);
void achievement_frames(Ui& ui, ShellCtx& ctx, RetailGlue& rg, const RetailGlue::Scene& sc, const std::vector<std::string>& ids);
void campaign_labels(Ui& ui, RetailGlue& rg, const RetailGlue::Scene& sc, const std::map<std::string, std::string>& text);
struct MapPickerBox {
    Rect label, search, folder, viewport, scrollbar, count;
    int row_h = 0, pitch = 0, thumb = 0;
};
bool map_picker(Ui& ui, ShellCtx& ctx, const std::string& key);
bool map_picker(Ui& ui, ShellCtx& ctx, const std::string& key, const MapPickerBox& box);
void slot_rows(Ui& ui, ShellCtx& ctx, bool custom);
std::string team_matchup(const ShellCtx& ctx);

}
