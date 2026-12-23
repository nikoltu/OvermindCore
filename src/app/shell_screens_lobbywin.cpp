#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <map>

#include "omc/app/shell_page.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;

namespace {

constexpr LobbyRace kRaces[4] = {LobbyRace::Terran, LobbyRace::Zerg, LobbyRace::Protoss, LobbyRace::Random};

int race_cell(int race) {
    for (int i = 0; i < 4; ++i)
        if (int(kRaces[i]) == race) return i;
    return 3;
}

ui::PaintImage flipped(RetailGlue* rg, const std::string& ref, bool flip_h, bool flip_v) {
    static std::map<std::string, std::vector<std::uint8_t>> cache;
    const ui::PaintImage im = rg->image(ref);
    if (!im.ok()) return ui::PaintImage{};
    const std::string key = ref + (flip_h ? "H" : "") + (flip_v ? "V" : "");
    auto it = cache.find(key);
    if (it == cache.end()) {
        std::vector<std::uint8_t> out(std::size_t(im.w) * im.h * 4);
        for (std::uint32_t y = 0; y < im.h; ++y)
            for (std::uint32_t x = 0; x < im.w; ++x) {
                const std::uint32_t sx = flip_h ? im.w - 1 - x : x, sy = flip_v ? im.h - 1 - y : y;
                for (int c = 0; c < 4; ++c) out[(std::size_t(y) * im.w + x) * 4 + std::size_t(c)] = (*im.rgba)[(std::size_t(sy) * im.w + sx) * 4 + std::size_t(c)];
            }
        it = cache.emplace(key, std::move(out)).first;
    }
    ui::PaintImage r;
    r.w = im.w;
    r.h = im.h;
    r.rgba = &it->second;
    return r;
}

void window_frame(Ui& ui, RetailGlue* rg, const Px& p) {
    ui.fill(Rect{0, 0, int(ui.view_w()), int(ui.view_h())}, theme::Rgb{0, 0, 0}, 150);
    std::vector<std::uint8_t>* out = ui.canvas();
    const Rect win = p.r(45.0f, 35.0f, 1493.0f, 747.0f);
    ui.publish_region("lobby/window", win);
    ui.fill(win.inset(p(8.0f)), theme::Rgb{2, 10, 24}, 238);
    if (out && rg) {
        const PageBox box = page_box(ui.view_w(), ui.view_h());
        const RetailGlue::Scene* s = rg->scene("ScreenBattleLobby/ScreenBattleLobby", box.w, box.h);
        RetailGlue::Scene moved;
        if (s && (box.x || box.y)) {
            moved = *s;
            for (ui::SolvedFrame& f : moved.frames) {
                f.rect.x += float(box.x) / s->scale();
                f.rect.y += float(box.y) / s->scale();
            }
            s = &moved;
        }
        if (s) {
            const int w = rg->find(*s, "ExtendedExperienceBG");
            if (w >= 0) {
                struct Piece {
                    const char* name;
                    const char* texture;
                    bool flip_h, flip_v;
                };
                static const Piece kPieces[] = {{"Corner_BottomLeft", "@UI/Glues_ExtendedXP_Scaleable_Background_Corner_Standard", false, true},
                                                {"Corner_BottomRight", "@UI/Glues_ExtendedXP_Scaleable_Background_Corner_Standard", true, true},
                                                {"Stretch_Bottom", "@UI/Glues_ExtendedXP_Scaleable_Background_Stretch_Horizontal", false, true},
                                                {"Stretch_Right", "@UI/Glues_ExtendedXP_Scaleable_Background_Stretch_Vertical", true, false}};
                const auto flipped_piece = [](const std::string& n) {
                    for (const Piece& pc : kPieces)
                        if (n == pc.name) return true;
                    return false;
                };
                rg->paint(*s, *out, ui.view_w(), ui.view_h(), nullptr,
                          [&flipped_piece](const ui::SolvedFrame& f) {
                              return f.type == "BlurFrame" || f.name == "BackgroundBlur" || f.name == "LowImage" || f.name == "ScanlineSet1" || f.name == "ScanlineSet2" ||
                                     f.name == "FullscreenBlackoutImage" || flipped_piece(f.name);
                          },
                          w);
                ui::PaintTarget t;
                t.rgba = out;
                t.w = ui.view_w();
                t.h = ui.view_h();
                const float k = s->scale();
                for (const Piece& pc : kPieces) {
                    const int i = rg->find(*s, pc.name);
                    if (i < 0) continue;
                    const ui::Rect r = rg->px_rect(*s, i);
                    const ui::PaintImage im = flipped(rg, pc.texture, pc.flip_h, pc.flip_v);
                    ui::blit_frame(t, int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h)), im, ui::SliceKind::Stretch,
                                   false, k, 255, 255, 255, 1.0f, false);
                }
                return;
            }
        }
    }
    ui.panel(win);
}

