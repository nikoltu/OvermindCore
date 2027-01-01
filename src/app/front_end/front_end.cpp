#include "omc/app/setting_trouble.hpp"
#include "omc/app/front_end.hpp"

#include <chrono>
#include <cstdlib>
#include <map>

#include "omc/app/campaign_shelf.hpp"
#include "omc/app/film_caption.hpp"
#include "omc/app/player_options.hpp"
#include "omc/app/shell_settings_touch.hpp"
#include "omc/app/ui_settings.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/platform/app_host.hpp"
#include "omc/render/first_level.hpp"
#include "omc/render/frame_limit.hpp"
#include "omc/render/window_control.hpp"
#include "omc/video/film_feed.hpp"
#include "omc/ui/blur_sheet.hpp"

#include "front_end_internal.hpp"
#include "page_kit.hpp"

namespace omc::app {

using namespace front_page;

std::uint64_t FrontEnd::new_match_seed() {
    if (std::getenv("OMC_FIXED_MATCH_SEED")) return 0;
    const std::uint64_t t = std::uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()) ^
                            (std::uint64_t(std::chrono::system_clock::now().time_since_epoch().count()) << 17);
    return (t * 0x9E3779B97F4A7C15ull) | 1ull;
}

FrontEnd::FrontEnd(data::Catalog& cat, MeleeModels& models, casc::Storage& store)
    : cat_(cat), models_(models), store_(store) {
    mend_campaign_change();
    menu_ctl_.focus = {36.0f, 36.0f, 0.0f};
    menu_ctl_.distance = 48.0f;
    menu_ctl_.yaw = 1.5707963f;
    menu_ctl_.pitch = 1.0f;
    menu_ctl_.mirror_x = false;
    setup_.maps.push_back({"", kNoArenaLabel});
}

FrontEnd::FrontEnd(data::Catalog& cat, MeleeModels& models, casc::Storage& store, const ArenaMap& arena)
    : FrontEnd(cat, models, store) {
    arena_ = &arena;
    setup_.maps[0].name = kArenaLabel;
    menu_ctl_.focus = {arena.width * 0.5f, arena.height * 0.5f, 0.0f};
}

