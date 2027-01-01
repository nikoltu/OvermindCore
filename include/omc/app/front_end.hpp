#pragma once

#include "omc/app/kept_paint.hpp"
#include "omc/app/display_question.hpp"
#include "omc/app/replay_bar.hpp"
#include "omc/platform/display_control.hpp"

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "omc/app/front_end/recordings.hpp"
#include "omc/app/front_end/menu_backdrop.hpp"
#include "omc/app/front_end/net_lobby.hpp"
#include "omc/app/front_end/campaign_flow.hpp"
#include "omc/app/front_end/map_setup.hpp"
#include "omc/app/front_end/match_load.hpp"
#include "omc/app/front_end/shell_host.hpp"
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
#include "omc/app/screen_layers.hpp"
#include "omc/app/screen_router.hpp"
#include "omc/app/shell_ui.hpp"
#include "omc/app/shell_scale.hpp"
#include "omc/app/shell_screens.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/session/race.hpp"
#include "omc/render/input.hpp"
#include "omc/render/scene.hpp"
#include "omc/sim/world.hpp"
#include "omc/app/ui_icons.hpp"
#include "omc/app/ui_theme.hpp"
#include "omc/data/environment.hpp"
#include "omc/formats/map_archive.hpp"
#include "omc/render/camera_control.hpp"
#include "omc/render/font_ttf.hpp"
#include "omc/ui/paint_probe.hpp"
#include "omc/campaign/flow.hpp"
#include "omc/core/sha256.hpp"
#include "omc/app/collection_data.hpp"
#include "omc/app/profile_data.hpp"
#include "omc/app/recording_list.hpp"
#include "omc/campaign/mission_script.hpp"

namespace omc::casc {
class Storage;
}
namespace omc::data {
class Catalog;
}

namespace omc::video {
class DialogFilms;
}

namespace omc::app {

struct StartProgress;

class MissionMatch;
struct PortraitShot;
class NetPlay;

// Draws a map's terrain as a preview image (open ground green by height, blocked ground dark); false when there is no terrain or OMC_MINIMAP_TERRAIN_OLD is set.
bool minimap_from_terrain(const formats::LoadedMap& m, std::uint32_t& out_w, std::uint32_t& out_h, std::vector<std::uint8_t>& rgba);

namespace front_page {
struct Ctl;
}

class FrontEnd {
    friend struct FrontEndProbe;
    friend class ShipReport;
public:
    FrontEnd(data::Catalog& cat, MeleeModels& models, casc::Storage& store);
    FrontEnd(data::Catalog& cat, MeleeModels& models, casc::Storage& store, const ArenaMap& arena);
    bool has_arena() const { return arena_ != nullptr; }
    ~FrontEnd();

    void resolve_shell_faces() { ensure_overlay_font(); }
    const casc::Storage& storage() const { return store_; }

    static const std::vector<const char*>& options_panels();
    void select_options_panel(int i);
    using ConfigGet = std::function<std::string(const std::string&)>;
    using ConfigSet = std::function<bool(const std::string&, const std::string&)>;
    void set_config_io(ConfigGet get, ConfigSet set);
    ShellSettings& settings() { return settings_; }
    const ShellSettings& settings() const { return settings_; }
    const ShellFx& fx() const { return fx_; }
    MenuSound& menu_sound() { return host_.menu_sound; }

    static void request_boot_screen(const std::string& name);
    bool follow_route(const std::string& trigger) { return router_.follow(trigger); }
    bool enter_screen(const std::string& boot_name);
    bool shell_v2_screen();
    std::vector<shell::Control> shell_controls(std::uint32_t view_w, std::uint32_t view_h);
    void set_clipboard_callback(std::function<std::string()> cb) { clipboard_cb_ = std::move(cb); }
    void set_wall_clock(std::function<std::time_t()> cb) { wall_clock_cb_ = std::move(cb); }
    std::time_t wall_time() const { return wall_clock_cb_ ? wall_clock_cb_() : std::time(nullptr); }
    double glue_clock_ms() const { return glue_clock_ms_; }
    // A screen may name the backdrop cutscene it wants for this frame; the router's screen template is used when empty.
    void set_backdrop_cutscene(std::string path) { backdrop_.cutscene = std::move(path); }
    void set_open_folder_callback(std::function<bool(const std::string&)> cb) { open_folder_cb_ = std::move(cb); }
    void set_about(std::string notice, std::string config_file) {
        about_notice_ = std::move(notice);
        about_config_ = std::move(config_file);
    }