void section(Ui& ui, const Px& p, const Rect& r, const std::string& title) {
    ui.fill(r, theme::Rgb{2, 10, 24}, 200);
    ui.edge(r, theme::Rgb{14, 44, 84}, 1.0f);
    ui.text(Rect{r.x0 + p(10.0f), r.y0, r.x1, r.y0 + p(26.0f)}, title, v2::kLabel, v2::kTextHi);
}

}

bool lobby_window(Ui& ui, ShellCtx& ctx) {
    ctx.prepare_custom_lobby();
    RetailGlue* rg = ctx.retail();
    const Px p = window_px(ui);
    window_frame(ui, rg, p);

    const std::vector<platform::MapEntry>& maps = ctx.maps();
    const int selected = ctx.selected_map();
    const bool have_sel = selected >= 0 && selected < int(maps.size());
    const std::string map_name = !have_sel ? std::string() : (maps[std::size_t(selected)].path.empty() ? std::string("Test arena") : ctx.map_display_name(selected));
    ui.text(p.r(72.0f, 60.0f, 700.0f, 86.0f), map_name, v2::kH3, v2::kTextHi);
    ui.text(p.r(72.0f, 88.0f, 400.0f, 104.0f), "PRIVATE LOBBY", v2::kSmall, v2::kWarn);

    const int rows = ctx.lobby_rows();
    static const bool teams_old = std::getenv("OMC_LOBBY_TEAMS_OLD") != nullptr;
    if (!teams_old) {
        // A fresh lobby starts with two teams, as the melee default does; later changes in the Teams menu stay.
        int& seen = ui.state().num["custom/lobby_teams_for"];
        if (seen != selected + 2) {
            seen = selected + 2;
            lobby_set_teams_mode(ctx, 1);
        }
    }
    const int teams = lobby_teams_mode(ctx);
    int free_row = -1;
    for (int i = 0; i < rows; ++i) {
        int ctl = 2, race = 0, diff = 0, team = -1;
        ctx.lobby_row(i, ctl, race, diff, team);
        if (ctl == 2 || ctl == 3) {
            free_row = i;
            break;
        }
    }
    {
        Opts a;
        a.enabled = free_row >= 0;
        a.hint = "Seat a computer player in the first free start.";
        a.why_disabled = "Every start is taken.";
        if (ui.button("custom/add_ai", p.r(1187.0f, 77.0f, 1320.0f, 101.0f), "Add A.I.", ButtonKind::Normal, a) && free_row >= 0) {
            int ctl = 2, race = 0, diff = 0, team = -1;
            ctx.lobby_row(free_row, ctl, race, diff, team);
            if (teams && !teams_old) {
                int on[2] = {0, 0};
                for (int j = 0; j < rows; ++j) {
                    int c2 = 2, r2 = 0, d2 = 0, t2 = -1;
                    ctx.lobby_row(j, c2, r2, d2, t2);
                    if ((c2 == 0 || c2 == 1) && t2 >= 0) ++on[std::min(1, t2)];
                }
                team = on[0] <= on[1] ? 0 : 1;
            }
            ctx.set_lobby_row(free_row, 1, int(LobbyRace::Random), ctx.settings.ai_difficulty(), team);
        }
        Opts b;
        b.hint = "Invite a player. Needs the online service.";
        if (ui.button("custom/add_player", p.r(1331.0f, 77.0f, 1465.0f, 101.0f), "Add Player", ButtonKind::Normal, b)) ctx.fx.toast("Needs the online service.", true);
    }

    static const std::vector<std::string> kRace = {"Terran", "Zerg", "Protoss", "Random"};
    static const std::vector<std::string> kCtl = {"A.I.", "Open", "Closed"};
    static const int kCtlCode[3] = {1, 3, 2};
    std::vector<std::string> diffs;
    for (int t = 1; t <= 7; ++t) diffs.push_back(ShellSettings::difficulty_name(t));

    const int groups = teams ? 2 : 1;
    float y = 114.0f;
    const Rect clip = p.r(72.0f, 114.0f, 826.0f, 683.0f);
    for (int gi = 0; gi < groups; ++gi) {
        std::vector<int> members;
        for (int i = 0; i < rows; ++i) {
            int ctl = 2, race = 0, diff = 0, team = -1;
            ctx.lobby_row(i, ctl, race, diff, team);
            const bool seated = ctl == 0 || ctl == 1;
            const int g = teams ? (seated ? std::min(1, std::max(0, team)) : (i < (rows + 1) / 2 ? 0 : 1)) : 0;
            if (g == gi) members.push_back(i);
        }
        const float h = 36.0f + 49.7f * float(members.size());
        const Rect sec = p.r(72.0f, y, 826.0f, y + h);
        if (sec.y0 < clip.y1) section(ui, p, Rect{sec.x0, sec.y0, sec.x1, std::min(sec.y1, clip.y1)}, teams ? "Team " + std::to_string(gi + 1) : std::string("Players"));
        float ry = y + 36.0f;
        for (int i : members) {
            int ctl = 2, race = 0, diff = 0, team = -1;
            ctx.lobby_row(i, ctl, race, diff, team);
            const Rect row = p.r(82.0f, ry, 815.0f, ry + 41.0f);
            ry += 49.7f;
            if (row.y1 > clip.y1) continue;
            const std::string id = "custom/slot" + std::to_string(i);
            const bool seated = ctl == 0 || ctl == 1;
            ui.fill(row, theme::Rgb{3, 14, 30}, 220);
            ui.edge(row, theme::Rgb{12, 36, 66}, 1.0f);
            bool changed = false;
            int c = ctl == 1 ? 0 : (ctl == 3 ? 1 : 2);
            int r = race_cell(race), d = std::max(1, diff) - 1;
            if (ctl == 0) {
                ui.portrait(Rect{row.x0 + p(2.0f), row.y0 + p(1.0f), row.x0 + p(41.0f), row.y1 - p(1.0f)}, ctx.player_portrait());
                ui.text(Rect{row.x0 + p(53.0f), row.y0, row.x0 + p(400.0f), row.y1}, ctx.player_name() + " (Host)", v2::kSmall, v2::kTextHi);
            } else if (ctl == 1) {
                ui.text(Rect{row.x0 + p(53.0f), row.y0, row.x0 + p(400.0f), row.y1}, "A.I.", v2::kSmall, v2::kTextHi);
            } else {
                ui.text(row, ctl == 3 ? "EMPTY" : "CLOSED", v2::kLabel, v2::kTextFaint, Align::Centre);
            }
            if (seated) {
                Opts orc;
                orc.hint = "This player's race. Random is drawn at the start of the match.";
                changed = ui.dropdown(id + "/race", p.r(542.0f, ry - 49.7f + 7.0f, 628.0f, ry - 49.7f + 34.0f), kRace, r, orc) || changed;
                theme::Rgb tc{};
                if (ctx.team_color(i, tc)) ui.fill(p.r(646.0f, ry - 49.7f + 15.0f, 700.0f, ry - 49.7f + 26.0f), tc);
                if (ctl == 1) {
                    Opts od;
                    od.hint = "This A.I.'s tier.";
                    changed = ui.dropdown(id + "/difficulty", p.r(632.0f, ry - 49.7f + 7.0f, 718.0f, ry - 49.7f + 34.0f), diffs, d, od) || changed;
                }
                Opts oh;
                oh.enabled = false;
                oh.why_disabled = "Handicaps are not part of this client yet.";
                int hv = 0;
                if (ctl == 0) ui.dropdown(id + "/handicap", p.r(722.0f, ry - 49.7f + 7.0f, 808.0f, ry - 49.7f + 34.0f), {"100%"}, hv, oh);
            }
            if (ctl != 0) {
                Opts oc;
                oc.hint = "A.I.: a computer player. Open: stays empty in an offline game. Closed: nobody plays this start.";
                const bool ai = ctl == 1;
                const Rect cr = ai ? p.r(722.0f, ry - 49.7f + 7.0f, 808.0f, ry - 49.7f + 34.0f) : p.r(542.0f, ry - 49.7f + 7.0f, 808.0f, ry - 49.7f + 34.0f);
                if (ui.dropdown(id + "/controller", cr, kCtl, c, oc)) {
                    int race_keep = int(kRaces[std::max(0, std::min(3, r))]);
                    ctx.set_lobby_row(i, kCtlCode[std::max(0, std::min(2, c))], race_keep, kCtlCode[std::max(0, std::min(2, c))] == 1 ? std::max(1, ctx.settings.ai_difficulty()) : 0, team);
                    changed = false;
                }
            }
            if (changed) ctx.set_lobby_row(i, ctl, int(kRaces[std::max(0, std::min(3, r))]), ctl == 1 ? d + 1 : 0, team);
        }
        y += h + 11.0f;
    }

    const Rect settings = p.r(848.0f, 114.0f, 1465.0f, 455.0f);
    section(ui, p, settings, "Settings");
    struct Row {
        const char* label;
        const char* id;
    };
    static const Row kRows[7] = {{"Category", "category"}, {"Mode", "mode"},  {"Teams", "teams"},          {"Game Duration", "duration"},
                                 {"Game Speed", "speed"}, {"Locked Alliances", "locked"}, {"Game Privacy", "privacy"}};
    const int seated_n = lobby_seated(ctx);
    for (int i = 0; i < 7; ++i) {
        const float cy = 168.0f + 41.8f * float(i);
        ui.text(p.r(865.0f, cy - 10.0f, 985.0f, cy + 10.0f), kRows[i].label, v2::kSmall, v2::kTextHi);
        const Rect dr = p.r(991.0f, cy - 13.0f, 1119.0f, cy + 13.0f);
        const std::string did = std::string("custom/") + kRows[i].id;
        int v = 0;
        Opts off;
        off.hint = "Fixed for this kind of lobby.";
        if (i == 0) ui.dropdown(did, dr, {"Melee"}, v, off);
        else if (i == 1) {
            std::string label = "1V1";
            if (teams) {
                int a = 0, b = 0;
                for (int j = 0; j < rows; ++j) {
                    int ctl = 2, race = 0, diff = 0, team = -1;
                    ctx.lobby_row(j, ctl, race, diff, team);
                    if (ctl == 0 || ctl == 1) (team == 1 ? b : a)++;
                }
                label = std::to_string(a) + "V" + std::to_string(b);
            } else if (seated_n > 2) {
                label = "FFA";
            }
            ui.dropdown(did, dr, {label}, v, off);
        } else if (i == 2) {
            int mode = teams;
            Opts o;
            o.enabled = seated_n >= 2;
            o.hint = "Free for all: everyone alone. Two teams: the seated players split into two allied halves.";
            o.why_disabled = "Seat two players or more.";
            if (ui.dropdown(did, dr, {"Free for all", "Two teams"}, mode, o)) lobby_set_teams_mode(ctx, mode);
        } else if (i == 3) ui.dropdown(did, dr, {"Infinite"}, v, off);
        else if (i == 4) {
            int sp = int(ctx.settings.game_speed());
            Opts o;
            o.hint = "How fast the match runs. Ladder melee runs at Faster.";
            if (ui.dropdown(did, dr, {"Slower", "Slow", "Normal", "Fast", "Faster"}, sp, o) && !ctx.settings.set(ShellSettings::kGameSpeedKey, std::to_string(sp)))
                ctx.fx.toast("Setting could not be saved", true);
        } else if (i == 5) ui.dropdown(did, dr, {"Yes"}, v, off);
        else ui.dropdown(did, dr, {"Normal"}, v, off);
    }
    const Rect pv = p.r(1176.0f, 155.0f, 1444.0f, 355.0f);
    ui.fill(pv, theme::Rgb{0, 3, 8});
    ui.edge(pv, theme::Rgb{16, 40, 70}, 1.0f);
    if (have_sel) ui.image(pv.inset(p(2.0f)), ctx.map_preview(selected), draw::Fit::Contain, "", 2.0f);
    ui.text(p.r(1176.0f, 364.0f, 1450.0f, 388.0f), map_name, v2::kH3, v2::kTextHi);

    const std::string& refusal = ctx.match_error();
    if (!refusal.empty()) {
        ui.banner(p.r(848.0f, 640.0f, 1465.0f, 676.0f), State::Err, "Refused", refusal);
        ui.publish_region("custom/banner", p.r(848.0f, 640.0f, 1465.0f, 676.0f), refusal);
    }

    const bool can = have_sel && seated_n >= 2;
    Opts so;
    so.trigger = "CustomStartButton";
    so.enabled = can;
    so.hint = "Load the match. Open rows stay empty offline.";
    so.why_disabled = !have_sel ? "Pick a map first." : "Seat two players or more (You or A.I.).";
    if (ui.button("custom/start", p.r(77.0f, 682.0f, 273.0f, 720.0f), "START GAME", ButtonKind::Primary, so) && can && !ctx.start_selected_match("CustomStartButton"))
        ctx.fx.toast("The match could not be started.", true);
    Opts pub;
    pub.enabled = false;
    pub.why_disabled = "Needs the online service.";
    ui.button("custom/make_public", p.r(289.0f, 682.0f, 485.0f, 720.0f), "MAKE PUBLIC", ButtonKind::Normal, pub);
    Opts q;
    q.hint = "Close the lobby.";
    if (ui.button("custom/quit_lobby", p.r(501.0f, 682.0f, 697.0f, 720.0f), "QUIT", ButtonKind::Normal, q)) ctx.set_custom_lobby_open(false);
    return true;
}