void FrontEnd::activate(const Button& b, float mx, std::uint32_t view_w, std::uint32_t view_h) {
    (void)view_w;
    const ScreenId id = router_.top();
    auto follow = [&](const std::string& control) { router_.follow(trigger_for_control(id, control)); };
    if (id == ScreenId::GlueRoot) {
        if (quit_confirm_) {
            if (b.action == kActQuitYes) { quit_confirm_ = false; router_.follow("Esc / close client"); }
            else if (b.action == kActQuitNo) quit_confirm_ = false;
            return;
        }
        if (b.action == kActQuit) { quit_confirm_ = true; fx_.focus = -1; return; }
        follow(b.trigger);
        return;
    }
    if (id == ScreenId::Lobby) {
        if (b.action >= kMapRow0) {
            setup_.sel_map = b.action - kMapRow0;
            load_.match_error.clear();
            if (!shell_v1() && setup_.sel_map >= 0 && setup_.sel_map < int(setup_.maps.size())) settings_.set_lobby_map(setup_.maps[std::size_t(setup_.sel_map)].path);
        }
        else if (b.action == kActP0Race) {
            lobby_.p0_pick = lobby_race_cycle(lobby_.p0_pick);
            if (lobby_.p0_pick != LobbyRace::Random) lobby_.slots[0].race = Race(int(lobby_.p0_pick));
            settings_.set(ShellSettings::kProfileRaceKey, std::to_string(int(lobby_.p0_pick)));
        } else if (b.action == kActP1Race) {
            lobby_.p1_pick = lobby_race_cycle(lobby_.p1_pick);
            if (lobby_.p1_pick != LobbyRace::Random) lobby_.slots[1].race = Race(int(lobby_.p1_pick));
            if (!shell_v1()) settings_.set_opponent_race(lobby_.p1_pick);
        } else if (b.action == kActAiDiff) settings_.cycle_ai_difficulty(1);
        else if (b.action == kActSpeed) settings_.cycle_game_speed(1);
        else if (b.action == kActMapsFolder) {
            if (maps_folder_cb_) maps_folder_cb_();
            if (setup_.maps.size() <= 1) fx_.hint("No .SC2Map found in that folder - the built-in arena only");
        }
        else if (b.action == kActScrollUp) { setup_.map_scroll -= lobby_rows_per_page(view_h); clamp_map_scroll(view_h); }
        else if (b.action == kActScrollDown) { setup_.map_scroll += lobby_rows_per_page(view_h); clamp_map_scroll(view_h); }
        else if (b.action == kActBack) router_.follow("Back / leave lobby");
        else if (b.action == kActStart) {
            load_.match_seed = new_match_seed();
            const std::uint64_t match_seed = load_.match_seed ? load_.match_seed : MeleeGameConfig{}.seed;
            set_two_player_races(resolve_lobby_race(lobby_.p0_pick, match_seed, 0), resolve_lobby_race(lobby_.p1_pick, match_seed, 1));
            load_.match_error.clear();
            load_.restart();
            router_.follow("StartButton -> countdown");
        }
        return;
    }
    if (id == ScreenId::ReplayBrowse) {
        if (b.action >= kReplayRow0) recordings_.sel_replay = b.action - kReplayRow0;
        else if (b.action == kActBack) router_.follow("BackButton");
        else if (b.action == kActWatch && recordings_.sel_replay >= 0 && recordings_.sel_replay < int(recordings_.replays.size())) {
            OrderLog log;
            recordings_.writer.wait();
            if (read_order_log_file(recordings_.replays[std::size_t(recordings_.sel_replay)].path, log)) {
                if (prepare_watch(std::move(log), recordings_.replays[std::size_t(recordings_.sel_replay)].name, load_.match_error)) {
                    recordings_.replay_path = recordings_.replays[std::size_t(recordings_.sel_replay)].path;
                    router_.follow("Watch replay");
                } else fx_.toast(load_.match_error, true);
            } else {
                load_.match_error = "cannot read replay " + recordings_.replays[std::size_t(recordings_.sel_replay)].name;
                fx_.toast(load_.match_error, true);
            }
        }
        return;
    }
    if (id == ScreenId::Custom) {
        if (b.action >= kMapRow0) { setup_.sel_map = b.action - kMapRow0; load_.match_error.clear(); }
        else if (b.action == kActScrollUp) { setup_.custom_scroll -= custom_rows_per_page(view_h); clamp_custom_scroll(view_h); }
        else if (b.action == kActScrollDown) { setup_.custom_scroll += custom_rows_per_page(view_h); clamp_custom_scroll(view_h); }
        else if (b.action == kActMapsFolder) {
            if (maps_folder_cb_) maps_folder_cb_();
            if (setup_.maps.size() <= 1) fx_.hint("No .SC2Map found in that folder - the built-in arena only");
        } else follow(b.trigger);
        return;
    }
    if (id == ScreenId::Profile) {
        if (b.action == kActProfileName) profile_editing_ = !profile_editing_;
        else if (b.action == kActProfileRace) {
            settings_.cycle_profile_race(1);
            lobby_.p0_pick = settings_.profile_race();
            if (lobby_.p0_pick != LobbyRace::Random) lobby_.slots[0].race = Race(int(lobby_.p0_pick));
        } else if (b.action == kActBack) { profile_editing_ = false; router_.follow("BackButton"); }
        return;
    }
    if (id == ScreenId::Options && b.action != 0) {
        if (b.action == kActOptEngine) {
            if (!options_engine_page_) glue_cache_[std::size_t(ScreenId::Options)].tried = false;
            options_engine_page_ = true;
            fx_.focus = -1;
            return;
        }
        if (b.action >= kActOptRail0 && b.action < kActOptEngine) {
            const int i = b.action - kActOptRail0;
            if (i == kRailHotkeys) { router_.follow("HotkeysButton"); return; }
            if (options_engine_page_) glue_cache_[std::size_t(ScreenId::Options)].tried = false;
            options_engine_page_ = false;
            select_options_panel(i < kRailHotkeys ? i : i - 1);
            return;
        }
        if (b.action >= kActOptRow0) {
            const std::vector<EngineRow>& rows = engine_rows();
            const std::size_t i = std::size_t(b.action - kActOptRow0);
            if (i >= rows.size()) return;
            const EngineRow& r = rows[i];
            bool ok = true;
            if (r.kind == EngineRow::Kind::Slider) {
                const int half = b.x0 + (b.x1 - b.x0) / 2;
                const int vw = theme::scaled(64, view_h);
                const float t0 = float(half), t1 = float(b.x1 - vw);
                float f = t1 > t0 ? (mx - t0) / (t1 - t0) : 0.0f;
                f = f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
                if (std::string(r.key) == "opt/display.ui_scale") ok = settings_.set_ui_scale(kUiScaleMin + f * (kUiScaleMax - kUiScaleMin));
                else
                    for (const ShellSettings::Bus& bus : ShellSettings::buses())
                        if (std::string("opt/") + bus.key == r.key) ok = settings_.set_bus_gain(bus, f);
            } else {
                const std::string k = r.key;
                if (k == "opt/gameplay.unit_status") settings_.cycle_unit_status(1);
                else if (k == "opt/gameplay.game_speed") settings_.cycle_game_speed(1);
                else if (k == "opt/hotkey.profile") settings_.cycle_hotkey_profile(1);
                else if (k == "opt/display.mode") settings_.cycle_display_mode(1);
                else if (k == "opt/display.vsync") settings_.toggle_vsync();
            }
            if (!ok) fx_.toast(setting_trouble("The setting could not be written to the config file"), true);
            if (skirmish_) apply_settings_to_match();
            apply_performance_settings();
            return;
        }
    }
    if (id == ScreenId::VersusAI) { follow(b.trigger); return; }
    if (id == ScreenId::Options) {
        if (b.trigger.size() > 6 && b.trigger.compare(b.trigger.size() - 6, 6, "Button") == 0) {
            const std::string panel = b.trigger.substr(0, b.trigger.size() - 6) + "OptionsPanel";
            const std::vector<const char*>& panels = options_panels();
            for (std::size_t i = 0; i < panels.size(); ++i)
                if (panel == panels[i]) {
                    if (options_engine_page_) glue_cache_[std::size_t(ScreenId::Options)].tried = false;
                    options_engine_page_ = false;
                    select_options_panel(int(i));
                    return;
                }
        }
        if (b.trigger.size() > 8 && b.trigger.compare(b.trigger.size() - 8, 8, "CheckBox") == 0) { toggle_option(b.trigger); return; }
    }
    follow(b.trigger);
}

