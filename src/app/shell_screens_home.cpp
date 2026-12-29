#include "omc/app/shell_screens.hpp"
#include "omc/app/shell_scene_lease.hpp"
#include "omc/platform/file.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <utility>

#include "omc/app/shell_emblem.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/core/client_identity.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;
namespace L = layout::s10_home;

namespace {

const char* race_word(Race r) { return r == Race::Protoss ? "Protoss" : (r == Race::Zerg ? "Zerg" : "Terran"); }

std::string clock_text(long long ticks, int ticks_per_second) {
    const long long s = ticks_per_second > 0 ? ticks / ticks_per_second : 0;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%lld:%02lld", s / 60, s % 60);
    return buf;
}

std::string stamp_text(const std::string& t) {
    if (t.size() < 13 || t[8] != '-') return t;
    return t.substr(0, 4) + "-" + t.substr(4, 2) + "-" + t.substr(6, 2) + " " + t.substr(9, 2) + ":" + t.substr(11, 2);
}

}

bool home_glue_old() {
    static const bool old = std::getenv("OMC_HOME_GLUE_OLD") != nullptr;
    return old;
}

bool home_rows_old() {
    static const bool old = std::getenv("OMC_HOME_ROWS_OLD") != nullptr;
    return old;
}

float home_row_grow(const Ui& ui) { return ui.touch_row(0) > 0 ? 1.5f : 1.0f; }

bool home_news_old() {
    static const bool old = std::getenv("OMC_HOME_NEWS_OLD") != nullptr;
    return old;
}

bool home_party_old() {
    static const bool old = std::getenv("OMC_HOME_PARTY_OLD") != nullptr;
    return old;
}

bool home_chat_old() {
    static const bool old = std::getenv("OMC_HOME_CHAT_OLD") != nullptr;
    return old;
}

namespace {

Rect px_rect(const ui::Rect& r) {
    return Rect{int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h))};
}

struct HomeGlue {
    Rect tile;
    Rect row[2];
    float scale = 0.0f;
    int item = -1;
};

HomeGlue home_glue_layout(Ui& ui, ShellCtx& ctx, RetailGlue& rg) {
    const RetailGlue::Scene* s = rg.scene("ScreenHome/ScreenHome", ui.view_w(), ui.view_h(), {"LandingScreen", "HomeLogo"});
    if (!s) return HomeGlue{};
    const int land = rg.find(*s, "LandingScreen");
    const int item = rg.find(*s, "Item0", "TileList");
    const int logo = rg.find(*s, "HomeLogo");
    if (land < 0 || item < 0) return HomeGlue{};
    const float k = s->scale();
    const Rect col = px_rect(rg.px_rect(*s, land));
    const Rect tile = px_rect(rg.px_rect(*s, item));
    const int foot = int(std::lround((RetailGlue::kRefH - 64.0f) * k));
    const int gap = int(std::lround(10.0f * k)), inset = int(std::lround(8.0f * k));
    const Rect widgets{col.x0 + inset, tile.y1 + gap, col.x1 - inset, foot};
    const int right_w = int(std::lround(1040.0f * k));
    const Rect right{int(ui.view_w()) - (col.x0 - 0) - right_w, tile.y0, int(ui.view_w()) - col.x0, tile.y0 + int(std::lround(632.0f * k * 1040.0f / 1109.0f))};
    ui.remap({Ui::Remap{layout::R{L::kPlay.x, L::kPlay.y, L::kPlay.w, L::kPlay.h}, tile},
              Ui::Remap{layout::R{64.0f, 430.0f, 800.0f, 660.0f}, widgets},
              Ui::Remap{layout::R{960.0f, 256.0f, 1109.0f, 632.0f}, right}});
    Rect rows[2];
    if (!home_news_old()) {
        const float row_k = k * home_row_grow(ui);
        const int rw = int(std::lround(500.0f * row_k)), rh = int(std::lround(77.0f * row_k));
        const int top = tile.y0 + int(std::lround(9.5f * k)), pitch = int(std::lround(87.5f * row_k));
        for (int i = 0; i < 2; ++i) rows[i] = Rect{tile.x0, top + pitch * i, tile.x0 + rw, top + pitch * i + rh};
    }
    ui.publish_region("home/landing", col);
    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        if (logo >= 0)
            rg.paint_template_at("StandardBattlenetTemplates/HomeScreenLogo", rg.px_rect(*s, logo), *out, ui.view_w(), ui.view_h(), std::string(), ui::FrameLook{});
    }
    (void)ctx;
    HomeGlue g{tile, {rows[0], rows[1]}, k, item};
    return g;
}