bool screen_map_info(Ui& ui, ShellCtx& ctx) {
    chrome(ui, ctx, "MAP INFO", menu_chrome_flags(true), "");
    RetailGlue* rg = ctx.retail();
    const Px p = window_px(ui);
    const std::vector<platform::MapEntry>& maps = ctx.maps();
    const int sel = ctx.selected_map();
    const bool have = sel >= 0 && sel < int(maps.size());
    const Rect win = p.r(300.0f, 160.0f, 1238.0f, 700.0f);
    ui.panel(win);
    page_title(ui, rg, "MAP INFO", have ? maps[std::size_t(sel)].name : std::string());
    if (have) {
        const platform::MapEntry& e = maps[std::size_t(sel)];
        ui.image(p.r(330.0f, 200.0f, 730.0f, 500.0f), ctx.map_preview(sel), draw::Fit::Contain, "No preview in this map", 2.0f);
        ui.text(p.r(760.0f, 210.0f, 1210.0f, 240.0f), ctx.map_display_name(sel), v2::kH3, v2::kTextHi);
        const std::string author = ctx.map_doc_info(sel, "Author");
        if (!author.empty()) ui.text(p.r(760.0f, 296.0f, 1210.0f, 316.0f), author, v2::kSmall, v2::kTextBody);
        text_block(ui, p.r(760.0f, 330.0f, 1210.0f, 560.0f), ctx.map_doc_info(sel, "DescLong"), v2::kSmall, v2::kTextMuted, p(14.0f));
        ui.text(p.r(760.0f, 246.0f, 1210.0f, 268.0f), std::to_string(ctx.map_start_count(sel)) + " players | Melee", v2::kSmall, v2::kTextBody);
        ui.text(p.r(760.0f, 272.0f, 1210.0f, 294.0f), e.path.empty() ? std::string("Built-in arena") : (e.casc ? std::string("Installed map") : std::string("Local map")), v2::kSmall, v2::kTextMuted);
    }
    Opts c;
    c.trigger = "CloseButton";
    c.hint = "Back to the map list.";
    if (ui.button("mapinfo/close", p.r(1010.0f, 640.0f, 1210.0f, 682.0f), "CLOSE", ButtonKind::Normal, c)) ctx.router.follow("CloseButton");
    toasts(ui, ctx);
    return true;
}

}