void FrontEnd::shell_keyboard(const render::InputState& in, std::uint32_t view_w, std::uint32_t view_h) {
    const ShellKeys k = ShellKeys::read(in);
    const bool pan_now[4] = {k.left, k.right, k.up, k.down};
    bool edge[4];
    for (int i = 0; i < 4; ++i) { edge[i] = pan_now[i] && !prev_pan_[i]; prev_pan_[i] = pan_now[i]; }
    const ScreenId id = router_.top();
    if (id == ScreenId::Profile && profile_editing_) {
        std::string n = settings_.profile_name();
        bool changed = false;
        if (k.typed && n.size() < 16) { n.push_back(k.typed); changed = true; }
        if (k.backspace && !n.empty()) { n.pop_back(); changed = true; }
        if (changed) settings_.set_profile_name(n);
        if (k.space || k.enter) profile_editing_ = false;
        return;
    }
    std::vector<Button> bs = screen_buttons(view_w, view_h);
    std::vector<ui::Rect> rects;
    rects.reserve(bs.size());
    for (const Button& b : bs) rects.push_back({float(b.x0), float(b.y0), float(b.x1 - b.x0), float(b.y1 - b.y0)});
    if (k.tab) fx_.focus_tab(int(bs.size()), 1);
    if (k.shift_tab) fx_.focus_tab(int(bs.size()), -1);
    const bool focused_slider = fx_.focus >= 0 && fx_.focus < int(bs.size()) && id == ScreenId::Options && bs[std::size_t(fx_.focus)].action >= kActOptRow0;
    const bool focused_picker = fx_.focus >= 0 && fx_.focus < int(bs.size()) &&
                                (bs[std::size_t(fx_.focus)].action == kActP0Race || bs[std::size_t(fx_.focus)].action == kActP1Race ||
                                 bs[std::size_t(fx_.focus)].action == kActAiDiff || bs[std::size_t(fx_.focus)].action == kActSpeed ||
                                 bs[std::size_t(fx_.focus)].action == kActProfileRace);
    if ((edge[0] || edge[1]) && (focused_slider || focused_picker)) {
        const Button& b = bs[std::size_t(fx_.focus)];
        const int dir = edge[1] ? 1 : -1;
        if (focused_slider) {
            const EngineRow& r = engine_rows()[std::size_t(b.action - kActOptRow0)];
            const std::string key = r.key;
            if (r.kind == EngineRow::Kind::Slider) {
                if (key == "opt/display.ui_scale") settings_.set_ui_scale(settings_.ui_scale() + 0.05f * float(dir));
                else
                    for (const ShellSettings::Bus& bus : ShellSettings::buses())
                        if (std::string("opt/") + bus.key == key) settings_.set_bus_gain(bus, settings_.bus_gain(bus) + 0.05f * float(dir));
            } else if (key == "opt/gameplay.unit_status") settings_.cycle_unit_status(dir);
            else if (key == "opt/gameplay.game_speed") settings_.cycle_game_speed(dir);
            else if (key == "opt/hotkey.profile") settings_.cycle_hotkey_profile(dir);
            else if (key == "opt/display.mode") settings_.cycle_display_mode(dir);
            else if (key == "opt/display.vsync") settings_.toggle_vsync();
            if (skirmish_) apply_settings_to_match();
            apply_performance_settings();
        } else if (b.action == kActAiDiff) settings_.cycle_ai_difficulty(dir);
        else if (b.action == kActSpeed) settings_.cycle_game_speed(dir);
        else if (b.action == kActProfileRace) { settings_.cycle_profile_race(dir); lobby_.p0_pick = settings_.profile_race(); if (lobby_.p0_pick != LobbyRace::Random) lobby_.slots[0].race = Race(int(lobby_.p0_pick)); }
        else activate(b, float(b.x0 + b.x1) * 0.5f, view_w, view_h);
        return;
    }
    if (edge[0]) fx_.focus_arrow(rects, -1, 0);
    if (edge[1]) fx_.focus_arrow(rects, 1, 0);
    if (edge[2]) fx_.focus_arrow(rects, 0, -1);
    if (edge[3]) fx_.focus_arrow(rects, 0, 1);
    if (id == ScreenId::Lobby || id == ScreenId::Custom) {
        int& scroll = id == ScreenId::Lobby ? setup_.map_scroll : setup_.custom_scroll;
        const int page = id == ScreenId::Lobby ? lobby_rows_per_page(view_h) : custom_rows_per_page(view_h);
        if (k.page_up) scroll -= page;
        if (k.page_down) scroll += page;
        if (k.home) scroll = 0;
        if (k.end) scroll = int(setup_.maps.size());
        if (id == ScreenId::Lobby) clamp_map_scroll(view_h); else clamp_custom_scroll(view_h);
    }
    if ((k.space || k.enter) && fx_.focus >= 0 && fx_.focus < int(bs.size())) {
        const Button b = bs[std::size_t(fx_.focus)];
        activate(b, float(b.x0 + b.x1) * 0.5f, view_w, view_h);
    }
}

