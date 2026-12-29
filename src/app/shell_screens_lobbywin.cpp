#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <map>

#include "omc/app/shell_countdown.hpp"
#include "omc/app/shell_page.hpp"
#include "omc/app/shell_scene_lease.hpp"
#include "omc/app/melee.hpp"
#include "omc/app/ui_repaint.hpp"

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
        SceneLease lease;
        RetailGlue::Scene& moved = lease.scene();
        if (s && (box.x || box.y)) {
            lease.take(s);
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

bool lobby_text_old() {
    static const bool old = std::getenv("OMC_LOBBY_TEXT_OLD") != nullptr;
    return old;
}

std::string title_of(const std::string& name) {
    const std::size_t open = name.rfind(" (");
    if (lobby_text_old() || open == std::string::npos || name.back() != ')') return name;
    const std::string size = name.substr(open + 2, name.size() - open - 3);
    const std::size_t x = size.find('x');
    if (x == std::string::npos || x == 0 || x + 1 >= size.size()) return name;
    for (std::size_t i = 0; i < size.size(); ++i)
        if (i != x && (size[i] < '0' || size[i] > '9')) return name;
    return name.substr(0, open);
}

void styled(Ui& ui, RetailGlue* rg, const Rect& r, const std::string& text, const char* style, theme::Type role) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (lobby_text_old() || !rg || !rg->ready()) {
        ui.text(r, text, role, v2::kTextHi);
        return;
    }
    if (out)
        rg->draw_label(*out, ui.view_w(), ui.view_h(), r.x0, r.y0, r.x1, r.y1, text, style, float(ui.view_h()) / RetailGlue::kRefH * ui.zoom(), ui::FrameLook{}, 1.0f);
}

struct Seat {
    int row = 0, ctl = 2, race = 0, diff = 0, team = -1;
    bool seated() const { return ctl == 0 || ctl == 1; }
};

struct Seats {
    ShellCtx& ctx;
    bool versus = false, pair = false;
    std::vector<Seat> rows() const {
        std::vector<Seat> out;
        if (pair) {
            out.push_back(Seat{0, 0, int(ctx.settings.profile_race()), 0, 0});
            out.push_back(Seat{1, 1, int(ctx.settings.opponent_race()), ctx.settings.ai_difficulty(), 1});
            return out;
        }
        for (int i = 0; i < ctx.lobby_rows(); ++i) {
            Seat s;
            s.row = i;
            ctx.lobby_row(i, s.ctl, s.race, s.diff, s.team);
            out.push_back(s);
        }
        return out;
    }
    void write(const Seat& s) const {
        if (!pair) {
            ctx.set_lobby_row(s.row, s.ctl, s.race, s.diff, s.team);
            return;
        }
        bool ok = true;
        if (s.row == 0) ok = ctx.settings.set_profile_race(LobbyRace(s.race));
        else
            ok = ctx.settings.set_opponent_race(LobbyRace(s.race)) && ctx.settings.set(ShellSettings::kAiDifficultyKey, std::to_string(std::max(1, s.diff)));
        if (!ok) ctx.fx.toast("Setting could not be saved", true);
    }
};

std::vector<theme::Rgb> palette(ShellCtx& ctx) {
    std::vector<theme::Rgb> out;
    theme::Rgb c{};
    for (int i = 0; i < 16 && ctx.team_color(i, c); ++i) out.push_back(c);
    return out;
}

std::vector<int> row_colours(ShellCtx& ctx, const std::vector<Seat>& rows, int count) {
    std::vector<int> picked, at;
    for (const Seat& s : rows)
        if (s.seated()) {
            picked.push_back(ctx.seat_colour(s.row));
            at.push_back(s.row);
        }
    const std::vector<int> got = seat_colours(picked, count);
    std::vector<int> out(16, -1);
    for (std::size_t i = 0; i < got.size(); ++i)
        if (at[i] >= 0 && at[i] < 16) out[std::size_t(at[i])] = got[i];
    return out;
}

void choose_colour(ShellCtx& ctx, const std::vector<Seat>& rows, const std::vector<int>& now, int row, int want) {
    for (const Seat& s : rows)
        if (s.seated() && s.row < 16) ctx.set_seat_colour(s.row, s.row == row ? want : (now[std::size_t(s.row)] == want ? now[std::size_t(row)] : now[std::size_t(s.row)]));
}

constexpr float kStartMs = 3000.0f;

