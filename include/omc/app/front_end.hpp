#pragma once

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "omc/app/mission_overlay.hpp"
#include "omc/app/mission_rerun.hpp"
#include "omc/app/cliff_place.hpp"
#include "omc/app/install.hpp"
#include "omc/app/glue_backdrop.hpp"
#include "omc/app/glue_screen.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/menu.hpp"
#include "omc/app/platform.hpp"
#include "omc/app/portrait_catalog.hpp"
#include "omc/app/arena_map.hpp"
#include "omc/app/score_pages.hpp"
#include "omc/app/screen_router.hpp"
#include "omc/app/shell_ui.hpp"
#include "omc/app/shell_scale.hpp"
#include "omc/app/shell_screens.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/race.hpp"
#include "omc/render/input.hpp"
#include "omc/render/scene.hpp"
#include "omc/sim/world.hpp"
#include "omc/app/ui_icons.hpp"
#include "omc/app/ui_theme.hpp"
#include "omc/data/environment.hpp"
#include "omc/formats/map_archive.hpp"
#include "omc/render/camera_control.hpp"
#include "omc/render/font_ttf.hpp"
#include "omc/campaign/flow.hpp"
#include "omc/core/sha256.hpp"
#include "omc/app/collection_data.hpp"
#include "omc/app/profile_data.hpp"
#include "omc/campaign/mission_script.hpp"

namespace omc::casc {
class Storage;
}
namespace omc::data {
class Catalog;
}

namespace omc::app {

struct StartProgress;

class MissionMatch;
class NetPlay;

struct ScoreRow {
    std::string id;
    std::string publish_name;
    std::int32_t value[2] = {0, 0};
};

// Draws a map's terrain as a preview image (open ground green by height, blocked ground dark); false when there is no terrain or OMC_MINIMAP_TERRAIN_OLD is set.
bool minimap_from_terrain(const formats::LoadedMap& m, std::uint32_t& out_w, std::uint32_t& out_h, std::vector<std::uint8_t>& rgba);

class FrontEnd {
public:
    FrontEnd(data::Catalog& cat, MeleeModels& models, casc::Storage& store);
    FrontEnd(data::Catalog& cat, MeleeModels& models, casc::Storage& store, const ArenaMap& arena);
    bool has_arena() const { return arena_ != nullptr; }
    ~FrontEnd() {
        if (draw::active_font() == &overlay_font_ || draw::active_font() == &overlay_font_ext_ || draw::active_font() == &overlay_font_bold_) draw::set_active_font(nullptr);
    }

    void resolve_shell_faces() { ensure_overlay_font(); }
    const casc::Storage& storage() const { return store_; }

    static const std::vector<const char*>& options_panels();
    int options_panel() const { return options_panel_; }
    void select_options_panel(int i);
    using ConfigGet = std::function<std::string(const std::string&)>;
    using ConfigSet = std::function<bool(const std::string&, const std::string&)>;
    void set_config_io(ConfigGet get, ConfigSet set);
    ShellSettings& settings() { return settings_; }
    const ShellSettings& settings() const { return settings_; }
    const ShellFx& fx() const { return fx_; }
    bool quit_confirm_open() const { return quit_confirm_ || ui_.modal == "quit"; }