void FrontEnd::apply_settings_to_match() {
    if (!skirmish_) return;
    skirmish_->settings_speed(settings_.game_speed());
    for (const ShellSettings::Bus& b : ShellSettings::buses())
        for (const char* cat : b.categories) skirmish_->set_sound_level(cat, settings_.heard_gain(b, cat));
    if (!campaign::native_switch("OMC_FILM_VOLUME_OLD"))
        for (const char* cat : {"ME", "Mission", "Movie", "TV"}) skirmish_->set_sound_level(cat, settings_.heard_gain(ShellSettings::buses().front()));
    skirmish_->set_status_bar_mode(settings_.unit_status_mode());
    skirmish_->set_flyer_helper(settings_.flyer_helper());
}

float FrontEnd::default_portrait_hz() const {
    if (portrait_full_rate_) return 0.0f;
    const char* hz = std::getenv("OMC_PORTRAIT_HZ");
    return hz ? float(std::atof(hz)) : 30.0f;
}

void FrontEnd::apply_performance_settings() {
    read_player_options(settings_);
    if (skirmish_ && campaign_.mission_match && !campaign::native_switch("OMC_SUBTITLE_LATE_OLD"))
        skirmish_->mission_hooks().subtitle_hidden = subtitle_seat(campaign_.mission_match->script(), false) == SubtitleSeat::Hidden;
    render::window_control().gamma.store(gamma_exponent(player_options().gamma));
    omc::platform::set_control_mode(settings_.control_mode());
    omc::platform::set_touch_layout(settings_.touch_layout());
    omc::platform::set_touch_pick_dp(settings_.touch_pick_dp());
    static const std::uint32_t kCapDefault = render::portrait_texture_cap();
    const std::vector<ShellSettings::Level>& tex = ShellSettings::portrait_texture_levels();
    render::portrait_texture_cap() = settings_.has(ShellSettings::kPortraitTextureKey)
                                         ? std::uint32_t(tex[std::size_t(settings_.portrait_texture_level())].value)
                                         : kCapDefault;
    const bool half = ShellSettings::console_texture_levels()[std::size_t(settings_.console_texture_level())].value != 0;
    if (render::console_texture_half() != half) {
        render::console_texture_half() = half;
        if (skirmish_) skirmish_->refresh_console_texture();
    }
    render::render_quality() = settings_.scene_quality();
    const render::RenderQuality& quality = render::render_quality();
    ui::layout_blur_low() = quality.post_level < 2;
    video::film_level() = {quality.film_side_divisor(), quality.film_rate(), quality.films_still()};
    render::frame_limit().fps.store(ShellSettings::frame_limit_levels()[std::size_t(settings_.frame_limit_level())].value);
    if (skirmish_)
        skirmish_->set_portrait_hz(settings_.has(ShellSettings::kPortraitRateKey)
                                       ? float(ShellSettings::portrait_rate_levels()[std::size_t(settings_.portrait_rate_level())].value)
                                       : default_portrait_hz());
    static const bool ui_scale_old = std::getenv("OMC_UI_SCALE_OLD") != nullptr;
    static const bool display_old = std::getenv("OMC_DISPLAY_APPLY_OLD") != nullptr;
    static const bool hotkey_old = std::getenv("OMC_HOTKEY_PROFILE_OLD") != nullptr;
    if (!ui_scale_old) {
        const float want = settings_.ui_scale();
        if (want != ui_scale_ref()) {
            ui_scale_ref() = want;
            for (GlueCacheEntry& e : glue_cache_) e.tried = false;
        }
    }
    if (!display_old) {
        render::window_control().mode.store(settings_.has(kDisplayModeKey) ? settings_.display_mode() : int(render::WindowMode::Unset));
        render::window_control().vsync.store(settings_.vsync() ? 1 : 0);
        omc::platform::display_control().set_wish(display_wish());
    }
    if (!hotkey_old) {
        std::string suffix;
        bool grid = false;
        if (settings_.has(ShellSettings::kHotkeyProfileKey)) {
            const std::string id = ShellSettings::hotkey_profiles()[std::size_t(settings_.hotkey_profile())].id;
            static std::map<std::string, std::pair<std::string, bool>> profile_cache;
            const std::string cache_key = store_.text_locale() + "/" + id;
            auto hit = profile_cache.find(cache_key);
            if (hit != profile_cache.end()) {
                suffix = hit->second.first;
                grid = hit->second.second;
            } else {
            std::vector<std::uint8_t> bytes;
            for (const std::string& loc : {store_.text_locale().empty() ? std::string("enus") : store_.text_locale(), std::string("base"), std::string("enus")}) {
                try {
                    bytes = store_.read_by_name("mods/core.sc2mod/" + loc + ".sc2data/UI/Hotkeys/" + id + ".SC2Hotkeys");
                    break;
                } catch (const std::exception&) {
                }
            }
            const std::string text(bytes.begin(), bytes.end());
            std::size_t b = 0;
            while (b < text.size()) {
                std::size_t e = text.find('\n', b);
                if (e == std::string::npos) e = text.size();
                std::string line = text.substr(b, e - b);
                while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
                if (line.compare(0, 7, "Suffix=") == 0) suffix = line.substr(7);
                if (line == "Grid=1") grid = true;
                b = e + 1;
            }
            profile_cache.emplace(cache_key, std::make_pair(suffix, grid));
            }
        }
        cat_.set_hotkey_profile(suffix, grid);
    }
}

