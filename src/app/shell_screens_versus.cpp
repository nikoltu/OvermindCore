#include "omc/app/setting_trouble.hpp"
#include "omc/app/shell_screens.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/app/shell_page.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;

bool versus_old() {
    static const bool old = std::getenv("OMC_VERSUS_OLD") != nullptr;
    return old;
}

namespace {

constexpr const char* kRaceTemplate[4] = {"MatchmakingRaceTileList/MatchmakingRaceTileListItemTerranTemplate",
                                          "MatchmakingRaceTileList/MatchmakingRaceTileListItemZergTemplate",
                                          "MatchmakingRaceTileList/MatchmakingRaceTileListItemProtossTemplate",
                                          "MatchmakingRaceTileList/MatchmakingRaceTileListItemRandomTemplate"};
constexpr const char* kRaceName[4] = {"TERRAN", "ZERG", "PROTOSS", "RANDOM"};
constexpr LobbyRace kRaceCell[4] = {LobbyRace::Terran, LobbyRace::Zerg, LobbyRace::Protoss, LobbyRace::Random};
constexpr const char* kTabTemplate[3] = {"MultiplayerMatchmakingFrame/MatchmakingQueueTileListItemLeft",
                                         "MultiplayerMatchmakingFrame/MatchmakingQueueTileListItemMiddle",
                                         "MultiplayerMatchmakingFrame/MatchmakingQueueTileListItemRight"};

enum class Kind { Training, Ai, Teams, Tournaments };

void paint_tile(Ui& ui, RetailGlue* rg, const char* tpl, const Rect& r, const std::string& label, const Ui::BareLook& bl, bool toggled, bool race_tile) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || !rg) return;
    ui::FrameLook lk;
    lk.hover = bl.hover;
    lk.pressed = bl.pressed;
    lk.toggled = toggled ? 1.0f : 0.0f;
    std::vector<std::string> show;
    if (race_tile && toggled) show = {"ArtContainer", "BorderGlow"};
    rg->paint_template_at(tpl, to_ui(r), *out, ui.view_w(), ui.view_h(), {{"Label", race_tile ? label : std::string()}, {"TitleLabel", std::string()}, {"LabelShadow", std::string()}}, lk,
                          [race_tile, toggled](const ui::SolvedFrame& f) {
                              if (!race_tile || f.type != "Image") return false;
                              if (f.name == "RaceIcon") return false;
                              return !(toggled && (f.name == "Base" || f.name == "BorderGlow"));
                          },
                          show);
}

void emblem(Ui& ui, RetailGlue* rg, const char* ref, const Rect& r) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || !rg) return;
    const ui::PaintImage im = rg->image(ref);
    if (!im.ok()) return;
    const float s = std::min(float(r.w()) / float(im.w), float(r.h()) / float(im.h));
    const int w = int(std::lround(float(im.w) * s)), h = int(std::lround(float(im.h) * s));
    const int cx = (r.x0 + r.x1) / 2, cy = (r.y0 + r.y1) / 2;
    ui::PaintTarget t;
    t.rgba = out;
    t.w = ui.view_w();
    t.h = ui.view_h();
    ui::blit_frame(t, cx - w / 2, cy - h / 2, cx - w / 2 + w, cy - h / 2 + h, im, ui::SliceKind::Stretch, false, 1.0f, 255, 255, 255, 1.0f, false);
}