float starting_left(Ui& ui) {
    UiState& st = ui.state();
    int& since = st.num["lobby/starting"];
    int& seen = st.num["lobby/seen"];
    const int now = int(ui.fx().clock_ms) + 1;
    if (since && now - seen > 1000) since = 0;
    seen = now;
    if (!since) return 0.0f;
    ui_repaint().timed = true;
    return std::max(0.001f, kStartMs - float(now - since));
}

void map_section(Ui& ui, ShellCtx& ctx, const Px& p) {
    section(ui, p, p.r(848.0f, 465.0f, 1465.0f, 720.0f), "Map");
    MapPickerBox box;
    box.search = p.r(858.0f, 494.0f, 1248.0f, 520.0f);
    box.folder = p.r(1254.0f, 494.0f, 1356.0f, 520.0f);
    box.count = p.r(1362.0f, 498.0f, 1455.0f, 518.0f);
    box.viewport = p.r(858.0f, 527.0f, 1444.0f, 713.0f);
    box.scrollbar = p.r(1447.0f, 527.0f, 1455.0f, 713.0f);
    box.row_h = ui.touch_row(p(24.0f));
    box.pitch = box.row_h + p(2.0f);
    box.thumb = std::min(p(22.0f), box.row_h - p(2.0f));
    const int gap = box.pitch - box.row_h, shown = std::max(1, (box.viewport.h() + gap) / box.pitch);
    box.viewport.y1 = box.viewport.y0 + shown * box.pitch - gap;
    box.scrollbar.y1 = box.viewport.y1;
    ui.publish_region("lobby/list", box.viewport);
    if (map_picker(ui, ctx, "setup", box) && !ctx.start_selected_match("StartButton -> countdown")) ctx.fx.toast("The match could not be started.", true);
}

struct LobbyWindow {
    Ui& ui;
    ShellCtx& ctx;
    const bool versus;
    RetailGlue* rg;
    const Px& p;
    const int selected;
    const bool have_sel;
    const std::string& map_name;
    const float left = starting_left(ui);
    const bool frozen = left > 0.0f;
    const std::string pre = versus ? "setup/" : "custom/";
    const Seats seats{ctx, versus, versus && (ctx.lobby_format() == 0 || ctx.lobby_rows() == 0)};
    const std::vector<Seat> rows = seats.rows();
    const std::vector<theme::Rgb> colours = palette(ctx);
    const std::vector<int> colour_of = row_colours(ctx, rows, int(colours.size()));
    bool teams = false;
    int seated_n = 0;
    std::vector<std::string> diffs{}, numbers{};
    const int halves = (int(rows.size()) + 1) / 2;
    std::vector<int> groups{};
    float unit = 1.0f, control = 0.0f, row_h = 0.0f, pitch = 0.0f;

    void count_seats() {
        for (const Seat& s : rows) {
            seated_n += s.seated();
            teams = teams || (s.seated() && s.team >= 0);
        }
    }

    void add_buttons(bool teams_old) const {
        int free_row = -1;
        for (const Seat& s : rows)
            if (!s.seated()) {
                free_row = s.row;
                break;
            }
        Opts a;
        a.enabled = free_row >= 0 && !frozen;
        a.hint = "Seat a computer player in the first free start.";
        a.why_disabled = "Every start is taken.";
        const ButtonKind small = lobby_text_old() ? ButtonKind::Normal : ButtonKind::Ghost;
        const float over = lobby_text_old() ? 0.0f : 4.0f;
        if (ui.button(pre + "add_ai", p.r(1187.0f, 76.0f - over, 1320.0f, 102.0f + over), "Add A.I.", small, a) && free_row >= 0) {
            Seat s = rows[std::size_t(free_row)];
            if (teams && !teams_old) {
                int on[2] = {0, 0};
                for (const Seat& o : rows)
                    if (o.seated() && o.team >= 0) ++on[std::min(1, o.team)];
                s.team = on[0] <= on[1] ? 0 : 1;
            }
            s.ctl = 1;
            s.race = int(LobbyRace::Random);
            s.diff = ctx.settings.ai_difficulty();
            seats.write(s);
        }
        Opts b;
        b.enabled = !frozen;
        b.hint = "Invite a player. Needs the online service.";
        if (ui.button(pre + "add_player", p.r(1331.0f, 76.0f - over, 1465.0f, 102.0f + over), "Add Player", small, b)) ctx.fx.toast("Needs the online service.", true);
    }