const std::vector<const char*>& FrontEnd::options_panels() {
    static const std::vector<const char*> k = {"GameplayOptionsPanel", "GraphicsOptionsPanel",   "VideoOptionsPanel",
                                               "SoundOptionsPanel",    "VoiceOptionsPanel",      "InputOptionsPanel",
                                               "ColorOptionsPanel",    "LanguageOptionsPanel",   "ObserverOptionsPanel",
                                               "SocialOptionsPanel",   "StereoscopicOptionsPanel"};
    return k;
}

void FrontEnd::set_config_io(ConfigGet get, ConfigSet set) {
    config_get_ = get;
    config_set_ = set;
    settings_.set_io(std::move(get), std::move(set));
    shell::apply_variables_graphics(settings_);
    apply_performance_settings();
}

void FrontEnd::select_options_panel(int i) {
    if (i < 0 || std::size_t(i) >= options_panels().size() || i == options_panel_) return;
    options_panel_ = i;
    glue_cache_[std::size_t(ScreenId::Options)].tried = false;
}

std::string FrontEnd::option_key(const std::string& checkbox_name) {
    static const std::string kSuffix = "CheckBox";
    std::string base = checkbox_name;
    if (base.size() > kSuffix.size() && base.compare(base.size() - kSuffix.size(), kSuffix.size(), kSuffix) == 0)
        base.resize(base.size() - kSuffix.size());
    return "options." + base;
}