void paint_home_tile(Ui& ui, RetailGlue& rg, const HomeGlue& g, const std::vector<std::pair<std::string, std::string>>& texts, const ui::FrameLook& look) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || g.item < 0) return;
    const RetailGlue::Scene* base = rg.scene("ScreenHome/ScreenHome", ui.view_w(), ui.view_h(), {"LandingScreen", "HomeLogo"});
    if (!base) return;
    const SceneLease lease(base);
    RetailGlue::Scene& s = lease.scene();
    const int d = s.frames[std::size_t(g.item)].depth;
    std::vector<bool> used(texts.size(), false);
    for (std::size_t j = std::size_t(g.item); j < s.frames.size() && (j == std::size_t(g.item) || s.frames[j].depth > d); ++j) {
        for (std::size_t q = 0; q < texts.size(); ++q)
            if (!used[q] && s.frames[j].name == texts[q].first) {
                s.frames[j].text = texts[q].second;
                s.props[j].has_text = !texts[q].second.empty();
                used[q] = true;
                break;
            }
    }
    rg.paint(s, *out, ui.view_w(), ui.view_h(), [look](const std::string&) { return look; },
             [](const ui::SolvedFrame& f) { return f.type == "BlurFrame" || f.name == "BackgroundBlur" || f.name == "LowImage"; }, g.item);
}

}