    int group_of(const Seat& s) const {
        if (!teams) return 0;
        if (!s.seated()) return s.row < halves ? 0 : 1;
        return s.team >= 0 ? std::min(3, s.team) : 4;
    }

    void lay_out_rows() {
        for (int t = 1; t <= 7; ++t) diffs.push_back(ShellSettings::difficulty_name(t));
        for (std::size_t c = 0; c < colours.size(); ++c) numbers.push_back(std::to_string(c + 1));
        for (int g = 0; g < 5; ++g)
            for (const Seat& s : rows)
                if (group_of(s) == g) {
                    groups.push_back(g);
                    break;
                }
        unit = p(1000.0f) / 1000.0f;
        control = std::max(27.0f, float(ui.touch_row(p(27.0f))) / unit);
        row_h = std::max(41.0f, control + 8.0f);
        const float avail = 683.0f - 114.0f - (versus ? 44.0f : 0.0f);
        const float need = float(groups.size()) * 47.0f + float(rows.size()) * (row_h + 8.7f);
        if (need > avail && !rows.empty()) {
            row_h = std::max(29.0f, (avail - float(groups.size()) * 47.0f) / float(rows.size()) - 8.7f);
            control = std::min(control, row_h - 4.0f);
        }
        pitch = row_h + 8.7f;
    }

    void player_groups() const {
        float y = 114.0f;
        for (int g : groups) {
            int members = 0;
            for (const Seat& s : rows) members += group_of(s) == g;
            const float h = 36.0f + pitch * float(members);
            section(ui, p, p.r(72.0f, y, 826.0f, y + h), !teams ? std::string("Players") : (g == 4 ? std::string("No Team") : "Team " + std::to_string(g + 1)));
            float ry = y + 36.0f;
            for (const Seat& seat : rows) {
                if (group_of(seat) != g) continue;
                seat_row(seat, ry);
            }
            y += h + 11.0f;
        }
    }

    void seat_row(const Seat& seat, float& ry) const {
        static const std::vector<std::string> kRace = {"Terran", "Zerg", "Protoss", "Random"};
        Seat s = seat;
        const Rect row = p.r(82.0f, ry, 815.0f, ry + row_h);
        const float top = ry + (row_h - control) * 0.5f;
        ry += pitch;
        const auto cell = [&](float x0, float x1) { return p.r(x0, top, x1, top + control); };
        const std::string id = pre + "slot" + std::to_string(s.row);
        const std::string race_id = seats.pair ? (s.row == 0 ? "setup/race" : "setup/ai_race") : id + "/race";
        const bool seated = s.seated(), ai = s.ctl == 1, team_row = versus && !seats.pair;
        ui.fill(row, theme::Rgb{3, 14, 30}, 220);
        ui.edge(row, theme::Rgb{12, 36, 66}, 1.0f);
        const float face = std::min(39.0f, row_h - 2.0f);
        const Rect portrait = p.r(84.0f, ry - pitch + 1.0f, 84.0f + face, ry - pitch + 1.0f + face);
        const float name_end = team_row ? (s.ctl == 0 ? 355.0f : 178.0f) : 350.0f;
        if (s.ctl == 0) {
            ui.portrait(portrait, ctx.player_portrait());
            if (seats.pair) ui.publish_region("setup/you_portrait", portrait);
            ui.text(Rect{p.r(135.0f, 0.0f, 0.0f, 0.0f).x0, row.y0, p.r(name_end, 0.0f, 0.0f, 0.0f).x0, row.y1}, ctx.player_name() + " (Host)", v2::kSmall,
                    v2::kTextHi);
        } else if (ai) {
            ui.image(portrait, ctx.ai_avatar(), draw::Fit::Contain, "", 4.0f);
            ui.text(Rect{p.r(135.0f, 0.0f, 0.0f, 0.0f).x0, row.y0, p.r(name_end, 0.0f, 0.0f, 0.0f).x0, row.y1}, "A.I.", v2::kSmall, v2::kTextHi);
        } else {
            ui.text(row, s.ctl == 3 ? "EMPTY" : "CLOSED", v2::kLabel, v2::kTextFaint, Align::Centre);
        }
        bool changed = false;
        int r = race_cell(s.race), d = std::max(1, s.diff) - 1;
        if (seated) {
            Opts orc;
            orc.enabled = !frozen;
            orc.hint = "This player's race. Random is drawn at the start of the match.";
            changed = ui.dropdown(race_id, ai ? cell(361.0f, 447.0f) : cell(541.0f, 627.0f), kRace, r, orc) || changed;
            if (!colours.empty()) {
                int c = std::max(0, colour_of[std::size_t(s.row & 15)]);
                Opts oc;
                oc.enabled = !frozen;
                oc.hint = "This player's colour.";
                oc.swatches = &colours;
                if (ui.dropdown(id + "/colour", cell(631.0f, 717.0f), numbers, c, oc)) choose_colour(ctx, rows, colour_of, s.row, c);
            }
            Opts oh;
            oh.enabled = false;
            oh.why_disabled = "Handicaps are not part of this client yet.";
            int hv = 0;
            ui.dropdown(id + "/handicap", cell(721.0f, 807.0f), {"100%"}, hv, oh);
        }
        if (ai) {
            Opts od;
            od.enabled = !frozen;
            od.hint = "This A.I.'s tier.";
            changed = ui.dropdown(seats.pair ? "setup/difficulty" : id + "/difficulty", cell(451.0f, 537.0f), diffs, d, od) || changed;
            Opts ob;
            ob.enabled = false;
            ob.why_disabled = "Build choices are not part of this client yet.";
            int bv = 0;
            ui.dropdown(id + "/build", cell(541.0f, 627.0f), {"Any Build"}, bv, ob);
        }
        if (changed) {
            s.race = int(kRaces[std::max(0, std::min(3, r))]);
            s.diff = ai ? d + 1 : 0;
            seats.write(s);
        }
        seat_control(s, r, id, top, team_row);
    }