bool FrontEnd::option_checked(const std::string& checkbox_name) const {
    const std::string key = option_key(checkbox_name);
    std::string v;
    if (config_get_) v = config_get_(key);
    else {
        auto it = config_mem_.find(key);
        if (it != config_mem_.end()) v = it->second;
    }
    return v == "1" || v == "true" || v == "on";
}

void FrontEnd::toggle_option(const std::string& checkbox_name) {
    const std::string key = option_key(checkbox_name);
    const std::string v = option_checked(checkbox_name) ? "0" : "1";
    if (config_set_) config_set_(key, v);
    else config_mem_[key] = v;
}

bool FrontEnd::mission_running() const {
    return skirmish_ && (campaign_.camp_active || campaign_.mission_match || is_mission_map_path(load_.match_map_path));
}

void FrontEnd::start_skirmish() {
    clear_score();
    set_two_player_races(Race::Terran, Race::Terran);
    lobby_.p0_pick = lobby_.p1_pick = LobbyRace::Terran;
    setup_.sel_map = 0;
    begin_match();
}

bool FrontEnd::step(const render::InputState& in_host, float dt_ms,
                    std::vector<render::SceneInstance>& scene, render::Camera& cam) {
    render::InputState released;
    if (quit_held_) {
        quit_held_ = in_host.quit;
        released = in_host;
        released.quit = false;
    }
    if (!load_.worker.busy() && render::device_facts().fresh.exchange(false)) {
        const render::DeviceFacts& device = render::device_facts();
        const int level = shell::first_start_graphics(settings_, render::first_level(render::DeviceKind(device.kind.load()), device.heap_mb.load(), omc::platform::host_mobile()));
        if (level >= 0) {
            apply_performance_settings();
            fx_.toast(std::string("Graphics quality for this device: ") + shell::graphics_names("")[std::size_t(level)], false);
        }
    }
    recordings_.writer.step();
    render::InputState quiet_input;
    const bool asking = display_frame(in_host, quiet_input);
    const render::InputState& in = asking ? quiet_input : in_host.quit && quit_held_ ? released : in_host;
    const auto in_match = [this] {
        const ScreenId top = router_.top();
        return (top == ScreenId::InGame || top == ScreenId::PauseMenu || top == ScreenId::ReplayControls) && skirmish_;
    };
    const bool from_match = in_match() && omc::platform::touch_mode_on() && omc::platform::touch_source_present();
    bool more = false;
    if (touch_drain_ > 0 && !from_match) {
        --touch_drain_;
        render::InputState quiet = in;
        quiet.left_down = quiet.left_pressed = quiet.left_released = false;
        more = step_screen(quiet, dt_ms, scene, cam);
    } else {
        more = step_screen(in, dt_ms, scene, cam);
    }
    if (from_match && !in_match()) touch_drain_ = kTouchTapFrames;
    if (!load_.worker.busy()) host_.menu_sound.open(cat_, store_);
    host_.menu_sound.frame(host_.ui.sounds, host_.ui.modal, router_, router_.top() != ScreenId::Loading && skirmish_ != nullptr, settings_);
    if (render::frame_prof().sink.part) {
        const ScreenId top = router_.top();
        const auto tab = host_.ui.num.find("settings/tab");
        render::frame_prof_part(!host_.ui.modal.empty()                                      ? host_.ui.modal
                                : top == ScreenId::Options && tab != host_.ui.num.end()      ? "tab " + std::to_string(tab->second)
                                : top == ScreenId::Campaign && campaign_.camp_view           ? "page " + std::to_string(campaign_.camp_view)
                                                                                             : std::string());
    }
    return more;
}