namespace {

struct HomeSetup {
    int map_index = -1;
    bool have_map = false;
    std::string map_name, matchup, speed;
};

HomeSetup home_setup(ShellCtx& ctx) {
    HomeSetup m;
    m.map_index = ctx.setup_map();
    m.have_map = m.map_index >= 0;
    if (m.have_map) m.map_name = ctx.map_title(m.map_index);
    m.matchup = std::string(lobby_race_name(ctx.settings.profile_race())) + " vs " + lobby_race_name(ctx.settings.opponent_race()) + " A.I. (" +
                ShellSettings::difficulty_name(ctx.settings.ai_difficulty()) + ")";
    m.speed = ShellSettings::speed_name(ctx.settings.game_speed());
    return m;
}

void start_last_setup(ShellCtx& ctx) {
    if (!ctx.start_match("PlayNowButton")) {
        ctx.router.follow("PlayButton");
        ctx.fx.toast(ctx.stored_map_label() + " is no longer available. Pick another map.", true);
    }
}

void news_rows(Ui& ui, ShellCtx& ctx, const HomeSetup& m, RetailGlue& rg, const HomeGlue& glue) {
    const float k = (glue.scale > 0.0f ? glue.scale : 1.0f) * home_row_grow(ui);
    const std::string play_sub = m.have_map ? m.matchup + " - " + m.speed : std::string("No maps found. Add a maps folder.");
    struct NewsRow {
        const char* id;
        const char* trigger;
        const char* hint;
        std::string title, sub;
        bool enabled;
        const IconAtlas::Icon* icon;
    };
    const NewsRow news[2] = {
        {"PlayCard", "PlayNowButton", "Start a 1v1 against the A.I. with your last setup.", m.have_map ? "Play: " + m.map_name : std::string("Play"), play_sub,
         m.have_map, m.have_map ? ctx.map_preview(m.map_index) : &shell_emblem(true)},
        {"CampaignCard", "CampaignSoonButton", "The story missions.", "Campaign", "Pick a mission", true, &shell_emblem(true)},
    };
    for (int i = 0; i < 2; ++i) {
        const NewsRow& n = news[i];
        const Rect r = glue.row[i];
        Opts o;
        o.trigger = n.trigger;
        o.enabled = n.enabled;
        o.hint = n.hint;
        o.why_disabled = "No maps found. Add a maps folder in the skirmish setup.";
        Ui::BareLook bl;
        bool go = ui.bare_button(n.id, r, n.title, o, &bl);
        if (i == 0 && !go && m.have_map && ui.enter_pending() && ui.state().modal.empty() && ui.state().open_dropdown.empty()) {
            ui.use_enter();
            go = true;
        }
        if (go) {
            if (i == 0) start_last_setup(ctx);
            else ctx.router.follow(n.trigger);
        }
        const bool grown = home_row_grow(ui) > 1.0f;
        if (std::vector<std::uint8_t>* out = ui.canvas()) {
            ui::FrameLook look;
            look.hover = bl.hover;
            look.pressed = bl.pressed;
            rg.paint_template_at("CoopMutatorAdvertisementFrame/CoopMutatorAdvertisementFrameTemplate",
                                  ui::Rect{float(r.x0), float(r.y0), float(r.w()), float(r.h())}, *out, ui.view_w(), ui.view_h(),
                                  {{"DescriptionLabel", grown ? std::string() : n.title}, {"DescriptionSubLabel", grown ? std::string() : n.sub}}, look,
                                  [](const ui::SolvedFrame& f) { return f.name == "IconImage"; });
        }
        const int side = int(std::lround(54.0f * k));
        const int ix = r.x0 + int(std::lround(18.0f * k)), iy = r.y0 + (r.h() - side) / 2;
        ui.picture(Rect{ix, iy, ix + side, iy + side}, n.icon);
        if (grown) {
            const int tx = ix + side + int(std::lround(18.0f * k)), mid = r.y0 + r.h() * 11 / 20, top = r.y0 + r.h() / 10;
            ui.text(Rect{tx, top, r.x1 - side / 4, mid}, n.title, v2::kBody, n.enabled ? v2::kTextHi : v2::kTextDisabled);
            ui.text(Rect{tx, mid, r.x1 - side / 4, r.y1 - r.h() / 8}, n.sub, v2::kSmall, v2::kTextBody);
        }
        ui.focus_outline(r, bl.focused);
    }
}

void play_tile(Ui& ui, ShellCtx& ctx, const HomeSetup& m, RetailGlue& rg, const HomeGlue& glue) {
    const Rect tile = glue.tile;
    Opts o;
    o.trigger = "PlayNowButton";
    o.enabled = m.have_map;
    o.hint = "Start a 1v1 against the A.I. with your last setup.";
    o.why_disabled = "No maps found. Add a maps folder in the skirmish setup.";
    Ui::BareLook bl;
    bool go = ui.bare_button("PlayCard", tile, "PLAY", o, &bl);
    if (!go && m.have_map && ui.enter_pending() && ui.state().modal.empty() && ui.state().open_dropdown.empty()) {
        ui.use_enter();
        go = true;
    }
    if (go) start_last_setup(ctx);
    ui::FrameLook look;
    look.hover = bl.hover;
    look.pressed = bl.pressed;
    look.disabled = !m.have_map;
    paint_home_tile(ui, rg, glue,
                    {{"TitleLabel", m.have_map ? m.map_name : std::string("No maps found")}, {"Label", "PLAY"}}, look);
    const int line = ui.px(28.0f), mid = tile.y0 + tile.h() * 2 / 5;
    ui.text(Rect{tile.x0 + ui.px(24.0f), mid - line, tile.x1 - ui.px(24.0f), mid}, m.have_map ? m.matchup : std::string("Add a maps folder in the skirmish setup."),
            v2::kBody, v2::kTextHi, Align::Centre);
    if (m.have_map) ui.text(Rect{tile.x0 + ui.px(24.0f), mid, tile.x1 - ui.px(24.0f), mid + line}, m.speed, v2::kSmall, v2::kTextBody, Align::Centre);
    ui.focus_outline(tile, bl.focused);
}

void play_card(Ui& ui, ShellCtx& ctx, const HomeSetup& m) {
    Opts o;
    o.trigger = "PlayNowButton";
    o.enabled = m.have_map;
    o.hint = "Start a 1v1 against the A.I. with your last setup.";
    o.why_disabled = "No maps found. Add a maps folder in the skirmish setup.";
    const Rect r = ui.at(L::kPlay);
    if (ui.button("PlayCard", r, "", ButtonKind::Primary, o)) start_last_setup(ctx);
    const theme::Rgb hi = m.have_map ? v2::kTextHi : v2::kTextDisabled;
    const int thumb = ui.px(112.0f), inset = ui.px(24.0f), pad = ui.px(32.0f);
    const Rect tr{r.x1 - inset - thumb, r.y0 + inset, r.x1 - inset, r.y0 + inset + thumb};
    const int text_x1 = tr.x0 - inset;
    ui.text(Rect{r.x0 + pad, r.y0 + ui.px(28.0f), text_x1, r.y0 + ui.px(84.0f)}, "PLAY", v2::kButtonXl, hi);
    ui.text(Rect{r.x0 + pad, r.y0 + ui.px(92.0f), text_x1, r.y0 + ui.px(120.0f)}, m.have_map ? m.matchup : std::string("No maps found"), v2::kBody, hi);
    if (m.have_map) {
        ui.text(Rect{r.x0 + pad, r.y0 + ui.px(124.0f), text_x1, r.y0 + ui.px(150.0f)}, m.map_name + " - " + m.speed, v2::kSmall, v2::kTextBody);
        ui.image(tr, ctx.map_preview(m.map_index), draw::Fit::Contain, "", 2.0f);
    }
}

void menu_rows(Ui& ui, ShellCtx& ctx) {
    struct Row {
        const layout::R& rect;
        const char* id;
        const char* label;
        const char* trigger;
        char hotkey;
        const char* hint;
        const char* tag;
    };
    const Row rows[] = {
        {L::kSkirmishSetup, "SkirmishSetupRow", "Skirmish setup", "PlayButton", 'S', "Pick the map, the races, the A.I. tier and the speed.", ""},
        {L::kCustomGame, "CustomGameRow", "Custom game", "CustomButton", 'C', "Any map, every start location: you, A.I., open or closed, and the match options.", ""},
        {L::kReplaysAndSaves, "ReplaysRow", "Replays and saves", "ReplayButton", 'R', "Watch a recorded match or resume a saved one.", ""},
        {L::kProfile, "ProfileRow", "Profile", "ProfileButton", 'P', "Your name, race, portrait and record.", ""},
        {L::kSettings, "SettingsRow", "Settings", "menu/Options", 'O', "Gameplay, video, audio and controls.", ""},
        {L::kLanGame, "LanGameRow", "LAN game", "LanButton", 0, "Host or join a game on the local network.", ""},
        {L::kCampaign, "CampaignRow", "Campaign", "CampaignSoonButton", 0, "The story campaigns come after version 1.0.", "SOON"},
        {L::kQuit, "Quit game", "Quit", "", 'Q', "Leave the client (asks first).", ""},
    };
    for (const Row& row : rows) {
        Opts o;
        o.trigger = row.trigger;
        o.hotkey = row.hotkey;
        o.hint = row.hint;
        o.tag = row.tag;
        if (!ui.button(row.id, ui.at(row.rect), row.label, ButtonKind::Menu, o)) continue;
        if (row.trigger[0]) ctx.router.follow(row.trigger);
        else ui.open_modal("quit");
    }
    Opts a;
    a.trigger = "Credits entry";
    a.hint = "What this is, which build, licences.";
    if (ui.button("AboutButton", ui.at(L::kAbout), "About", ButtonKind::Ghost, a)) ctx.router.follow("Credits entry");
}

void last_match_card(Ui& ui, ShellCtx& ctx, const HomeSetup& m) {
    const ShellSettings::LastMatch last = ctx.settings.last_match();
    const Rect card = ui.at(L::kLastMatchCard);
    ui.panel(card, "Last match");
    const Rect tr = ui.at(L::kVerdict);
    const int lh = ui.px(40.0f);
    const int top = tr.y0 + ui.px(24.0f);
    if (!last.valid()) {
        ui.text(Rect{card.x0 + ui.px(24.0f), top, card.x1 - ui.px(24.0f), top + lh}, "No matches yet", v2::kH3, v2::kTextHi);
        ui.text(Rect{card.x0 + ui.px(24.0f), top + lh, card.x1 - ui.px(24.0f), top + lh * 2},
                m.have_map ? "PLAY starts a 1v1 against the A.I. on " + m.map_name + "." : std::string("Add a maps folder in the skirmish setup to play."), v2::kBody,
                v2::kTextBody);
    } else {
        const bool won = last.outcome == "victory";
        ui.image(ui.at(L::kMapThumb), ctx.map_preview(ctx.map_by_title(last.map)), draw::Fit::Contain, "No preview", 2.0f);
        ui.text(Rect{tr.x0, top, tr.x1, top + lh}, std::string(won ? "VICTORY" : last.outcome == "draw" ? "DRAW" : "DEFEAT") + "  -  " + last.map, v2::kH2, won ? v2::kOk : v2::kTextMuted);
        std::string line = std::string(race_word(Race(last.race[0]))) + " vs " + race_word(Race(last.race[1])) + " A.I.";
        if (last.tier > 0) line += std::string(" (") + ShellSettings::difficulty_name(last.tier) + ")";
        line += " - " + clock_text(last.ticks, ctx.ticks_per_second());
        ui.text(Rect{tr.x0, top + lh, tr.x1, top + lh * 2}, line, v2::kBody, v2::kTextBody);
        ui.text(Rect{tr.x0, top + lh * 2, tr.x1, top + lh * 2 + ui.px(28.0f)}, stamp_text(last.time), v2::kSmall, v2::kTextMuted);
        std::error_code ec;
        if (!last.replay.empty() && std::filesystem::exists(omc::platform::u8path(last.replay), ec)) {
            Opts o;
            o.trigger = "WatchReplayButton";
            o.hotkey = 'W';
            o.hint = "Watch the recording of your last match.";
            if (ui.button("WatchReplayButton", ui.at(L::kWatchReplay), "Watch replay", ButtonKind::Normal, o) && !ctx.watch_replay(last.replay, "WatchReplayButton"))
                ctx.fx.toast("That recording could not be read.", true);
        }
    }
}

void record_card(Ui& ui, ShellCtx& ctx) {
    const Rect card = ui.at(L::kRecordCard);
    ui.panel(card, "Record");
    const int matches = ctx.settings.get_int(ShellSettings::kProfileMatchesKey, 0);
    const int wins = ctx.settings.get_int(ShellSettings::kProfileWinsKey, 0);
    const std::string cells[3][2] = {{std::to_string(matches), "MATCHES"},
                                     {std::to_string(wins), "WINS"},
                                     {matches > 0 ? std::to_string((wins * 100 + matches / 2) / matches) + " %" : std::string("-"), "WIN RATE"}};
    const int pad = ui.px(24.0f), cw = (card.w() - pad * 2) / 3;
    for (int i = 0; i < 3; ++i) {
        const int x = card.x0 + pad + cw * i;
        ui.text(Rect{x, card.y0 + ui.px(72.0f), x + cw, card.y0 + ui.px(128.0f)}, cells[i][0], v2::kStat, v2::kTextHi);
        ui.text(Rect{x, card.y0 + ui.px(140.0f), x + cw, card.y0 + ui.px(168.0f)}, cells[i][1], v2::kLabel, v2::kTextMuted);
    }
}

void game_data_card(Ui& ui, ShellCtx& ctx) {
    const std::vector<platform::MapEntry>& maps = ctx.maps();
    const Rect card = ui.at(L::kGameDataCard);
    ui.panel(card, "Game data");
    const ShellCtx::GameData gd = ctx.game_data();
    const int pad = ui.px(24.0f);
    ui.text(Rect{card.x0 + pad, card.y0 + ui.px(72.0f), card.x1 - pad, card.y0 + ui.px(104.0f)}, gd.version.empty() ? std::string("No game folder reported") : gd.version,
            v2::kBody, v2::kTextBody);
    const char* word = !gd.valid ? "NOT CHECKED" : (gd.verified ? "VERIFIED" : "UNVERIFIED BUILD");
    ui.text(Rect{card.x0 + pad, card.y0 + ui.px(112.0f), card.x1 - pad, card.y0 + ui.px(140.0f)}, word, v2::kLabel,
            !gd.valid ? v2::kTextMuted : (gd.verified ? v2::kOk : v2::kWarn));
    ui.text(Rect{card.x0 + pad, card.y0 + ui.px(148.0f), card.x1 - pad, card.y0 + ui.px(176.0f)},
            std::to_string(maps.size() > 0 ? maps.size() - 1 : 0) + " maps", v2::kSmall, v2::kTextMuted);
}

}