    void seat_control(Seat& s, int r, const std::string& id, float top, bool team_row) const {
        static const std::vector<std::string> kCtl = {"A.I.", "Open", "Closed"};
        static const std::vector<std::string> kVersusCtl = {"Human", "A.I.", "Closed"};
        static const std::vector<std::string> kTeam = {"-", "Team 1", "Team 2", "Team 3", "Team 4"};
        static const int kCtlCode[3] = {1, 3, 2};
        const auto cell = [&](float x0, float x1) { return p.r(x0, top, x1, top + control); };
        const bool seated = s.seated(), ai = s.ctl == 1;
        if (team_row) {
            if (seated) {
                int t = s.team + 1;
                Opts ot;
                ot.enabled = !frozen;
                ot.hint = "Players on one team are allies: shared vision, and they win together. '-' plays alone.";
                if (ui.dropdown(id + "/team", ai ? cell(272.0f, 357.0f) : cell(451.0f, 537.0f), kTeam, t, ot)) {
                    s.team = t - 1;
                    seats.write(s);
                }
            }
            int c = std::max(0, std::min(2, s.ctl));
            Opts oc;
            oc.enabled = !frozen;
            oc.hint = "Human: you. A.I.: the computer. Closed: nobody plays this start.";
            const Rect cr = ai ? cell(181.0f, 267.0f) : (s.ctl == 0 ? cell(361.0f, 447.0f) : cell(541.0f, 807.0f));
            if (ui.dropdown(id + "/controller", cr, kVersusCtl, c, oc)) {
                s.ctl = c;
                s.diff = c == 1 ? std::max(1, ctx.settings.ai_difficulty()) : 0;
                seats.write(s);
            }
        } else if (!versus && s.ctl != 0) {
            Opts oc;
            oc.enabled = !frozen;
            oc.hint = "A.I.: a computer player. Open: stays empty in an offline game. Closed: nobody plays this start.";
            int c = ai ? 0 : (s.ctl == 3 ? 1 : 2);
            if (ui.dropdown(id + "/controller", ai ? cell(271.0f, 357.0f) : cell(541.0f, 807.0f), kCtl, c, oc)) {
                s.ctl = kCtlCode[std::max(0, std::min(2, c))];
                s.race = int(kRaces[std::max(0, std::min(3, r))]);
                s.diff = s.ctl == 1 ? std::max(1, ctx.settings.ai_difficulty()) : 0;
                seats.write(s);
            }
        }
    }