    static void request_boot_screen(const std::string& name);
    bool follow_route(const std::string& trigger) { return router_.follow(trigger); }
    bool enter_screen(const std::string& boot_name);
    bool shell_v2_screen();
    std::vector<shell::Control> shell_controls(std::uint32_t view_w, std::uint32_t view_h);
    const shell::UiState& shell_state() const { return ui_; }
    void set_clipboard_callback(std::function<std::string()> cb) { clipboard_cb_ = std::move(cb); }
    void set_wall_clock(std::function<std::time_t()> cb) { wall_clock_cb_ = std::move(cb); }
    std::time_t wall_time() const { return wall_clock_cb_ ? wall_clock_cb_() : std::time(nullptr); }
    double glue_clock_ms() const { return glue_clock_ms_; }
    // A screen may name the backdrop cutscene it wants for this frame; the router's screen template is used when empty.
    void set_backdrop_cutscene(std::string path) { backdrop_cutscene_ = std::move(path); }
    const std::string& backdrop_cutscene() const { return backdrop_cutscene_; }
    void set_open_folder_callback(std::function<bool(const std::string&)> cb) { open_folder_cb_ = std::move(cb); }
    void set_about(std::string notice, std::string config_file) {
        about_notice_ = std::move(notice);
        about_config_ = std::move(config_file);
    }
    int lobby_ai_difficulty() const { return settings_.ai_difficulty(); }
    GameClock::Speed lobby_speed() const { return settings_.game_speed(); }

    enum class LobbyFormat { OneVsOne, TwoVsTwo, ThreeVsThree, FourVsFour, FreeForAll };
    struct LobbySlot {
        LobbyRace pick = LobbyRace::Terran;
        MeleeSlot::Controller controller = MeleeSlot::Controller::AI;
        int difficulty = 0;
        int team = -1;
        bool open = false;
    };
    static std::vector<LobbySlot> custom_preset(int starts, LobbyRace you, LobbyRace ai, int tier);
    const std::vector<LobbySlot>& custom_slots() const { return custom_slots_; }
    ScreenId setup_screen() const { return setup_screen_; }
    static const char* lobby_format_name(LobbyFormat f);
    static int lobby_format_players(LobbyFormat f, int starts);
    static std::vector<LobbySlot> lobby_preset(LobbyFormat f, int rows, LobbyRace you, LobbyRace ai, int tier);
    bool set_lobby_format(LobbyFormat f);
    LobbyFormat lobby_format() const { return lobby_format_; }
    std::vector<LobbySlot>& lobby_slots() { return lobby_slots_; }
    const std::vector<LobbySlot>& lobby_slots() const { return lobby_slots_; }
    int map_start_count(int index);
    const std::vector<MeleeSlot>& match_slots() const { return slots_; }
    using PlayerCard = MatchPlayerCard;
    const std::vector<PlayerCard>& last_players() const { return last_players_; }
    bool options_engine_page() const { return options_engine_page_; }
    static std::string option_key(const std::string& checkbox_name);
    bool option_checked(const std::string& checkbox_name) const;
    void toggle_option(const std::string& checkbox_name);
    const std::string& shell_face_path(theme::Face f) const { return face_path_[std::size_t(f)]; }
    const render::OverlayFont& shell_face(theme::Face f) const {
        return f == theme::Face::HeaderExtended ? overlay_font_ext_ : (f == theme::Face::Bold ? overlay_font_bold_ : overlay_font_);
    }

    void set_maps(std::vector<platform::MapEntry> maps);

    void set_maps_folder_callback(std::function<void()> cb) { maps_folder_cb_ = std::move(cb); }
    void set_game_folder_callback(std::function<std::string()> cb) { game_folder_cb_ = std::move(cb); }
    void set_replays_folder_callback(std::function<std::string()> cb) { replays_folder_cb_ = std::move(cb); }
    void set_double_click_ms(double ms) { double_click_ms_ = ms; }

    void set_console_renderer(MeleeGame::ConsoleRenderer fn) { console_renderer_ = std::move(fn); }
    const data::EnvLight& map_environment() const { return current_env_; }
    void set_portrait_renderer(MeleeGame::PortraitRenderer fn) { portrait_renderer_ = std::move(fn); }
    void set_backdrop_renderer(MeleeGame::PortraitRenderer fn) { backdrop_renderer_ = std::move(fn); }
    void set_backdrop_scene_renderer(GlueBackdrop::SceneRenderer fn) { backdrop_scene_renderer_ = std::move(fn); }
    void set_backdrop_release(std::function<void()> fn) { backdrop_release_ = std::move(fn); }