bool versus_page(Ui& ui, ShellCtx& ctx, Kind kind) {
    chrome(ui, ctx, "VERSUS", menu_chrome_flags(), "");
    RetailGlue* rg = ctx.retail();
    const Px p = page_px(ui);
    UiState& st = ui.state();
    const char* title_key[4] = {"@UI/ScreenMultiplayer/TrainingButton", "@UI/ScreenMultiplayer/VersusAIButton", "@UI/ScreenMultiplayer/TeamButton",
                                "@UI/ScreenMultiplayer/TournamentButton"};
    const char* sub_key[4] = {"@UI/ScreenMatchmaking/TrainingDescription", "@UI/ScreenMatchmaking/VersusAIDescription",
                              "@UI/ScreenMatchmaking/TeamDescription", "@UI/ScreenMatchmaking/TournamentDescription"};
    const char* title_fb[4] = {"TRAINING", "A.I.", "TEAMS", "TOURNAMENTS"};
    const char* sub_fb[4] = {"Learn the game against a series of trained A.I. opponents", "Battle progressively more difficult computer controlled opponents",
                             "Play with friends against other teams", "Compete for the championship"};
    const int ki = int(kind);
    page_title(ui, rg, keyed(rg, title_key[ki], title_fb[ki]), keyed(rg, sub_key[ki], sub_fb[ki]));

    int race = 0;
    for (int i = 0; i < 4; ++i)
        if (kRaceCell[i] == ctx.settings.profile_race()) race = i;
    const bool playable = kind == Kind::Ai || kind == Kind::Training;
    if (kind != Kind::Tournaments) {
        for (int i = 0; i < 4; ++i) {
            const float x0 = 82.0f + 145.3f * float(i);
            const Rect r = p.r(x0, 194.0f, x0 + 133.0f, 343.0f);
            Opts o;
            o.hint = i == 3 ? "A race drawn at the start of the match." : std::string("Play as ") + kRaceName[i] + ".";
            Ui::BareLook bl;
            if (ui.bare_button(std::string("versus/race/") + kRaceName[i], r, kRaceName[i], o, &bl) && !ctx.settings.set_profile_race(kRaceCell[i]))
                ctx.fx.toast(setting_trouble(), true);
            ui.fill(r, theme::Rgb{4, 22, 46}, 235);
            ui.edge(r, i == race ? theme::Rgb{120, 200, 255} : (bl.hover > 0.01f ? theme::Rgb{70, 150, 230} : theme::Rgb{30, 100, 170}), i == race ? 2.0f : 1.0f);
            const int pad = p(30.0f * 0.72f);
            paint_tile(ui, rg, kRaceTemplate[i], Rect{r.x0 - pad, r.y0 - pad, r.x1 + pad, r.y1 + pad}, kRaceName[i], bl, i == race, true);
            ui.focus_outline(r, bl.focused);
        }
    }

    int mode = int(st.num["versus/mode"]);
    int stage = int(st.num["versus/stage"]);
    if (kind == Kind::Ai || kind == Kind::Training) {
        const int tabs = kind == Kind::Ai ? 3 : 3;
        const char* names_ai[3] = {"1VA.I.", "ARCHON V A.I.", "3VA.I."};
        const char* names_tr[3] = {"STAGE 1", "STAGE 2", "STAGE 3"};
        const float xs[3] = {82.0f, 228.0f, 362.0f};
        const float ws[3] = {150.0f, 158.0f, 158.0f};
        for (int i = 0; i < tabs; ++i) {
            const Rect r = p.r(xs[i], 378.0f, xs[i] + ws[i], 405.0f);
            Opts o;
            o.hint = kind == Kind::Ai ? "The match format." : "The stage of the training series.";
            Ui::BareLook bl;
            const std::string nm = kind == Kind::Ai ? names_ai[i] : names_tr[i];
            if (ui.bare_button(std::string(kind == Kind::Ai ? "versus/mode/" : "versus/stage/") + std::to_string(i), r, nm, o, &bl)) {
                if (kind == Kind::Ai) st.num["versus/mode"] = mode = i;
                else st.num["versus/stage"] = stage = i;
            }
            const int sel = kind == Kind::Ai ? mode : stage;
            paint_tile(ui, rg, kTabTemplate[i], r, nm, bl, i == sel, false);
            ui.text(r, nm, v2::kLabel, i == sel ? theme::Rgb{255, 255, 255} : theme::Rgb{120, 170, 220}, Align::Centre);
            ui.focus_outline(r, bl.focused);
        }
    }

    if (kind == Kind::Ai || kind == Kind::Training || kind == Kind::Teams) {
        const Rect panel = p.r(82.0f, 415.0f, 651.0f, 622.0f);
        std::vector<std::uint8_t>* out = ui.canvas();
        if (out && rg) rg->paint_template_at("StandardBattlenetTemplates/BattlenetStandardContentContainerTemplate", to_ui(panel), *out, ui.view_w(), ui.view_h(), "", ui::FrameLook{});
        const Rect art = p.r(82.0f, 415.0f, 249.0f, 622.0f);
        ui.fill(art, theme::Rgb{4, 18, 34}, 160);
        emblem(ui, rg, "@UI/Glues_Icons_Ladder_Placement", Rect{art.x0 + p(12.0f), art.y0 + p(18.0f), art.x1 - p(12.0f), art.y1 - p(18.0f)});
        const Rect tx = p.r(268.0f, 430.0f, 620.0f, 460.0f);
        std::string head, sub, desc;
        const int tier = std::max(1, std::min(7, ctx.settings.ai_difficulty()));
        if (kind == Kind::Ai) {
            static const char* heads[3] = {"1VA.I.", "ARCHON V A.I.", "3VA.I."};
            head = heads[std::max(0, std::min(2, mode))];
            int left = 2;
            const std::string stored = ctx.settings.get("versus.ai_matches_left");
            if (!stored.empty()) left = std::max(0, std::atoi(stored.c_str()));
            if (left > 0) {
                sub = std::to_string(left) + (left == 1 ? " Match Remaining" : " Matches Remaining");
                desc = "Complete a series of matches for the A.I. to determine your skill level.";
            } else {
                sub = ShellSettings::difficulty_name(tier);
                desc = "The computer opponent plays at this level. Pick a step of the bar to change it.";
            }
        } else if (kind == Kind::Training) {
            head = std::string("STAGE ") + std::to_string(stage + 1);
            sub = ShellSettings::difficulty_name(stage + 1);
            desc = "Practice against a trained A.I. opponent.";
        } else {
            head = "TEAMS";
            sub = "Not connected";
            desc = "Team matches need the online service.";
        }
        page_label(ui, rg, tx, head, "MatchmakingLeaguePanel_Title");
        {
            const Rect help = p.r(615.0f, 424.0f, 639.0f, 448.0f);
            Opts ho;
            ho.hint = kind == Kind::Ai ? "Play a series of matches against the computer; its level follows your results." : "Details of this mode.";
            Ui::BareLook hb;
            if (undrawn_answers_old() || (rg && rg->image("@UI/Glues_Icons_GenericInfo").ok())) ui.bare_button("versus/help", help, "?", ho, &hb);
            emblem(ui, rg, "@UI/Glues_Icons_GenericInfo", help);
        }
        page_label(ui, rg, p.r(268.0f, 462.0f, 620.0f, 482.0f), sub, "MatchmakingLeaguePanel_Subtitle");
        text_block(ui, p.r(268.0f, 492.0f, 600.0f, 560.0f), desc, v2::kSmall, theme::Rgb{60, 160, 255}, p(17.0f));
        if (kind == Kind::Ai && ctx.settings.get("versus.ai_matches_left") == "0") {
            const Rect bar = p.r(268.0f, 590.0f, 620.0f, 602.0f);
            for (int s = 0; s < 7; ++s) {
                const float w = float(bar.w()) / 7.0f;
                const Rect seg{bar.x0 + int(w * float(s)) + 1, bar.y0, bar.x0 + int(w * float(s + 1)) - 1, bar.y1};
                Opts o;
                o.hint = ShellSettings::difficulty_name(s + 1);
                Ui::BareLook bl;
                if (ui.bare_button("versus/tier/" + std::to_string(s + 1), seg, ShellSettings::difficulty_name(s + 1), o, &bl) &&
                    !ctx.settings.set(ShellSettings::kAiDifficultyKey, std::to_string(s + 1)))
                    ctx.fx.toast(setting_trouble(), true);
                ui.fill(seg, s < tier ? theme::Rgb{20, 119, 217} : theme::Rgb{8, 40, 80});
            }
        }
    }
    if (kind == Kind::Tournaments) {
        const Rect panel = p.r(82.0f, 240.0f, 651.0f, 420.0f);
        std::vector<std::uint8_t>* out = ui.canvas();
        if (out && rg) rg->paint_template_at("StandardBattlenetTemplates/BattlenetStandardContentContainerTemplate", to_ui(panel), *out, ui.view_w(), ui.view_h(), "", ui::FrameLook{});
        page_label(ui, rg, p.r(110.0f, 270.0f, 620.0f, 300.0f), "Not connected", "MatchmakingLeaguePanel_Subtitle");
        page_label(ui, rg, p.r(110.0f, 306.0f, 620.0f, 380.0f), "Tournaments need the online service.", "MatchmakingLeaguePanel_Details");
        Opts so;
        so.enabled = false;
        so.why_disabled = "Needs the online service.";
        ui.button("versus/schedule", p.r(82.0f, 740.0f, 289.0f, 782.0f), "VIEW SCHEDULE", ButtonKind::Normal, so);
    }

    if (playable) {
        const bool training = kind == Kind::Training;
        const bool ai_ok = kind == Kind::Ai && mode == 0;
        Opts o;
        o.trigger = "PlayNowButton";
        o.enabled = training || ai_ok;
        o.hint = "Start a match against the computer.";
        o.why_disabled = "This format needs the online service.";
        if (ui.button("versus/play", p.r(82.0f, 732.0f, 289.0f, 787.0f), "PLAY", ButtonKind::Primary, o) && o.enabled) {
            const int keep = ctx.settings.ai_difficulty();
            ctx.settings.set_opponent_race(LobbyRace::Random);
            if (training) ctx.settings.set(ShellSettings::kAiDifficultyKey, std::to_string(stage + 1));
            const bool started = ctx.start_match("PlayNowButton");
            if (training) ctx.settings.set(ShellSettings::kAiDifficultyKey, std::to_string(keep));
            if (!started) ctx.fx.toast("The match could not be started.", true);
            else if (kind == Kind::Ai) {
                const std::string stored = ctx.settings.get("versus.ai_matches_left");
                const int left = stored.empty() ? 2 : std::max(0, std::atoi(stored.c_str()));
                if (left > 0) ctx.settings.set("versus.ai_matches_left", std::to_string(left - 1));
            }
        }
    } else if (kind == Kind::Teams) {
        Opts o;
        o.enabled = false;
        o.why_disabled = "Needs the online service.";
        ui.button("versus/play", p.r(82.0f, 732.0f, 289.0f, 787.0f), "PLAY", ButtonKind::Primary, o);
    }
    toasts(ui, ctx);
    return true;
}

}

bool screen_versus_ai(Ui& ui, ShellCtx& ctx) { return versus_page(ui, ctx, Kind::Ai); }
bool screen_versus_training(Ui& ui, ShellCtx& ctx) { return versus_page(ui, ctx, Kind::Training); }
bool screen_versus_teams(Ui& ui, ShellCtx& ctx) { return versus_page(ui, ctx, Kind::Teams); }
bool screen_versus_tournaments(Ui& ui, ShellCtx& ctx) { return versus_page(ui, ctx, Kind::Tournaments); }

}