    void settings_section() const {
        section(ui, p, p.r(848.0f, 114.0f, 1465.0f, 455.0f), "Settings");
        std::vector<std::pair<const char*, const char*>> lines = {{"Category", "category"}, {"Mode", "mode"}};
        if (!versus) lines.push_back({"Teams", "teams"});
        lines.insert(lines.end(), {{"Game Duration", "duration"}, {"Game Speed", "speed"}, {"Locked Alliances", "locked"}, {"Game Privacy", "privacy"}});
        const float line_h = std::min(40.0f, std::max(26.0f, float(ui.touch_row(p(26.0f))) / unit));
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const float cy = 168.0f + 41.8f * float(i);
            styled(ui, rg, p.r(865.0f, cy - 10.0f, 985.0f, cy + 10.0f), lines[i].first, "Lobby_MapOptionsAttributeTitle", v2::kSmall);
            const Rect dr = p.r(991.0f, cy - line_h * 0.5f, 1119.0f, cy + line_h * 0.5f);
            const std::string key = lines[i].second, did = key == "mode" && versus ? std::string("setup/format") : pre + key;
            int v = 0;
            Opts off;
            off.enabled = !frozen;
            off.hint = "Fixed for this kind of lobby.";
            if (key == "category") ui.dropdown(did, dr, {"Melee"}, v, off);
            else if (key == "mode" && versus) {
                int fmt = ctx.lobby_format();
                Opts o;
                o.enabled = !frozen;
                o.hint = "1v1, a team game or a free-for-all. A format needs as many start locations as it has players.";
                if (ui.dropdown(did, dr, {"1v1", "2v2", "3v3", "4v4", "FFA"}, fmt, o) && !ctx.set_lobby_format(fmt))
                    ctx.fx.toast(std::string(fmt == 4 ? "FFA" : std::to_string(fmt + 1) + "v" + std::to_string(fmt + 1)) + " needs " +
                                     std::to_string(fmt == 4 ? 3 : 2 * (fmt + 1)) + " start locations - this map has " + std::to_string(ctx.map_start_count(selected)),
                                 true);
            } else if (key == "mode") {
                std::string label = "1V1";
                if (teams) {
                    int a = 0, b = 0;
                    for (const Seat& s : rows)
                        if (s.seated()) (s.team == 1 ? b : a)++;
                    label = std::to_string(a) + "V" + std::to_string(b);
                } else if (seated_n > 2) {
                    label = "FFA";
                }
                ui.dropdown(did, dr, {label}, v, off);
            } else if (key == "teams") {
                int mode = teams ? 1 : 0;
                Opts o;
                o.enabled = seated_n >= 2 && !frozen;
                o.hint = "Free for all: everyone alone. Two teams: the seated players split into two allied halves.";
                o.why_disabled = "Seat two players or more.";
                if (ui.dropdown(did, dr, {"Free for all", "Two teams"}, mode, o)) lobby_set_teams_mode(ctx, mode);
            } else if (key == "duration") ui.dropdown(did, dr, {"Infinite"}, v, off);
            else if (key == "speed") {
                int sp = int(ctx.settings.game_speed());
                Opts o;
                o.enabled = !frozen;
                o.hint = "How fast the match runs. Ladder melee runs at Faster.";
                if (ui.dropdown(did, dr, {"Slower", "Slow", "Normal", "Fast", "Faster"}, sp, o) && !ctx.settings.set(ShellSettings::kGameSpeedKey, std::to_string(sp)))
                    ctx.fx.toast("Setting could not be saved", true);
            } else if (key == "locked") ui.dropdown(did, dr, {"Yes"}, v, off);
            else ui.dropdown(did, dr, {"Normal"}, v, off);
        }
    }

    void map_side() const {
        const Rect pv = p.r(1176.0f, 155.0f, 1444.0f, 355.0f);
        ui.fill(pv, theme::Rgb{0, 3, 8});
        ui.edge(pv, theme::Rgb{16, 40, 70}, 1.0f);
        if (have_sel) ui.image(pv.inset(p(2.0f)), ctx.map_preview(selected), draw::Fit::Contain, "No preview in this map", 8.0f);
        styled(ui, rg, p.r(1176.0f, 364.0f, 1450.0f, 388.0f), title_of(map_name), "Lobby_MapInfoPreview_Title", v2::kH3);
        if (versus) ui.publish_region("lobby/maps", p.r(848.0f, 465.0f, 1465.0f, 683.0f));
        if (versus && !frozen) map_section(ui, ctx, p);
        else if (versus) section(ui, p, p.r(848.0f, 465.0f, 1465.0f, 720.0f), "Map");
    }

    void refusal_banner() const {
        const std::string& refusal = ctx.match_error();
        if (!refusal.empty()) {
            const Rect br = versus ? p.r(72.0f, 640.0f, 826.0f, 674.0f) : p.r(848.0f, 640.0f, 1465.0f, 676.0f);
            ui.banner(br, State::Err, "Refused", refusal);
            ui.publish_region(pre + "banner", br, refusal);
        }
    }

    void start_and_quit() const {
        const bool can = have_sel && (seats.pair || seated_n >= 2);
        const char* via = versus ? "StartButton -> countdown" : "CustomStartButton";
        Opts so;
        so.trigger = versus ? "" : "CustomStartButton";
        so.enabled = can && !frozen;
        so.hint = "Load the match. Open rows stay empty offline.";
        so.why_disabled = !have_sel ? "Pick a map first." : "Seat two players or more (You or A.I.).";
        const float tall = lobby_text_old() ? 0.0f : 6.0f;
        bool go = ui.button(versus ? "START GAME" : "custom/start", p.r(77.0f, 682.0f - tall, 273.0f, 720.0f + tall), frozen ? "GAME STARTING" : "START GAME", ButtonKind::Primary, so) &&
                  can;
        if (go && ctx.start_countdown()) {
            ui.state().num["lobby/starting"] = int(ui.fx().clock_ms) + 1;
            go = false;
        }
        if (frozen && ui.input() && left <= 1.0f) {
            ui.state().num["lobby/starting"] = 0;
            go = can;
        }
        if (go && !ctx.start_selected_match(via)) ctx.fx.toast("The match could not be started.", true);
        Opts pub;
        pub.enabled = false;
        pub.why_disabled = "Needs the online service.";
        ui.button(pre + "make_public", p.r(289.0f, 682.0f - tall, 485.0f, 720.0f + tall), "MAKE PUBLIC", ButtonKind::Normal, pub);
        Opts q;
        q.enabled = !frozen;
        q.hint = "Close the lobby.";
        if (ui.button(pre + "quit_lobby", p.r(501.0f, 682.0f - tall, 697.0f, 720.0f + tall), "QUIT", ButtonKind::Normal, q)) {
            if (versus) ctx.router.follow("Back / leave lobby");
            else ctx.set_custom_lobby_open(false);
        }
    }

    void countdown() const {
        if (std::vector<std::uint8_t>* out = ui.canvas()) paint_countdown(rg, *out, ui.view_w(), ui.view_h(), p.ox + p(111.0f), p.oy + p(828.0f), p(52.0f), countdown_digit(left));
        ui.text(p.r(148.0f, 816.0f, 420.0f, 840.0f), keyed(rg, "@UI/LobbyCountdownPanel/GameStarting", "GAME STARTING"), v2::kLabel, v2::kTextHi);
    }
};

}

