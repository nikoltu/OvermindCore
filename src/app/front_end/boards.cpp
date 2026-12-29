#include "omc/app/front_end.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/app/ui_settings.hpp"

#include "front_end_internal.hpp"
#include "page_kit.hpp"
#include "pages.hpp"

namespace omc::app {

using namespace front_page;

namespace {

const char* race_name(Race r) {
    switch (r) {
        case Race::Protoss: return "Protoss";
        case Race::Zerg:    return "Zerg";
        case Race::Terran:
        default:            return "Terran";
    }
}

void fill_looks(std::vector<Ctl>& ctls, const ShellFx& fx, float mouse_x, float mouse_y, bool left_down) {
    const float pulse = fx.pulse();
    for (std::size_t i = 0; i < ctls.size(); ++i) {
        Ctl& c = ctls[i];
        c.look.hover = fx.hover(c.key);
        c.look.focused = fx.focus == int(i);
        c.look.pulse = pulse;
        c.look.pressed = left_down && c.look.hover > 0.0f && mouse_x >= float(c.x0) && mouse_x < float(c.x1) &&
                         mouse_y >= float(c.y0) && mouse_y < float(c.y1);
    }
}

}

void FrontEnd::board_root(front_page::Board& b, std::vector<front_page::Ctl>& ctls) {
    if (quit_confirm_) {
        std::vector<Ctl> under;
        for (const Button& bt : menu_buttons(b.w, b.h)) {
            Ctl k;
            k.x0 = bt.x0; k.y0 = bt.y0; k.x1 = bt.x1; k.y1 = bt.y1;
            k.label = bt.label;
            k.key = bt.trigger;
            k.live = bt.action != 0 || router_.edge_for(trigger_for_control(ScreenId::GlueRoot, bt.trigger)) != nullptr;
            under.push_back(std::move(k));
        }
        draw_shell_root(b, under);
        draw_quit_dialog(b, ctls);
    } else {
        draw_shell_root(b, ctls);
    }
}

void FrontEnd::board_home(front_page::Board& b, std::vector<front_page::Ctl>& ctls) {
    draw_home(b, ctls);
    for (const Ctl& c : ctls)
        if (c.key == "PlayButton")
            card(b, c.x0, c.y0, c.x1, c.y1, "PLAY", "Versus A.I., a custom map, or a replay.", "-> PLAY", c.look);
}

void FrontEnd::board_profile(front_page::Board& b, std::vector<front_page::Ctl>& ctls) {
    ProfileInfo info;
    info.name = settings_.profile_name();
    info.editing = profile_editing_;
    info.matches = settings_.get_int(ShellSettings::kProfileMatchesKey, 0);
    info.wins = settings_.get_int(ShellSettings::kProfileWinsKey, 0);
    info.draws = settings_.get_int(ShellSettings::kProfileDrawsKey, 0);
    info.caret = fx_.pulse();
    draw_profile(b, ctls, info);
}

void FrontEnd::board_custom(front_page::Board& b, std::vector<front_page::Ctl>& ctls) {
    for (Ctl& c : ctls) c.selected = c.action >= kMapRow0 && (c.action - kMapRow0) == setup_.sel_map;
    CustomInfo info;
    info.selected = setup_.sel_map >= 0 && setup_.sel_map < int(setup_.maps.size()) ? setup_.maps[std::size_t(setup_.sel_map)].name : std::string("-");
    info.size_line = setup_.sel_map > 0 && setup_.sel_map < int(setup_.maps.size())
                         ? (setup_.maps[std::size_t(setup_.sel_map)].casc ? "Install map (CASC)" : setup_.maps[std::size_t(setup_.sel_map)].path)
                         : std::string("Built-in arena: 72x72, no cliffs");
    const int page = custom_rows_per_page(b.h);
    const int last = std::min(int(setup_.maps.size()), setup_.custom_scroll + page);
    info.count_line = int(setup_.maps.size()) > 1
                          ? std::to_string(setup_.maps.size() - 1) + " maps, showing " + std::to_string(setup_.custom_scroll + 1) + "-" + std::to_string(last)
                          : std::string("no .SC2Map found - the built-in arena only");
    info.error = load_.match_error;
    info.preview = map_preview(setup_.sel_map);
    info.preview_pending = false;
    draw_custom(b, ctls, info);
}

void FrontEnd::board_replays(front_page::Board& b, std::vector<front_page::Ctl>& ctls) {
    band_flow_strip(b, "REPLAYS");
    for (Ctl& c : ctls) c.selected = c.action >= kReplayRow0 && c.action - kReplayRow0 == recordings_.sel_replay;
    for (const Ctl& c : ctls) {
        if (c.action == kActWatch) button_primary(b, c.x0, c.y0, c.x1, c.y1, "WATCH", theme::kTypePrimaryLg, c.look);
        else if (c.action == kActBack) button_secondary(b, c.x0, c.y0, c.x1, c.y1, "BACK", theme::kTypeSecondaryLg, c.look);
        else if (c.action >= kReplayRow0) list_row(b, c.x0, c.y0, c.x1, c.y1, c.label, c.selected, c.look);
    }
    if (recordings_.replays.empty())
        text_at(b, b.s(theme::kScreenPad), b.s(theme::kFlowStripH) + b.s(theme::kPagePad) * 2,
                recordings_.replays_dir.empty() ? "no replays folder is configured - every finished match would be recorded there"
                                     : "no replays in " + recordings_.replays_dir + " - a finished match is recorded there",
                theme::kTypeBody, theme::kTextMuted);
    else if (recordings_.sel_replay < 0)
        text_at(b, b.s(theme::kScreenPad), b.by(theme::kFooterH + theme::kPagePad + theme::kPrimaryH + theme::kPagePad),
                "select a recording, then WATCH", theme::kTypeCaption, theme::kTextMuted);
    if (!load_.match_error.empty())
        text_at(b, b.s(theme::kScreenPad), b.by(theme::kFooterH + theme::kPagePad), load_.match_error, theme::kTypeCaption, theme::kErr);
    band_footer(b);
}

void FrontEnd::board_options(front_page::Board& b, std::vector<front_page::Ctl>& ctls) {
    OptionsInfo info;
    info.engine_page = options_engine_page_;
    info.selected_rail = options_engine_page_ ? kRailEngine : (options_panel_ < kRailHotkeys ? options_panel_ : options_panel_ + 1);
    info.documents = int(screen_layouts(ScreenId::Options).size());
    for (const EngineRow& r : engine_rows()) {
        const std::string key = r.key;
        std::string v;
        float f = 0.0f;
        bool bus_row = false;
        for (const ShellSettings::Bus& bus : ShellSettings::buses())
            if (std::string("opt/") + bus.key == key) {
                f = settings_.bus_gain(bus);
                v = std::to_string(int(f * 100.0f + 0.5f)) + " %";
                bus_row = true;
            }
        if (!bus_row) {
            if (key == "opt/gameplay.unit_status") v = ShellSettings::unit_status_names()[std::size_t(settings_.unit_status_mode())];
            else if (key == "opt/gameplay.game_speed") v = ShellSettings::speed_name(settings_.game_speed());
            else if (key == "opt/hotkey.profile") v = ShellSettings::hotkey_profiles()[std::size_t(settings_.hotkey_profile())].name;
            else if (key == "opt/display.mode") v = ShellSettings::display_mode_name(settings_.display_mode());
            else if (key == "opt/display.vsync") { f = settings_.vsync() ? 1.0f : 0.0f; v = settings_.vsync() ? "On" : "Off"; }
            else if (key == "opt/display.ui_scale") {
                const float s = settings_.ui_scale();
                f = (s - kUiScaleMin) / (kUiScaleMax - kUiScaleMin);
                v = format_ui_scale(s);
            }
        }
        info.row_values.push_back(v);
        info.row_fracs.push_back(f);
    }
    draw_options(b, ctls, info);
    if (!options_engine_page_)
        for (const Ctl& c : ctls) {
            if (!c.selected || c.key.size() <= 8 || c.key.compare(c.key.size() - 8, 8, "CheckBox") != 0) continue;
            const int inset = std::max(2, (c.x1 - c.x0) / 5);
            draw::fill_a(b.out, b.w, b.h, c.x0 + inset, c.y0 + inset, c.x1 - inset, c.y1 - inset,
                         theme::kAccent.r, theme::kAccent.g, theme::kAccent.b, 255);
        }
}

void FrontEnd::board_loading(front_page::Board& b) {
    LoadInfo info;
    info.map_name = setup_.sel_map >= 0 && setup_.sel_map < int(setup_.maps.size()) ? setup_.maps[setup_.sel_map].name
                                                                 : std::string("-");
    info.p0_race = race_name(race_of(std::size_t(own_seat())));
    info.p1_race = race_name(race_of(std::size_t(rival_seat())));
    const std::vector<data::TeamColor> tc = data::team_colors(cat_);
    auto to_rgb = [](const float v[4]) {
        auto ch = [](float f) {
            const int n = int(f * 255.0f + 0.5f);
            return std::uint8_t(n < 0 ? 0 : (n > 255 ? 255 : n));
        };
        return theme::Rgb{ch(v[0]), ch(v[1]), ch(v[2])};
    };
    static const bool raw_slots = std::getenv("OMC_SHELL_TEAM_SLOT_RAW") != nullptr;
    const data::TeamColor* c0 = nullptr;
    const data::TeamColor* c1 = nullptr;
    for (const data::TeamColor& t : tc) {
        if (t.slot == (raw_slots ? 0 : 1)) c0 = &t;
        if (t.slot == (raw_slots ? 1 : 2)) c1 = &t;
    }
    if (c0 && c1) {
        info.p0_color = to_rgb(c0->diffuse);
        info.p1_color = to_rgb(c1->diffuse);
        info.have_colors = true;
    }
    info.done = int(load_.load_plan.done);
    info.total = int(load_.load_plan.steps.size());
    info.stage = load_.load_plan.label;
    info.pulse = fx_.pulse();
    if (!recordings_.replay_pending) {
        info.difficulty = ShellSettings::difficulty_name(settings_.ai_difficulty());
        info.speed = ShellSettings::speed_name(settings_.game_speed());
    }
    draw_loading(b, info);
}

void FrontEnd::board_lobby(front_page::Board& b, std::vector<front_page::Ctl>& ctls) {
    for (Ctl& c : ctls) c.selected = c.action >= kMapRow0 && (c.action - kMapRow0) == setup_.sel_map;
    LobbyInfo info;
    info.selected = setup_.sel_map >= 0 && setup_.sel_map < int(setup_.maps.size()) ? setup_.maps[setup_.sel_map].name
                                                                 : std::string("-");
    const int page = lobby_rows_per_page(b.h);
    const int last = std::min(int(setup_.maps.size()), setup_.map_scroll + page);
    info.count_line = int(setup_.maps.size()) > 1
                          ? std::to_string(setup_.maps.size() - 1) + " maps, showing " +
                                std::to_string(setup_.map_scroll + 1) + "-" + std::to_string(last)
                          : std::string("no .SC2Map found - the built-in arena only");
    info.error = load_.match_error;
    info.host_name = settings_.profile_name();
    info.preview = map_preview(setup_.sel_map);
    draw_lobby(b, ctls, info, kActStart, kActBack, kActMapsFolder, kMapRow0);
}

void FrontEnd::board_other(ScreenId screen, front_page::Board& b, std::vector<front_page::Ctl>& ctls) {
    draw_glue_screen(screen, b.w, b.h, b.out);
    for (const Ctl& c : ctls) {
        if (c.x1 <= c.x0 || c.y1 <= c.y0) continue;
        button_menu(b, c.x0, c.y0, c.x1, c.y1, c.label, false, c.live, c.look);
    }
    if (screen == ScreenId::Score) draw_score_table(b.w, b.h, b.out);
}

void FrontEnd::board_tooltip(ScreenId screen, front_page::Board& b, const std::vector<front_page::Ctl>& ctls) {
    if (!fx_.tip_due() || fx_.tip_key.empty()) return;
    std::string tip = shell_tooltip(fx_.tip_key);
    if (tip.empty() && screen == ScreenId::Lobby) {
        for (const Ctl& c : ctls)
            if (c.key == fx_.tip_key) {
                if (c.action == kActP0Race) tip = shell_tooltip("Player race");
                else if (c.action == kActP1Race) tip = shell_tooltip("AI race");
                else if (c.action == kActAiDiff) tip = shell_tooltip("AI difficulty");
                else if (c.action == kActSpeed) tip = shell_tooltip("Game speed");
                else if (c.action >= kMapRow0) tip = setup_.maps[std::size_t(c.action - kMapRow0)].casc ? "An install map, read from the CASC store" : setup_.maps[std::size_t(c.action - kMapRow0)].path;
            }
    }
    if (tip.empty() && screen == ScreenId::Custom)
        for (const Ctl& c : ctls)
            if (c.key == fx_.tip_key && c.action >= kMapRow0)
                tip = setup_.maps[std::size_t(c.action - kMapRow0)].casc ? "An install map, read from the CASC store" : setup_.maps[std::size_t(c.action - kMapRow0)].path;
    draw_tooltip(b, int(mouse_x_), int(mouse_y_), tip);
}

void FrontEnd::board_ground(ScreenId screen, front_page::Board& b) const {
    const float lit = fx_.fade();
    switch (screen) {
        case ScreenId::GlueRoot:
        case ScreenId::Home:
            background(b, mix_rgb(theme::kGround, theme::kVignetteCore, lit), theme::kGround);
            break;
        case ScreenId::Loading:
            background(b, mix_rgb(theme::kGround, theme::kVignetteLoad, lit), theme::kGround);
            break;
        case ScreenId::PauseMenu:
            background(b, mix_rgb(theme::kGroundDeep, theme::kVignettePause, lit), theme::kGroundDeep);
            break;
        default:
            background(b, mix_rgb(theme::kGround, theme::kVignetteLobby, lit), theme::kGround);
            break;
    }
}

std::vector<front_page::Ctl> FrontEnd::board_controls(ScreenId screen, std::uint32_t view_w, std::uint32_t view_h) {
    std::vector<Ctl> ctls;
    const std::vector<Button> bs = screen_buttons(view_w, view_h);
    for (const Button& bt : bs) {
        Ctl k;
        k.x0 = bt.x0;
        k.y0 = bt.y0;
        k.x1 = bt.x1;
        k.y1 = bt.y1;
        k.label = bt.label;
        k.key = bt.trigger.empty() ? bt.label : bt.trigger;
        k.action = bt.action;
        k.live = bt.action != 0 || router_.edge_for(trigger_for_control(screen, k.key)) != nullptr;
        if (screen == ScreenId::Options && k.key.size() > 8 && k.key.compare(k.key.size() - 8, 8, "CheckBox") == 0) {
            k.live = true;
            k.selected = option_checked(k.key);
        }
        if (screen == ScreenId::Options && k.key.size() > 6 && k.key.compare(k.key.size() - 6, 6, "Button") == 0 &&
            k.action == 0)
            k.live = true;
        ctls.push_back(std::move(k));
    }
    fill_looks(ctls, fx_, mouse_x_, mouse_y_, left_down_);
    return ctls;
}

void FrontEnd::paint_board(ScreenId screen, front_page::Board& b) {
    board_ground(screen, b);
    std::vector<Ctl> ctls = board_controls(screen, b.w, b.h);
    switch (screen) {
        case ScreenId::GlueRoot: board_root(b, ctls); break;
        case ScreenId::Home: board_home(b, ctls); break;
        case ScreenId::Profile: board_profile(b, ctls); break;
        case ScreenId::Custom: board_custom(b, ctls); break;
        case ScreenId::ReplayBrowse: board_replays(b, ctls); break;
        case ScreenId::Options: board_options(b, ctls); break;
        case ScreenId::Loading: board_loading(b); break;
        case ScreenId::Lobby: board_lobby(b, ctls); break;
        case ScreenId::VersusAI: draw_play_hub(b, ctls); break;
        case ScreenId::PauseMenu: draw_pause(b, ctls); break;
        default: board_other(screen, b, ctls); break;
    }
    draw_toasts(b, fx_.toasts());
    board_tooltip(screen, b, ctls);
}

}