    void set_texture_callback(std::function<void(formats::Model&, const formats::LoadedMap&)> cb) {
        texture_cb_ = std::move(cb);
    }

    bool step(const render::InputState& in, float dt_ms,
              std::vector<render::SceneInstance>& scene, render::Camera& cam);
    void build_overlay(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void prepare_menu(std::uint32_t view_w, std::uint32_t view_h, StartProgress& progress);
    void set_top_layer(std::function<void(std::uint32_t, std::uint32_t, std::vector<std::uint8_t>&)> fn) { top_layer_ = std::move(fn); }
    void set_software_cursor(bool on) { software_cursor_ = on; }
    bool cursor_drawn() const { return cursor_drawn_; }
    void set_portrait_full_rate(bool on) { portrait_full_rate_ = on; }
    void apply_performance_settings();

    const data::EnvLight& current_environment() const { return current_env_; }
    void set_ground_fog(bool on) { ground_fog_ = on; if (skirmish_) skirmish_->set_ground_fog(on); }
    void set_reveal_map(bool on) { reveal_map_ = on; if (skirmish_) skirmish_->set_reveal_map(on); }
    const render::FogField* ground_fog() const { return skirmish_ ? skirmish_->ground_fog() : nullptr; }

    void enter_skirmish() { start_skirmish(); }
    void enter_replays() { router_.replace(ScreenId::ReplayBrowse); }

    struct ReplayEntry {
        std::string path;
        std::string name;
        std::string date;
        bool autosave = false;
    };
    void set_replays_dir(std::string dir) {
        replays_dir_ = std::move(dir);
        replays_scanned_ = false;
    }
    const std::string& replays_dir() const { return replays_dir_; }
    void set_saves_dir(std::string dir) { saves_dir_ = std::move(dir); }
    const std::string& saves_dir() const { return saves_dir_; }
    std::string save_game();
    std::string save_game_as(const std::string& name, std::string* why = nullptr);
    static bool save_name_allowed(const std::string& name);
    std::string autosave_dir() const { return saves_dir_.empty() ? std::string() : saves_dir_ + "/Autosaves"; }
    static constexpr std::size_t kAutosavesKept = 10;
    const MissionRerun& mission_rerun() const { return rerun_; }
    bool load_save(const std::string& path, std::string* why = nullptr);
    const std::vector<ReplayEntry>& replays() const { return replays_; }
    int selected_replay_index() const { return sel_replay_; }
    bool replay_pending() const { return replay_pending_; }
    const std::string& last_recorded_replay() const { return last_recorded_replay_; }
    void enter_lobby() { router_.replace(ScreenId::Lobby); }

    bool begin_match(std::vector<std::uint8_t> map_bytes, Race p0, Race p1) {
        api_map_bytes_ = std::move(map_bytes);
        set_two_player_races(p0, p1);
        if (observe_next_)
            for (MeleeSlot& sl : slots_) sl.controller = MeleeSlot::Controller::AI;
        return begin_match();
    }
    bool begin_match(std::vector<std::uint8_t> map_bytes, std::vector<MeleeSlot> slots, std::uint64_t seed) {
        api_map_bytes_ = std::move(map_bytes);
        slots_ = std::move(slots);
        if (observe_next_)
            for (MeleeSlot& sl : slots_) sl.controller = MeleeSlot::Controller::AI;
        match_seed_ = seed;
        return begin_match();
    }
    void set_observe_next(bool on) { observe_next_ = on; }
    void set_mission_map_path(std::string path) { mission_map_path_ = std::move(path); }
    const MissionMatch* mission_match() const { return mission_match_.get(); }
    std::string mission_path_now() const {
        if (!mission_map_path_.empty()) return mission_map_path_;
        if (api_map_bytes_.empty() && sel_map_ > 0 && std::size_t(sel_map_) < maps_.size() && maps_[std::size_t(sel_map_)].folder)
            return maps_[std::size_t(sel_map_)].path;
        return std::string();
    }
    bool begin_match();
    void end_match() {
        release_match();
        leave_mission();
        router_.unwind_to(ScreenId::GlueRoot);
        prev_left_ = false;
    }
    MatchResult::Outcome last_outcome() const { return last_outcome_; }
    bool campaign_mission_active() const { return camp_active_; }
    const campaign::MissionScript::Transition& last_campaign_transition() const { return last_transition_; }
    const campaign::CompletedSet& campaign_completed() const { return camp_done_; }
    const std::vector<ScoreRow>& last_score() const { return last_score_; }
    void clear_score() { last_score_.clear(); }
    void draw_score_table(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) const;
    MeleeGame* active_match() { return skirmish_.get(); }
    const formats::LoadedMap* active_map() const { return real_map_.get(); }

    void set_menu_data_dir(std::string dir) {
        menu_data_dir_ = std::move(dir);
        real_menu_.reset();
        real_menu_tried_ = false;
    }

    void force_menu_for_test(MainMenu m) {
        real_menu_ = std::move(m);
        real_menu_forced_ = true;
        real_menu_tried_ = true;
    }
    void disable_real_menu_for_test() { real_menu_disabled_ = true; }
    bool showing_menu() const { return router_.top() == ScreenId::GlueRoot; }
    bool showing_lobby() const { return router_.top() == ScreenId::Lobby; }
    bool showing_skirmish() const { return router_.top() == ScreenId::InGame; }
    bool showing_loading() const { return router_.top() == ScreenId::Loading; }

    const ScreenRouter& router() const { return router_; }
    ScreenId current_screen() const { return router_.top(); }
    std::vector<std::pair<std::string, ui::Rect>> screen_controls(std::uint32_t view_w,
                                                                  std::uint32_t view_h);
    bool current_screen_is_authored(std::uint32_t view_w, std::uint32_t view_h);

    const std::vector<platform::MapEntry>& lobby_maps() const { return maps_; }
    int selected_map_index() const { return sel_map_; }
    const std::string& match_map_path() const { return match_map_path_; }
    const std::string& last_match_error() const { return match_error_; }
    int map_scroll() const { return map_scroll_; }

    void set_net(NetPlay* net);
    NetPlay* net() const { return net_; }
    std::string net_blocked() const;
    bool net_map_usable(int index) const;
    void net_browse(bool on);
    void net_refresh();
    bool net_host(int map_index);
    bool net_join(const std::string& address, std::uint16_t port);

private:
    friend struct shell::ShellCtx;
    float shell_scale_now() const;
    float shell_text_zoom() const;
    int shell_touch_row(std::uint32_t view_h) const;
    shell::ShellPage shell_page_now(std::uint32_t view_w, std::uint32_t view_h) const;
    bool run_shell_page(shell::Pass pass, std::uint32_t view_w, std::uint32_t view_h, const shell::Rect* window, const render::InputState* in,
                        std::vector<std::uint8_t>* out, float dt_ms, std::vector<shell::Control>* controls, bool* escape);
    bool run_shell_screen(shell::Pass pass, std::uint32_t view_w, std::uint32_t view_h, const render::InputState* in,
                          std::vector<std::uint8_t>* out, float dt_ms, std::vector<shell::Control>* controls, bool* escape);
    void remember_last_match();
    bool net_map_digest(int index, core::Sha256Digest& out) const;
    int net_find_map(const std::string& name, const core::Sha256Digest& sha) const;
    void net_frame();
    void net_begin_loading();
    void net_config(MeleeGameConfig& cfg) const;
    void net_attach();
    void net_finish();
    bool net_window(shell::Pass pass, std::uint32_t view_w, std::uint32_t view_h, const render::InputState* in,
                    std::vector<std::uint8_t>* out, float dt_ms, shell::Rect* covered);
    bool net_window_input(render::InputState& in, float dt_ms);
    void net_window_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    NetPlay* net_ = nullptr;
    bool net_match_ = false;
    bool net_browsing_ = false;
    ScreenId net_setup_was_ = ScreenId::Lobby;
    shell::UiState net_ui_;
    shell::UiState ui_;
    shell::ShellPager ui_pager_;
    shell::TouchRest ui_rest_;
    std::vector<std::uint8_t> ui_canvas_;
    std::function<std::string()> clipboard_cb_;
    std::function<std::time_t()> wall_clock_cb_;
    std::function<bool(const std::string&)> open_folder_cb_;
    std::string about_notice_;
    std::string about_config_;
    PortraitCatalog portraits_;
    std::map<std::string, IconAtlas::Icon> thumb_cache_;
    std::size_t thumb_cursor_ = 0;
    std::vector<data::TeamColor> team_colors_;
    bool team_colors_read_ = false;
    std::uint64_t match_seed_ = 0;
    float loading_ms_ = 0.0f;
    bool game_data_probed_ = false;
    InstallInfo game_data_;

    struct Button {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        std::string label;
        std::string trigger;
        int action = 0;
        bool hit(float mx, float my) const {
            return mx >= float(x0) && mx < float(x1) && my >= float(y0) && my < float(y1);
        }
    };
    std::vector<Button> menu_buttons(std::uint32_t view_w, std::uint32_t view_h);
    std::vector<Button> lobby_buttons(std::uint32_t view_w, std::uint32_t view_h) const;

    const GlueScreen* glue_screen(ScreenId id, std::uint32_t view_w, std::uint32_t view_h);
    void draw_glue_screen(ScreenId id, std::uint32_t view_w, std::uint32_t view_h,
                          std::vector<std::uint8_t>& out);
    void click_glue_screen(ScreenId id, float mx, float my, std::uint32_t view_w,
                           std::uint32_t view_h);

    const MainMenu* real_menu(std::uint32_t view_w, std::uint32_t view_h);
    void start_skirmish();
    std::vector<Button> replay_buttons(std::uint32_t view_w, std::uint32_t view_h) const;
    void scan_replays();
    void scan_saves();
    struct RecordingMeta {
        bool ok = false;
        std::string map_id;
        std::vector<std::int32_t> races, controllers, teams;
        long long ticks = 0;
        std::string reason;
        bool mission = false;
        bool map_missing = false;
        std::int32_t difficulty = 0;
        std::string version;
    };
    const RecordingMeta& recording_meta(const std::string& path);
    std::map<std::string, RecordingMeta> recording_meta_;
    std::vector<ReplayEntry> saves_;
    bool saves_scanned_ = false;
    void record_match_replay();

    std::vector<Button> play_hub_buttons(std::uint32_t view_w, std::uint32_t view_h) const;
    std::vector<Button> custom_buttons(std::uint32_t view_w, std::uint32_t view_h) const;
    std::vector<Button> profile_buttons(std::uint32_t view_w, std::uint32_t view_h) const;
    std::vector<Button> quit_dialog_buttons(std::uint32_t view_w, std::uint32_t view_h) const;
    std::vector<Button> options_shell_buttons(std::uint32_t view_w, std::uint32_t view_h,
                                              const std::vector<Button>& authored) const;
    std::vector<Button> screen_buttons(std::uint32_t view_w, std::uint32_t view_h);
    void activate(const Button& b, float mx, std::uint32_t view_w, std::uint32_t view_h);
    void shell_keyboard(const render::InputState& in, std::uint32_t view_w, std::uint32_t view_h);
    const IconAtlas::Icon* map_preview(int index);
    void apply_settings_to_match();
    float default_portrait_hz() const;
    int custom_rows_per_page(std::uint32_t view_h) const;
    void clamp_custom_scroll(std::uint32_t view_h);

    ShellSettings settings_;
    ShellFx fx_;
    float mouse_x_ = 0.0f, mouse_y_ = 0.0f;
    bool left_down_ = false;
    bool quit_confirm_ = false;
    bool options_engine_page_ = false;
    bool prev_pan_[4] = {false, false, false, false};
    int custom_scroll_ = 0;
    bool profile_editing_ = false;
    ScreenId last_drawn_ = ScreenId::Count;
    std::map<std::string, IconAtlas::Icon> preview_cache_;
    IconAtlas cursor_icons_;
    float cursor_x_ = -1.0f, cursor_y_ = -1.0f;
    bool software_cursor_ = false, cursor_drawn_ = false;
    bool portrait_full_rate_ = false;
    bool observe_next_ = false;
    void build_overlay_body(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    std::string preview_failed_;
    int lobby_rows_per_page(std::uint32_t view_h) const;
    void clamp_map_scroll(std::uint32_t view_h);

    data::Catalog& cat_;
    MeleeModels& models_;
    casc::Storage& store_;
    const ArenaMap* arena_ = nullptr;

    ScreenRouter router_;
    void leave_mission() {
        camp_active_ = false;
        mission_map_path_.clear();
    }
    bool mission_running() const;
    static bool flow_old();
    static std::uint64_t new_match_seed();
    static constexpr const char* kFileNotWritten = "The file could not be written.";
    std::string mission_save_problem() const;
    bool write_match_log(const std::string& path, std::string* why = nullptr);
    void autosave(const char* moment);
    bool mission_map_present(const std::string& map_path) const;
    void read_campaign_flows();
    void restore_mission_choice(const OrderLog& log);
    MissionStart mission_start() const;
    bool prepare_watch(OrderLog log, const std::string& name, std::string& why);
    bool restart_last_mission(const char* via);
    void open_saves_over_match();
    void step_rerun(const render::InputState& in);
    void leave_rerun(std::string message);
    static std::string recording_date(const std::filesystem::path& file, const std::string& name);
    MissionRerun rerun_;
    bool resumed_decided_ = false;
    bool bank_failure_shown_ = false;
    void report_bank_failure();
    enum class SaveWindow : std::uint8_t { None, Save, Load };
    SaveWindow save_window_ = SaveWindow::None;
    bool saves_opened_to_save_ = false;
    struct LastMission {
        std::string map, pick;
        bool campaign = false;
        int flow = 0;
    };
    LastMission last_mission_;
    void drop_pending_replay() {
        replay_pending_ = false;
        resume_pending_ = false;
    }
    void release_match() {
        rerun_.clear();
        result_kept_ = result_returned_ = false;
        net_finish();
        mission_match_.reset();
        capture_score();
        capture_players();
        if (skirmish_) last_units_ = tally_units(skirmish_->world());
        score_page_ = ScorePage::Performance;
        skirmish_.reset();
        cat_.unload_dependencies();
        real_map_.reset();
        real_ground_ = formats::Model{};
        real_doodads_.clear();
        real_fluff_.clear();
        real_cliffs_ = CliffField{};
        map_built_ = false;
        pending_map_bytes_.clear();
        load_plan_.reset();
        match_seed_ = 0;
    }
    MeleeGame::ConsoleRenderer console_renderer_;
    MeleeGame::PortraitRenderer portrait_renderer_;
    std::unique_ptr<MeleeGame> skirmish_;
    bool ground_fog_ = false;
    bool reveal_map_ = false;
    MatchResult::Outcome last_outcome_ = MatchResult::Outcome::Ongoing;
    std::unique_ptr<data::UpgradeCatalog> research_up_;
    render::CameraControl menu_ctl_;
    bool prev_left_ = false;
    static constexpr int kTouchTapFrames = 3;
    int touch_drain_ = 0;
    bool step_screen(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam);

    std::string menu_data_dir_;
    std::optional<MainMenu> real_menu_;
    std::uint32_t real_menu_w_ = 0, real_menu_h_ = 0;
    bool real_menu_tried_ = false;
    bool real_menu_forced_ = false;
    bool real_menu_disabled_ = false;

    struct GlueCacheEntry {
        std::optional<GlueScreen> screen;
        std::uint32_t w = 0, h = 0;
        bool tried = false;
    };
    std::vector<GlueCacheEntry> glue_cache_{std::size_t(ScreenId::Count)};
    int options_panel_ = 0;
    std::string replays_dir_;
    std::vector<ReplayEntry> replays_;
    int sel_replay_ = -1;
    bool replays_scanned_ = false;
    bool replay_pending_ = false;
    OrderLog replay_log_pending_;
    bool resume_pending_ = false;
    std::string load_pending_path_;
    bool settings_from_match_ = false;
    bool overlay_quit_held_ = false;
    bool settings_over_match() const;
    bool result_over_match() const;
    bool result_kept_ = false;
    std::string newest_save() const;
    std::string saves_dir_;
    std::string replay_name_;
    std::string replay_path_;
    std::optional<ShellSettings::LastMatch> watched_match_;
    void remember_watched_match();
    void finish_watched_match();
    bool leave_result_dialog();
    void finish_returned_match();
    bool rename_last_replay(const std::string& name);
    ScorePage score_page_ = ScorePage::Performance;
    std::map<std::string, UnitTally> last_units_;
    bool replay_complete() const;
    std::string replay_complete_text() const;
    float result_ms_ = 0.0f;
    bool result_returned_ = false;
    bool quit_held_ = false;
    std::string last_recorded_replay_;

    int loading_frames_ = 0;

public:
    struct LoadStep {
        enum class Kind { MapBytes, MapTerrain, MapCliffs, MapMesh, Model, Layout, Console, Font,
                          Icon };
        Kind kind = Kind::MapBytes;
        std::string arg;
        std::string label;
    };
    struct LoadPlan {
        std::vector<LoadStep> steps;
        std::size_t done = 0;
        bool planned = false;
        std::string label;
        int warmed = 0;
        int missing = 0;
        float frac() const {
            return steps.empty() ? 0.0f : float(done) / float(steps.size());
        }
        void reset() { *this = LoadPlan{}; }
    };
    const LoadPlan& load_plan() const { return load_plan_; }

private:
    LoadPlan load_plan_;
    void plan_load();
    bool step_load(std::uint32_t view_w, std::uint32_t view_h);
    bool build_real_map_phase(int phase);
    void invalidate_map_if_changed(const std::string& path);
    bool map_built_ = false;
    std::string built_map_path_;
    std::vector<std::uint8_t> pending_map_bytes_;

    std::vector<platform::MapEntry> maps_;
    int sel_map_ = 0;
    int map_scroll_ = 0;
    std::string match_map_path_;
    std::string match_error_;
    std::vector<ScoreRow> last_score_;
    void capture_score();
    std::vector<MeleeSlot> slots_ = two_player_slots(Race::Terran, Race::Terran);
    static std::vector<MeleeSlot> two_player_slots(Race r0, Race r1) {
        std::vector<MeleeSlot> s(2);
        s[0].race = r0;
        s[0].controller = MeleeSlot::Controller::Human;
        s[1].race = r1;
        return s;
    }
    void set_two_player_races(Race r0, Race r1) { slots_ = two_player_slots(r0, r1); }
    Race race_of(std::size_t p) const { return p < slots_.size() ? slots_[p].race : Race::Terran; }
    void slots_from_log(const OrderLog& log);
    LobbyRace p0_pick_ = LobbyRace::Terran, p1_pick_ = LobbyRace::Terran;
    std::vector<LobbySlot> lobby_slots_;
    LobbyFormat lobby_format_ = LobbyFormat::OneVsOne;
    std::vector<LobbySlot> custom_slots_;
    int custom_map_ = -1;
    ScreenId setup_screen_ = ScreenId::Lobby;
    bool custom_lobby_open_ = false;
    std::map<std::string, std::string> map_docs_;
    std::vector<LobbySlot>& edit_slots() { return router_.top() == ScreenId::Custom ? custom_slots_ : lobby_slots_; }
    const std::vector<LobbySlot>& edit_slots() const { return router_.top() == ScreenId::Custom ? custom_slots_ : lobby_slots_; }
    std::vector<std::string> campaign_titles_;
    bool campaigns_read_ = false;
    std::vector<ChallengeInfo> challenges_;
    bool challenges_read_ = false;
    std::vector<campaign::CampaignFlow> camp_flows_;
    bool camp_flows_read_ = false;
    CollectionCatalog coll_catalog_;
    bool coll_loaded_ = false;
    AchievementCatalog ach_catalog_;
    bool ach_loaded_ = false;
    int camp_sel_ = 0;
    int camp_view_ = 0;
    int camp_hover_ = -1;
    std::string camp_pick_;
    int camp_difficulty_ = 2;
    campaign::CompletedSet camp_done_;
    bool camp_active_ = false;
    std::vector<MissionObjectiveRow> last_mission_objectives_;
    MissionPanelRows last_mission_panel_;
    campaign::MissionScript::Transition last_transition_;
    std::map<std::string, int> map_starts_cache_;
    std::vector<PlayerCard> last_players_;
    bool match_any_pair_ = false;
    void capture_players();

    std::unique_ptr<formats::LoadedMap> real_map_;
    std::vector<std::uint8_t> api_map_bytes_;
    std::string mission_map_path_;
    std::shared_ptr<MissionMatch> mission_match_;
    std::vector<std::uint8_t> map_document_header() const;
    data::EnvLight current_env_;
    formats::Model real_ground_;
    formats::Model real_water_;
    formats::Model real_roads_;
    std::array<float, 4> real_water_rgba_ = {1.0f, 1.0f, 1.0f, 1.0f};
    std::vector<formats::PlacedDoodad> real_doodads_;
    std::vector<formats::PlacedDoodad> real_fluff_;
    CliffField real_cliffs_;

    std::function<void()> maps_folder_cb_;
    std::function<std::string()> game_folder_cb_;
    std::function<std::string()> replays_folder_cb_;
    double double_click_ms_ = 0.0;
    std::function<void(formats::Model&, const formats::LoadedMap&)> texture_cb_;

    render::OverlayFont overlay_font_;
    render::OverlayFont overlay_font_ext_;
    std::map<std::string, theme::Rgb> style_rgb_;
    std::function<void(std::uint32_t, std::uint32_t, std::vector<std::uint8_t>&)> top_layer_;
    ConfigGet config_get_;
    ConfigSet config_set_;
    std::map<std::string, std::string> config_mem_;
    render::OverlayFont overlay_font_bold_;
    std::string face_path_[theme::kFaceCount];
    bool overlay_font_tried_ = false;
    void ensure_overlay_font();
    std::unique_ptr<RetailGlue> retail_;
    std::unique_ptr<shell::UiSkin> glue_skin_;
    MeleeGame::PortraitRenderer backdrop_renderer_;
    double glue_clock_ms_ = 0.0;
    std::vector<std::uint8_t> ui_prev_, ui_check_;
    std::string ui_sig_, ui_input_sig_;
    double ui_input_ms_ = -1.0e9;
    long long ui_full_step_ = -1;
    std::function<void()> backdrop_release_;
    std::uint64_t ui_scene_renders_seen_ = 0;
    int ui_no_scene_frames_ = 0;
    bool ui_scenes_live_ = false;
    bool ui_menu_left_ = false;
    bool ui_tmpl_left_ = false;
    void release_menu_caches();
    std::string ui_signature(std::uint32_t view_w, std::uint32_t view_h) const;
    bool paint_shell_part(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    std::string backdrop_cutscene_;
    GlueBackdrop::SceneRenderer backdrop_scene_renderer_;
    std::unique_ptr<GlueBackdrop> glue_backdrop_;
    std::map<std::string, RetailGlue::Backdrop> screen_backdrops_;
    RetailGlue::Backdrop glue_screen_backdrop(ScreenId id);
    std::map<std::string, std::string> map_names_;
};

}