    using LobbyFormat = omc::app::LobbyFormat;
    using LobbySlot = omc::app::LobbySlot;
    static std::vector<LobbySlot> custom_preset(int starts, LobbyRace you, LobbyRace ai, int tier) { return NetLobby::custom_preset(starts, you, ai, tier); }
    const std::vector<LobbySlot>& custom_slots() const { return lobby_.custom_slots; }
    ScreenId setup_screen() const { return lobby_.setup_screen; }
    static int lobby_format_players(LobbyFormat f, int starts) { return NetLobby::format_players(f, starts); }
    static std::vector<LobbySlot> lobby_preset(LobbyFormat f, int rows, LobbyRace you, LobbyRace ai, int tier) { return NetLobby::preset(f, rows, you, ai, tier); }
    bool set_lobby_format(LobbyFormat f);
    LobbyFormat lobby_format() const { return lobby_.lobby_format; }
    std::vector<LobbySlot>& lobby_slots() { return lobby_.lobby_slots; }
    void set_start_countdown(bool on) { lobby_.start_countdown = on; }
    bool start_countdown() const { return lobby_.start_countdown; }
    const std::vector<LobbySlot>& lobby_slots() const { return lobby_.lobby_slots; }
    int map_start_count(int index) { return setup_.start_count(store_, index); }
    using PlayerCard = MatchPlayerCard;
    const std::vector<PlayerCard>& last_players() const { return host_.last_players; }
    static std::string option_key(const std::string& checkbox_name);
    bool option_checked(const std::string& checkbox_name) const;
    void toggle_option(const std::string& checkbox_name);
    const render::OverlayFont& shell_face(theme::Face f) const {
        return f == theme::Face::HeaderExtended ? host_.overlay_font_ext : (f == theme::Face::Bold ? host_.overlay_font_bold : host_.overlay_font);
    }

    void set_maps(std::vector<platform::MapEntry> maps);

    void set_maps_folder_callback(std::function<void()> cb) { maps_folder_cb_ = std::move(cb); }
    void set_game_folder_callback(std::function<std::string()> cb) { game_folder_cb_ = std::move(cb); }
    void set_replays_folder_callback(std::function<std::string()> cb) { replays_folder_cb_ = std::move(cb); }
    void set_double_click_ms(double ms) { double_click_ms_ = ms; }

    void set_console_renderer(MeleeGame::ConsoleRenderer fn) { console_renderer_ = std::move(fn); }
    const data::EnvLight& map_environment() const { return current_environment(); }
    void set_portrait_renderer(MeleeGame::PortraitRenderer fn) { portrait_renderer_ = std::move(fn); }
    void set_backdrop_renderer(MeleeGame::PortraitRenderer fn) { backdrop_.renderer = std::move(fn); }
    void set_backdrop_scene_renderer(GlueBackdrop::SceneRenderer fn) { backdrop_.scene_renderer = std::move(fn); }
    void set_backdrop_release(std::function<void()> fn) { backdrop_.release = std::move(fn); }

    void set_texture_callback(std::function<void(formats::Model&, const formats::LoadedMap&)> cb) {
        texture_cb_ = std::move(cb);
    }