void FrontEnd::request_boot_screen(const std::string& name) { boot_screen_request() = name; }

bool FrontEnd::result_over_match() const {
    return host_.result_kept && router_.top() == ScreenId::GameResult && skirmish_ != nullptr;
}

bool FrontEnd::settings_over_match() const {
    const ScreenId top = router_.top();
    if (top == ScreenId::Loading || !skirmish_) return false;
    if (top == ScreenId::LoadGame && host_.result_kept && router_.contains(ScreenId::GameResult)) return true;
    if (top == ScreenId::LoadGame || top == ScreenId::Achievements) return router_.contains(ScreenId::PauseMenu);
    return top == ScreenId::Options && (router_.contains(ScreenId::PauseMenu) || (host_.result_kept && router_.contains(ScreenId::GameResult)));
}

bool FrontEnd::enter_screen(const std::string& boot_name) {
    if (boot_name == "options/data_setup") {
        router_.unwind_to(ScreenId::GlueRoot);
        router_.push(ScreenId::Options);
        router_.push(ScreenId::DataSetup);
        return true;
    }
    const ScreenId id = screen_from_boot_name(boot_name);
    switch (id) {
        case ScreenId::Count:
        case ScreenId::Boot:
        case ScreenId::Login:
        case ScreenId::Loading:
        case ScreenId::InGame:
        case ScreenId::PauseMenu:
        case ScreenId::ReplayControls:
            return false;
        case ScreenId::Options:
        case ScreenId::Profile:
            router_.unwind_to(ScreenId::GlueRoot);
            router_.push(id);
            return true;
        case ScreenId::Hotkeys:
            router_.unwind_to(ScreenId::GlueRoot);
            router_.push(ScreenId::Options);
            router_.push(id);
            return true;
        case ScreenId::Portraits:
            router_.unwind_to(ScreenId::GlueRoot);
            router_.push(ScreenId::Profile);
            router_.push(id);
            return true;
        default:
            router_.unwind_to(id);
            return true;
    }
}

}