bool screen_home(Ui& ui, ShellCtx& ctx) {
    const bool panel = glue_menu_panel(ui, ctx);
    chrome(ui, ctx, "", kChromeHome | kChromePlate, panel ? "ENTER Play   ESC Menu" : "ENTER Play   ESC Quit");
    ui.fluid({FluidSpan{L::kPlay.x, L::kPlay.x + L::kPlay.w, 1.0f}});

    const HomeSetup m = home_setup(ctx);

    RetailGlue* rg = home_glue_old() ? nullptr : ctx.retail();
    const HomeGlue glue = rg ? home_glue_layout(ui, ctx, *rg) : HomeGlue{};
    const Rect tile = glue.tile;
    if (!tile.empty() && !home_news_old() && !glue.row[0].empty()) news_rows(ui, ctx, m, *rg, glue);
    else if (!tile.empty()) play_tile(ui, ctx, m, *rg, glue);
    else play_card(ui, ctx, m);

    if (panel) {
        if (!ctx.match_error().empty()) ui.banner(ui.at(L::kNoticeBanner), State::Err, "Refused", ctx.match_error());
        if (ui.escape_pending() && ui.state().modal.empty()) {
            ui.use_escape();
            open_menu_panel(ui);
        }
        toasts(ui, ctx);
        return true;
    }

    menu_rows(ui, ctx);
    last_match_card(ui, ctx, m);
    record_card(ui, ctx);
    game_data_card(ui, ctx);

    if (!ctx.match_error().empty()) ui.banner(ui.at(L::kNoticeBanner), State::Err, "Refused", ctx.match_error());

    if (ui.escape_pending() && ui.state().modal.empty()) {
        ui.use_escape();
        ui.open_modal("quit");
    }
    if (confirm(ui, "quit", std::string("Quit ") + identity::kName + "?", "The client closes. Settings are already saved.", "Stay", "Quit") == Confirm::Yes) ctx.quit();
    toasts(ui, ctx);
    return true;
}

}