bool lobby_window(Ui& ui, ShellCtx& ctx, bool versus) {
    if (!versus) ctx.prepare_custom_lobby();
    RetailGlue* rg = ctx.retail();
    const Px p = window_px(ui);
    window_frame(ui, rg, p);

    const std::vector<platform::MapEntry>& maps = ctx.maps();
    const int selected = ctx.selected_map();
    const bool have_sel = selected >= 0 && selected < int(maps.size());
    const std::string map_name = !have_sel ? std::string() : (maps[std::size_t(selected)].path.empty() ? std::string("Test arena") : ctx.map_display_name(selected));
    styled(ui, rg, p.r(72.0f, 60.0f, 700.0f, 86.0f), title_of(map_name), "Lobby_MapInfoPreview_Title", v2::kH3);
    ui.text(p.r(72.0f, 88.0f, 400.0f, 104.0f), "PRIVATE LOBBY", v2::kSmall, v2::kWarn);

    static const bool teams_old = std::getenv("OMC_LOBBY_TEAMS_OLD") != nullptr;
    if (!versus && !teams_old) {
        int& seen = ui.state().num["custom/lobby_teams_for"];
        if (seen != selected + 2) {
            seen = selected + 2;
            lobby_set_teams_mode(ctx, 1);
        }
    }
    LobbyWindow w{ui, ctx, versus, rg, p, selected, have_sel, map_name};
    w.count_seats();
    w.add_buttons(teams_old);
    w.lay_out_rows();
    w.player_groups();
    w.settings_section();
    w.map_side();
    w.refusal_banner();
    w.start_and_quit();
    if (w.frozen) w.countdown();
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