    bool step(const render::InputState& in, float dt_ms,
              std::vector<render::SceneInstance>& scene, render::Camera& cam);
    void build_overlay(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void prepare_menu(std::uint32_t view_w, std::uint32_t view_h, StartProgress& progress);
    void set_top_layer(std::function<void(std::uint32_t, std::uint32_t, std::vector<std::uint8_t>&)> fn) { top_layer_ = std::move(fn); }
    void set_layer_settle(bool on) { backdrop_.layer_settle = on; }
    void set_software_cursor(bool on) { host_.software_cursor = on; }
    bool cursor_drawn() const { return host_.cursor_drawn; }
    void set_portrait_full_rate(bool on) { portrait_full_rate_ = on; }
    void apply_performance_settings();

    const data::EnvLight& current_environment() const { return load_.worker.busy() ? load_.shown_env : load_.current_env; }
    void set_ground_fog(bool on) { ground_fog_ = on; if (skirmish_) skirmish_->set_ground_fog(on); }
    void set_reveal_map(bool on) { reveal_map_ = on; if (skirmish_) skirmish_->set_reveal_map(on); }
    const render::FogField* ground_fog() const { return !load_.worker.busy() && skirmish_ ? skirmish_->ground_fog() : nullptr; }

    void enter_skirmish() { start_skirmish(); }

    using ReplayEntry = omc::app::ReplayEntry;
    void set_replays_dir(std::string dir) {
        recordings_.replays_dir = std::move(dir);
        recordings_.replays_scanned = false;
    }
    const std::string& replays_dir() const { return recordings_.replays_dir; }
    void set_saves_dir(std::string dir) { recordings_.saves_dir = std::move(dir); }
    const std::string& saves_dir() const { return recordings_.saves_dir; }
    std::string save_game();
    void keep_background(bool leaving = true);
    void keep_scene();
    bool scene_is_kept();
    void keep_purchase(float dt_ms);
    bool resume_log(OrderLog log, const std::string& path, std::string* why, bool anyway = false);
    LeftGame keep_before_load(std::string& problem);
    void drop_kept_before_load();
    std::string save_game_as(const std::string& name, std::string* why = nullptr, std::function<void(bool)> done = {});
    static bool save_name_allowed(const std::string& name);
    std::string autosave_dir() const { return recordings_.autosave_dir(); }
    static constexpr std::size_t kAutosavesKept = ReplaySaves::kAutosavesKept;
    const MissionRerun& mission_rerun() const { return campaign_.rerun; }
    bool load_save(const std::string& path, std::string* why = nullptr, bool anyway = false);
    const std::vector<ReplayEntry>& replays() const { return recordings_.replays; }
    bool replay_pending() const { return recordings_.replay_pending; }
    const std::string& last_recorded_replay() const { return recordings_.last_recorded_replay; }
    void enter_lobby() { router_.replace(ScreenId::Lobby); }

    bool begin_match(std::vector<std::uint8_t> map_bytes, Race p0, Race p1) {
        load_.api_map_bytes = std::move(map_bytes);
        set_two_player_races(p0, p1);
        if (observe_next_)
            for (MeleeSlot& sl : lobby_.slots) sl.controller = MeleeSlot::Controller::AI;
        return begin_match();
    }
    bool begin_match(std::vector<std::uint8_t> map_bytes, std::vector<MeleeSlot> slots, std::uint64_t seed) {
        load_.api_map_bytes = std::move(map_bytes);
        lobby_.slots = std::move(slots);
        lobby_.net_seat = -1;
        if (observe_next_)
            for (MeleeSlot& sl : lobby_.slots) sl.controller = MeleeSlot::Controller::AI;
        load_.match_seed = seed;
        return begin_match();
    }
    void set_observe_next(bool on) { observe_next_ = on; }
    void set_mission_map_path(std::string path) { campaign_.mission_map_path = std::move(path); }
    const MissionMatch* mission_match() const { return campaign_.mission_match.get(); }
    std::string mission_path_now() const {
        if (!campaign_.mission_map_path.empty()) return campaign_.mission_map_path;
        if (load_.api_map_bytes.empty() && setup_.sel_map > 0 && std::size_t(setup_.sel_map) < setup_.maps.size() && setup_.maps[std::size_t(setup_.sel_map)].folder)
            return setup_.maps[std::size_t(setup_.sel_map)].path;
        return std::string();
    }
    bool begin_match();
    void end_match() {
        release_match();
        leave_mission();
        router_.unwind_to(ScreenId::GlueRoot);
        prev_left_ = false;
    }
    MatchResult::Outcome last_outcome() const { return host_.last_outcome; }
    const std::vector<ScoreRow>& last_score() const { return host_.last_score; }
    void clear_score() { host_.last_score.clear(); }
    void draw_score_table(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) const { host_.draw_score_table(view_w, view_h, out, lobby_.p0_pick, lobby_.p1_pick); }
    MeleeGame* active_match() { return load_.worker.busy() ? nullptr : skirmish_.get(); }
    const formats::LoadedMap* active_map() const { return load_.worker.busy() ? nullptr : load_.real_map.get(); }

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
    bool showing_loading() const { return router_.top() == ScreenId::Loading; }

    const ScreenRouter& router() const { return router_; }
    std::vector<std::pair<std::string, ui::Rect>> screen_controls(std::uint32_t view_w,
                                                                  std::uint32_t view_h);
    bool current_screen_is_authored(std::uint32_t view_w, std::uint32_t view_h);

    const std::string& match_map_path() const { return load_.match_map_path; }
    const std::string& last_match_error() const { return load_.match_error; }
    int map_scroll() const { return setup_.map_scroll; }

    void set_net(NetPlay* net);
    NetPlay* net() const { return lobby_.net; }
    std::string net_blocked() const { return lobby_.blocked(); }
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
    ui::Rect replay_panel_place(std::uint32_t view_w, std::uint32_t view_h) const;
    using ReplayAgain = omc::app::ReplayAgain;
    ReplayBarView replay_bar_view();
    ReplayBarPlaces replay_bar_places(std::uint32_t w, std::uint32_t h, const ReplayBarView& v) const;
    void replay_input(render::InputState& in, bool pressed);
    void watch_again(int tick);
    void paint_replay_bar(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, bool bar_drawn);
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
    void net_config(MeleeGameConfig& cfg) { lobby_.seat_config(cfg, recordings_.replay_pending, !campaign_.mission_map_path.empty()); }
    void net_attach();
    void net_finish() { lobby_.finish(skirmish_.get()); }
    bool net_window(shell::Pass pass, std::uint32_t view_w, std::uint32_t view_h, const render::InputState* in,
                    std::vector<std::uint8_t>* out, float dt_ms, shell::Rect* covered);
    bool net_window_input(render::InputState& in, float dt_ms);
    void net_window_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    std::function<std::string()> clipboard_cb_;
    std::function<std::time_t()> wall_clock_cb_;
    std::function<bool(const std::string&)> open_folder_cb_;
    std::string about_notice_;
    std::string about_config_;
    PortraitCatalog portraits_;
    std::vector<data::TeamColor> team_colors_;
    bool team_colors_read_ = false;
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
    void poll_recordings();
    void drop_recording(const std::string& path) { recordings_.drop(path); }
    using RecordingMeta = omc::app::RecordingMeta;
    const RecordingMeta& recording_meta(const std::string& path) { return recordings_.meta(store_, path); }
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
    const IconAtlas::Icon* map_preview(int index) { return setup_.preview(store_, index); }
    void apply_settings_to_match();
    float default_portrait_hz() const;
    int custom_rows_per_page(std::uint32_t view_h) const;
    void clamp_custom_scroll(std::uint32_t view_h);

    ReplaySaves recordings_;
    NetLobby lobby_;
    NetLobby lobby_shown_;
    MapSetup setup_;
    ShellSettings settings_;
    ShellFx fx_;
    float mouse_x_ = 0.0f, mouse_y_ = 0.0f;
    bool left_down_ = false;
    bool quit_confirm_ = false;
    bool options_engine_page_ = false;
    bool prev_pan_[4] = {false, false, false, false};
    bool profile_editing_ = false;
    ScreenId last_drawn_ = ScreenId::Count;
    bool portrait_full_rate_ = false;
    bool observe_next_ = false;
    bool canvas_alone(std::uint32_t view_w, std::uint32_t view_h) const;
    bool story_window_alone(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    bool over_standing(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, const std::function<void()>& under, const KeptPaint::Draw& draw);
    void build_overlay_body(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void paint_replay_screen(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void paint_match_screen(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void keep_shell_frame(bool shell_done, ScreenId screen, std::uint32_t view_w, std::uint32_t view_h, const std::vector<std::uint8_t>& out);
    bool paint_shell_screen(ScreenId screen, std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void board_root(front_page::Board& b, std::vector<front_page::Ctl>& ctls);
    void board_home(front_page::Board& b, std::vector<front_page::Ctl>& ctls);
    void board_profile(front_page::Board& b, std::vector<front_page::Ctl>& ctls);
    void board_custom(front_page::Board& b, std::vector<front_page::Ctl>& ctls);
    void board_replays(front_page::Board& b, std::vector<front_page::Ctl>& ctls);
    void board_options(front_page::Board& b, std::vector<front_page::Ctl>& ctls);
    void board_loading(front_page::Board& b);
    void board_lobby(front_page::Board& b, std::vector<front_page::Ctl>& ctls);
    void board_other(ScreenId screen, front_page::Board& b, std::vector<front_page::Ctl>& ctls);
    void board_tooltip(ScreenId screen, front_page::Board& b, const std::vector<front_page::Ctl>& ctls);
    void board_ground(ScreenId screen, front_page::Board& b) const;
    std::vector<front_page::Ctl> board_controls(ScreenId screen, std::uint32_t view_w, std::uint32_t view_h);
    void paint_board(ScreenId screen, front_page::Board& b);
    int lobby_rows_per_page(std::uint32_t view_h) const;
    void clamp_map_scroll(std::uint32_t view_h);

    data::Catalog& cat_;
    MeleeModels& models_;
    casc::Storage& store_;
    const ArenaMap* arena_ = nullptr;

    ScreenRouter router_;
    void leave_mission() { campaign_.leave(); }
    bool mission_running() const;
    static bool flow_old();
    static std::uint64_t new_match_seed();
    static constexpr const char* kFileNotWritten = "The file could not be written.";
    std::string save_trouble(const std::string& words) const;
    std::string mission_save_problem() const;
    bool write_match_log(const std::string& path, std::function<void(bool)> done, std::string* why = nullptr, bool view = false);
    void autosave(const char* moment);
    void tell_room_of_save(bool done);
    std::string room_for_autosave(const char* moment);
    void forget_ended_match();
    bool mission_map_present(const std::string& map_path) const;
    void read_campaign_flows() { campaign_.read_flows(store_); }
    void restore_mission_choice(const OrderLog& log);
    MissionStart mission_start() const { return campaign_.mission_start(recordings_.replay_pending ? &recordings_.replay_log_pending : nullptr); }
    bool prepare_watch(OrderLog log, const std::string& name, std::string& why);
    bool restart_last_mission(const char* via);
    void forget_lost_try();
    void remember_lost_try();
    void open_saves_over_match();
    void step_rerun(const render::InputState& in);
    void leave_rerun(std::string message, bool failed = true);
    bool rerun_without_state();
    void report_bank_failure();
    using SaveWindow = omc::app::SaveWindow;
    using LastMission = omc::app::LastMission;
    void drop_pending_replay() { recordings_.drop_pending(); }
    using StoryDialogs = omc::app::StoryDialogs;
    void story_dialog_input(render::InputState& in);
    void touch_guard(render::InputState& in);
    void touch_cover();
    bool touch_shut_ = false;
    void walk_room(render::InputState& in);
    std::shared_ptr<class RoomWalk> room_walk_;
    ui::PaintImage story_model_picture(const PortraitShot& shot); void portrait_told(std::int32_t portrait);
    void story_dialog_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    using StoryOverlay = omc::app::StoryOverlay;
    video::DialogFilms& portrait_films();
    bool portrait_films_begun();
    void open_from_menu(const render::InputState& in);
    bool step_held(const render::InputState& in, float dt_ms);
    void story_overlay_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void story_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void story_camera(bool stays, float aspect, render::Camera& cam);
    void story_sky(bool stays, std::vector<render::SceneInstance>& scene, const render::Camera& cam);
    void story_screens(bool stays, std::uint32_t view_w, std::uint32_t view_h);
    void story_films_free();
    void story_dialog_films_free();
    void record_mission_win();
    void keep_awards();
    void read_achievements();
    using PlanetScreen = omc::app::PlanetScreen;
    void story_planet_input(render::InputState& in, float dt_ms);
    void story_window_input(render::InputState& in, float dt_ms);
    OpenLayers open_layers() const;
    bool question_over_panel() const;
    void leave_victory(bool again);
    void keep_transition(const campaign::MissionScript& script);
    void keep_quit_victory();
    void close_star_window();
    void trace_room(const render::Camera& cam);
    void note_open_victory();
    bool planet_window_input(PlanetScreen& s, const campaign::MissionScript::PlanetPanel& panel, render::InputState& in, float dt_ms);
    struct ReportAward report_award(const std::string& id);
    void follow_models(RetailGlue& glue);
    void foresee_windows();
    bool room_models_ready(MeleeGame& game);
    bool planet_picture_ready(const std::string& link, int kind);
    ui::PaintImage planet_window_picture(PlanetScreen& s, const std::string& link, int kind, int w, int h);
    std::vector<std::uint8_t> planet_window_icon(const std::string& link, int w, int h, float time_ms);
    std::vector<std::uint8_t> planet_window_unit(const std::string& unit, int w, int h, float time_ms, float turned = 0.0f);
    bool planet_window_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void story_planet_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    std::string story_next_path() const;
    bool story_go(const std::string& path, const char* via);
    bool story_continue();
    void story_begin();
    void story_finish();
    bool side_map_over() const;
    void side_map_finish();
    void ending_prepare();
    void scene_films_prepare();
    bool ending_begin();
    void ending_input(render::InputState& in, float dt_ms);
    void ending_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    void ending_finish();
    void story_leave();
    void story_light();
    void story_view_camera(float aspect, render::Camera& cam);
    void release_match() {
        recordings_.writer.wait();
        story_films_free();
        story_leave();
        campaign_.rerun.clear();
        forget_ended_match();
        host_.result_kept = host_.result_returned = false;
        net_finish();
        remember_lost_try();
        campaign_.mission_match.reset();
        capture_score();
        capture_players();
        if (skirmish_) host_.last_units = tally_units(skirmish_->world(), score_seat(0), score_seat(1));
        host_.score_page = ScorePage::Performance;
        skirmish_.reset();
        cat_.unload_dependencies();
        load_.release();
        load_.match_seed = 0;
    }
    MeleeGame::ConsoleRenderer console_renderer_;
    MeleeGame::PortraitRenderer portrait_renderer_;
    std::unique_ptr<MeleeGame> skirmish_;
    bool ground_fog_ = false;
    bool reveal_map_ = false;
    std::unique_ptr<data::UpgradeCatalog> research_up_;
    render::CameraControl menu_ctl_;
    bool prev_left_ = false;
    static constexpr int kTouchTapFrames = 3;
    static constexpr float kCountdownMs = 3000.0f;
    int touch_drain_ = 0;
    bool step_screen(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam);
    bool step_top(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam);
    void note_input(const render::InputState& in);
    void step_requests();
    bool step_replay(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam);
    float hold_for_countdown(render::InputState& match_in, float dt_ms);
    void match_decided(bool stays, const render::InputState& in, std::vector<render::SceneInstance>& scene, render::Camera& cam);
    bool step_match(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam);
    bool step_loading(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam);
    void enter_menu_screen();
    bool shell_input(const render::InputState& in, float dt_ms, bool& esc);
    std::optional<bool> step_shell(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam);
    bool step_buttons(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam, bool click);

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
    bool settings_from_match_ = false;
    bool achievements_from_match_ = false;
    bool overlay_quit_held_ = false;
    bool settings_over_match() const;
    bool result_over_match() const;
    bool lost_mission_window() const;
    void end_mission(EndGameChoice choice);
    std::string newest_save() const { return recordings_.newest_save(); }
    void remember_watched_match();
    void finish_watched_match();
    bool leave_result_dialog();
    void finish_returned_match();
    bool rename_last_replay(const std::string& name);
    bool replay_complete() const;
    std::string replay_complete_text() const;
    bool quit_held_ = false;
    static constexpr float kEscapeGapMs = 1000.0f;
    float escape_quiet_ms_ = kEscapeGapMs;
    bool escape_shut_ = false;
    static bool escape_hold_old();
    DisplayQuestion display_question_;
    int window_pick_ = 0;
    omc::platform::DisplayWish display_wish() const;
    bool store_display(const omc::platform::DisplayWish& w);
    void pick_display(const omc::platform::DisplayWish& w);
    bool display_frame(const render::InputState& in, render::InputState& quiet);
    void paint_display_question(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);

public:
    using LoadStep = omc::app::LoadStep;
    using StartStage = omc::app::StartStage;
    using MatchStart = omc::app::MatchStart;
    using LoadPlan = omc::app::LoadPlan;
    const LoadPlan& load_plan() const { return load_.load_plan; }

private:
    void plan_load();
    bool step_load(std::uint32_t view_w, std::uint32_t view_h);
    bool load_aside(const LoadStep& step);
    void run_load_step(const LoadStep& step, std::uint32_t view_w, std::uint32_t view_h);
    void warm_loading_screen();
    void prepare_match_models(const MeleeGame& game);
    void plan_effect_models(const MeleeGame& game, const MissionMatch* mission);
    bool run_start_stage(MatchStart& st, StartStage stage);
    bool start_stage(MatchStart& st, StartStage stage);
    bool start_setup(MatchStart& st);
    bool start_on_arena(MatchStart& st);
    bool start_on_map(MatchStart& st);
    int mission_level(const MatchStart& st) const;
    MeleeGameConfig game_config(const MatchStart& st) const;
    void start_game(const MatchStart& st);
    void give_map_heights(MatchStart& st);
    void start_world(MatchStart& st);
    void start_mission_script(const MatchStart& st);
    void start_scenery(const MatchStart& st);
    void read_upgrades_ahead();
    void start_upgrades();
    void start_rules(MatchStart& st);
    bool start_finish(const MatchStart& st);
    bool start_replay();
    void load_neutrals(const MatchStart& st, std::size_t part, std::size_t parts);
    bool build_real_map_phase(int phase);

    void capture_score();
    void set_two_player_races(Race r0, Race r1) { lobby_.set_races(r0, r1); }
    const NetLobby& seen_lobby() const { return load_.worker.busy() ? lobby_shown_ : lobby_; }
    Race race_of(std::size_t p) const { return p < lobby_.slots.size() ? lobby_.slots[p].race : Race::Terran; }
    int own_seat() const { return lobby_.own_seat(); }
    std::string seat_name(int seat) const { return lobby_.seat_name(seat, settings_.profile_name()); }
    void finish_match_setup();
    int score_seat(int side) const;
    int rival_seat() const { return own_seat() == 0 ? 1 : 0; }
    void slots_from_log(const OrderLog& log) { lobby_.seat_from_log(log); }
    shell::Faces shell_faces() const { return host_.faces(); }
    void paint_match_countdown(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    std::vector<LobbySlot>& edit_slots() { return lobby_.edit_slots(router_.top()); }
    CollectionCatalog coll_catalog_;
    bool coll_loaded_ = false;
    AchievementCatalog ach_catalog_;
    bool ach_loaded_ = false;
    std::size_t awards_kept_ = 0;
    std::map<std::string, std::int64_t> award_counts_kept_;
    bool awards_fresh_ = true;
    void capture_players();

    std::function<void()> maps_folder_cb_;
    std::function<std::string()> game_folder_cb_;
    std::function<std::string()> replays_folder_cb_;
    double double_click_ms_ = 0.0;
    std::function<void(formats::Model&, const formats::LoadedMap&)> texture_cb_;

    std::function<void(std::uint32_t, std::uint32_t, std::vector<std::uint8_t>&)> top_layer_;
    ConfigGet config_get_;
    ConfigSet config_set_;
    std::map<std::string, std::string> config_mem_;
    void ensure_overlay_font() { host_.load_fonts(store_); }
    CampaignFlow campaign_;
    MatchLoad load_;
    ShellHost host_;
    std::unique_ptr<RetailGlue> retail_;
    std::unique_ptr<shell::UiSkin> glue_skin_;
    MenuBackdrop backdrop_;
    KeptPaint over_match_;
    std::uint64_t under_key_ = 0;
    double under_ms_ = 0.0;
    double glue_clock_ms_ = 0.0;
    void release_menu_caches();
    std::string ui_signature(std::uint32_t view_w, std::uint32_t view_h, bool pointer = true) const;
    void menu_ahead_frame(std::uint32_t view_w, std::uint32_t view_h);
    bool ask_campaign_flows(bool wanted);
    bool ask_achievements(bool wanted);
    bool ask_map_starts(int index);
    bool paint_layers(std::uint32_t view_w, std::uint32_t view_h);
    MenuPainter menu_painter();
    bool paint_shell_part(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out);
    RetailGlue::Backdrop glue_screen_backdrop(ScreenId id);
};

}
