#include "omc/app/recording_list.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/app/shell_screens.hpp"
#include "omc/app/shell_scene_lease.hpp"
#include "omc/platform/file.hpp"

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>
#include <filesystem>

namespace omc::app::shell {

namespace v2 = theme::v2;
namespace L = layout::s80_replays;

namespace {

constexpr layout::R kList{64, 208, 1349, 904};
constexpr float kColDate = 88.0f, kColMap = 400.0f, kColMatchup = 900.0f, kColLength = 1200.0f, kListRight = 1413.0f;
constexpr layout::R kBanner{576, 112, 837, 64};

std::string clock_text(long long ticks, int tps) {
    const long long s = tps > 0 ? ticks / tps : 0;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%lld:%02lld", s / 60, s % 60);
    return buf;
}

}

static bool replays_old_look(Ui& ui, ShellCtx& ctx) {
    chrome(ui, ctx, "REPLAYS AND SAVES", menu_chrome_flags(), "ENTER Watch   ESC Back");
    UiState& st = ui.state();
    int& tab = st.num["replays/tab"];
    {
        int t = tab;
        Opts o;
        o.hint = "Recorded matches, or games saved from the game menu.";
        if (ui.segmented("replays/tab", ui.at(L::kReplays.x, L::kReplays.y, L::kReplays.w + L::kSavedGames.w + 8.0f, L::kReplays.h), {"Replays", "Saved games"}, t, o) &&
            t != tab) {
            tab = t;
            ctx.select_recording(-1);
            st.num["replays/save_sel"] = -1;
            st.scroll_px["replays/list"] = 0;
        }
    }
    const bool saves = tab == 1;
    const std::string& dir = saves ? ctx.saves_dir() : ctx.replays_dir();
    const std::vector<ShellCtx::RecordingRow> rows = ctx.recordings(saves);
    if (dir.empty()) ui.banner(ui.at(kBanner), State::Warn, "No folder", saves ? "No saves folder is configured." : "No replays folder is configured.");

    int sel = ctx.selected_recording();
    if (saves) sel = st.num.count("replays/save_sel") ? st.num["replays/save_sel"] : -1;
    std::string& kept = st.str["replays/kept"];
    sel = chosen_row(rows, sel, kept, st.num["replays/lost"]);
    if (!row_choice_old() && sel < 0 && st.modal == "replays/delete") st.modal.clear();
    const Rect vp = ui.at(kList);
    if (rows.empty()) {
        ui.fill(vp, v2::kSurface1);
        ui.text(Rect{vp.x0, vp.y0 + ui.px(240.0f), vp.x1, vp.y0 + ui.px(284.0f)}, saves ? "No saved games" : "No replays yet", v2::kH3, v2::kTextHi, Align::Centre);
        ui.text(Rect{vp.x0, vp.y0 + ui.px(296.0f), vp.x1, vp.y0 + ui.px(328.0f)},
                saves ? "Save from the game menu (Esc) during a match." : "Every finished match is recorded here.", v2::kBody, v2::kTextBody, Align::Centre);
        if (!dir.empty()) ui.text(Rect{vp.x0, vp.y0 + ui.px(336.0f), vp.x1, vp.y0 + ui.px(364.0f)}, dir, v2::kSmall, v2::kTextMuted, Align::Centre);
    } else {
        const int row_h = ui.touch_row(ui.px(72.0f)), pitch = ui.px(76.0f) + row_h - ui.px(72.0f);
        int moved = sel;
        const Ui::Range rg = ui.list("replays/list", vp, int(rows.size()), pitch, row_h, 1, moved);
        if (moved != sel && moved >= 0 && moved < int(rows.size())) sel = moved;
        bool open_now = false;
        for (int i = rg.first; i < rg.first + rg.count; ++i) {
            const ShellCtx::RecordingRow& r = rows[std::size_t(i)];
            const Rect rr = ui.list_item_rect(i);
            Opts o;
            o.hint = r.path;
            if (!r.readable) o.tag = "UNREADABLE";
            else if (r.map_missing) o.tag = "MAP MISSING";
            if (ui.item(r.name, rr, i == sel, "", o)) {
                sel = i;
                open_now = pressed_twice(ui.double_clicked(), r.path, kept);
            }
            const theme::Rgb c = i == sel ? v2::kTextHi : v2::kTextBody;
            const auto col = [&](float x0, float x1, const std::string& s) {
                ui.text(Rect{ui.at(x0, 0, 0, 0).x0, rr.y0, ui.at(x1, 0, 0, 0).x0 - ui.px(16.0f), rr.y1}, s, v2::kBody, c);
            };
            col(kColDate, kColMap, r.date);
            col(kColMap, kColMatchup, r.readable ? r.map : std::string("-"));
            col(kColMatchup, kColLength, r.matchup);
            col(kColLength, kListRight - 180.0f, r.readable ? clock_text(r.ticks, ctx.ticks_per_second()) : std::string());
        }
        ui.list_end();
        ui.scrollbar("replays/list", ui.at(L::kScrollbar));
        kept = path_to_keep(rows, sel, ctx.recordings_fresh(), kept);
        if (saves) st.num["replays/save_sel"] = sel;
        else ctx.select_recording(sel);
        if (open_now && sel >= 0 && rows[std::size_t(sel)].readable && !rows[std::size_t(sel)].map_missing) {
            const std::string path = rows[std::size_t(sel)].path;
            if (saves ? !ctx.resume_save(path, "ResumeButton") : !ctx.watch_replay(path, "Watch replay")) ctx.fx.toast("That recording could not be read.", true);
            return true;
        }
    }

    const bool have = sel >= 0 && sel < int(rows.size());
    const ShellCtx::RecordingRow* cur = have ? &rows[std::size_t(sel)] : nullptr;
    const int map_index = cur ? ctx.map_by_title(cur->map) : -1;
    ui.image(ui.at(L::kMapPreview), map_index >= 0 ? ctx.map_preview(map_index) : nullptr, draw::Fit::Contain,
             !cur ? (saves ? "Select a saved game" : "Select a replay") : (cur->map_missing ? "Map not in the library" : "No preview in this map"), 2.0f);
    {
        const Rect m = ui.at(L::kMeta);
        const int lh = ui.px(36.0f);
        if (cur) {
            ui.text(Rect{m.x0, m.y0, m.x1, m.y0 + lh + ui.px(4.0f)}, cur->readable ? cur->map : cur->name, v2::kH3, v2::kTextHi);
            ui.text(Rect{m.x0, m.y0 + lh + ui.px(8.0f), m.x1, m.y0 + lh * 2 + ui.px(8.0f)}, cur->readable ? cur->matchup : std::string("This file does not read as a recording."),
                    v2::kBody, cur->readable ? v2::kTextBody : v2::kErr);
            ui.text(Rect{m.x0, m.y0 + lh * 2 + ui.px(12.0f), m.x1, m.y0 + lh * 3 + ui.px(12.0f)},
                    cur->date + (cur->readable ? "  -  " + clock_text(cur->ticks, ctx.ticks_per_second()) : std::string()), v2::kSmall, v2::kTextMuted);
            if (cur->map_missing && cur->readable)
                ui.text(Rect{m.x0, m.y0 + lh * 3 + ui.px(16.0f), m.x1, m.y0 + lh * 4 + ui.px(16.0f)}, "Its map is not in the map library.", v2::kSmall, v2::kWarn);
        }
    }
    {
        Opts d;
        d.enabled = have;
        d.danger = true;
        d.hint = "Delete this file (asks first).";
        d.why_disabled = "Select a row first.";
        if (ui.button("replays/delete", ui.at(L::kDelete), "Delete", ButtonKind::Ghost, d)) ui.open_modal("replays/delete");
        Opts f;
        std::error_code ec;
        f.enabled = !dir.empty() && ctx.has_folder_opener() && std::filesystem::is_directory(omc::platform::u8path(dir), ec);
        f.hint = "Show the folder in the file browser.";
        f.why_disabled = dir.empty() ? "No folder is configured." : "The folder does not exist yet.";
        if (ui.button("replays/open_folder", ui.at(L::kOpenFolder), "Open folder", ButtonKind::Ghost, f) && !ctx.open_folder(dir))
            ctx.fx.toast("The folder could not be opened.", true);
    }
    {
        const bool can = cur && cur->readable && !cur->map_missing;
        Opts o;
        o.trigger = saves ? "ResumeButton" : "Watch replay";
        o.enabled = can;
        o.hint = saves ? "Load the saved game and play on." : "Watch the recorded match.";
        o.why_disabled = !cur ? "Select a row first." : (!cur->readable ? "This file does not read as a recording." : "Its map is not in the map library.");
        if (ui.button("replays/primary", ui.at(L::kWatchResume), saves ? "Resume" : "Watch", ButtonKind::Primary, o) && can &&
            (saves ? !ctx.resume_save(cur->path, "ResumeButton") : !ctx.watch_replay(cur->path, "Watch replay")))
            ctx.fx.toast("That recording could not be read.", true);
    }
    if (cur && confirm(ui, "replays/delete", saves ? "Delete this saved game?" : "Delete this replay?", cur->name + "\nThe file is removed from the disk.", "Keep", "Delete",
                       true) == Confirm::Yes) {
        if (!ctx.delete_recording(cur->path)) ctx.fx.toast("The file could not be deleted.", true);
        if (saves) st.num["replays/save_sel"] = -1;
        else ctx.select_recording(-1);
    }
    toasts(ui, ctx);
    return true;
}


namespace {

bool replays_look_old() {
    static const bool old = std::getenv("OMC_REPLAYS_OLD") != nullptr;
    return old;
}

// Retail pixel boxes (view 1538 wide) turned into layout units.
layout::R rp(float x, float y, float w, float h) {
    constexpr float k = 2136.0f / 1538.0f;
    return layout::R{x * k, y * k, w * k, h * k};
}

// "2026-11-21 20:44" -> "11/21/26 20:44", the way the list writes a date.
std::string short_date(const std::string& d) {
    if (d.size() >= 16 && d[4] == '-' && d[7] == '-')
        return std::to_string(std::atoi(d.c_str() + 5)) + "/" + std::to_string(std::atoi(d.c_str() + 8)) + "/" + d.substr(2, 2) + d.substr(10);
    return d;
}

bool replays_keys_old() {
    static const bool old = std::getenv("OMC_REPLAYS_KEYS_OLD") != nullptr;
    return old;
}

bool replays_play_old() {
    static const bool old = std::getenv("OMC_REPLAYS_PLAY_OLD") != nullptr;
    return old;
}

bool replays_folder_link_old() {
    static const bool old = std::getenv("OMC_REPLAYS_FOLDER_LINK_OLD") != nullptr;
    return old;
}

void panel_look(Ui& ui, const Rect& r) {
    ui.fill(r, theme::Rgb{2, 7, 16}, 215);
    ui.edge(r, theme::Rgb{34, 70, 118}, 1.0f);
}

}

namespace {

using Rows = std::vector<ShellCtx::RecordingRow>;

void no_folder_banner(Ui& ui, ShellCtx& ctx) {
    ui.banner(ui.at(rp(310, 106, 330, 46)), State::Warn, "No folder", "No replays folder is configured.");
    Opts cf;
    cf.hint = "Open the settings.";
    cf.trigger = "ReplaysChangeFolderButton";
    cf.enabled = ctx.router.edge_for("ReplaysChangeFolderButton") != nullptr;
    cf.why_disabled = "The settings are not reachable from here.";
    if (ui.button("replays/change_folder", ui.at(rp(650, 114, 170, 30)), "Change folder", ButtonKind::Normal, cf)) ctx.router.follow("ReplaysChangeFolderButton");
}

void show_with_parents(RetailGlue::Scene& art, int fi, std::set<std::string>& above) {
    art.props[std::size_t(fi)].hidden = false;
    int d = art.frames[std::size_t(fi)].depth;
    for (std::size_t a = std::size_t(fi); a-- > 0 && d > 0;)
        if (art.frames[a].depth < d) {
            art.props[a].hidden = false;
            above.insert(art.frames[a].name);
            d = art.frames[a].depth;
        }
}

void centre_frame(RetailGlue::Scene& art, int fi, const Rect& want) {
    const float k = art.scale();
    const ui::Rect fr = art.frames[std::size_t(fi)].rect;
    const float dx = float(want.x0 + want.x1) * 0.5f / k - (fr.x + fr.w * 0.5f), dy = float(want.y0 + want.y1) * 0.5f / k - (fr.y + fr.h * 0.5f);
    const int depth = art.frames[std::size_t(fi)].depth;
    art.frames[std::size_t(fi)].rect.x += dx;
    art.frames[std::size_t(fi)].rect.y += dy;
    for (std::size_t c = std::size_t(fi) + 1; c < art.frames.size() && art.frames[c].depth > depth; ++c) {
        art.frames[c].rect.x += dx;
        art.frames[c].rect.y += dy;
    }
}

void folder_icons(Ui& ui, ShellCtx& ctx, const std::string& dir) {
    std::error_code ec;
    const bool can_open = !dir.empty() && ctx.has_folder_opener() && std::filesystem::is_directory(omc::platform::u8path(dir), ec);
    struct Icon {
        const char* id;
        const char* glyph;
        float x;
        bool on;
        const char* hint;
    };
    const Icon icons[] = {{"replays/folder_up", "^", 203, false, "Folders are not used here."},
                          {"replays/new_folder", "+", 238, false, "Folders are not used here."},
                          {"replays/open_folder", "[]", 273, can_open, "Show the replays folder in the file browser."}};
    RetailGlue* rg = ctx.retail();
    const RetailGlue::Scene* base = rg ? rg->scene("ScreenReplay/ScreenReplay", ui.view_w(), ui.view_h()) : nullptr;
    const SceneLease lease(base);
    RetailGlue::Scene& art = lease.scene();
    std::map<std::string, ui::FrameLook> looks;
    std::set<std::string> above;
    const char* const kIconFrames[] = {"FolderUpButton", "NewFolderButton", "ExploreFileButton"};
    int n = 0;
    for (const Icon& ic : icons) {
        Opts o;
        o.enabled = ic.on;
        o.hint = ic.hint;
        o.why_disabled = ic.hint;
        const int fi = base ? rg->find(art, kIconFrames[n]) : -1;
        ++n;
        if (fi >= 0) {
            show_with_parents(art, fi, above);
        }
        if (fi < 0) {
            if (ui.button(ic.id, ui.at(rp(ic.x, 113, 26, 26)), ic.glyph, ButtonKind::Ghost, o) && !ctx.open_folder(dir)) ctx.fx.toast("The folder could not be opened.", true);
            continue;
        }
        const Rect want = ui.at(rp(ic.x, 113, 26, 26));
        centre_frame(art, fi, want);
        place_button_icon(*rg, art, kIconFrames[n - 1], n == 1 ? "@UI/Glues_Icons_UpOneFolder" : n == 2 ? "@UI/Glues_Icons_NewFolder" : "@UI/Glues_Icons_ViewInFolder");
        const ui::Rect hr = rg->hit_rect(art, fi);
        const Rect hit{int(std::lround(hr.x)), int(std::lround(hr.y)), int(std::lround(hr.x + hr.w)), int(std::lround(hr.y + hr.h))};
        Ui::BareLook bl;
        if (ui.bare_button(ic.id, hit, ic.glyph, o, &bl) && !ctx.open_folder(dir)) ctx.fx.toast("The folder could not be opened.", true);
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        lk.disabled = !ic.on;
        looks[kIconFrames[n - 1]] = lk;
    }
    if (base)
        if (std::vector<std::uint8_t>* out = ui.canvas())
            rg->paint(art, *out, ui.view_w(), ui.view_h(),
                      [&looks](const std::string& owner) {
                          auto it = looks.find(owner);
                          return it != looks.end() ? it->second : ui::FrameLook{};
                      },
                      [&above](const ui::SolvedFrame& f) {
                          const auto icon = [](const std::string& n) { return n == "FolderUpButton" || n == "NewFolderButton" || n == "ExploreFileButton"; };
                          return !icon(f.name) && !icon(f.parent) && !above.count(f.name);
                      });
}

void files_line(Ui& ui, const Rows& rows) {
    long long total = 0;
    for (const ShellCtx::RecordingRow& r : rows) {
        std::error_code ec;
        const auto sz = std::filesystem::file_size(omc::platform::u8path(r.path), ec);
        if (!ec) total += static_cast<long long>(sz);
    }
    {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%d files (%.2f KB)", int(rows.size()), double(total) / 1024.0);
        ui.text(ui.at(rp(600, 672, 212, 16)), buf, v2::kSmall, v2::kTextMuted, Align::Right);
    }
}

void no_replays(Ui& ui, ShellCtx& ctx, const std::string& dir) {
    ui.text(ui.at(rp(81, 340, 740, 30)), "No replays yet", v2::kH3, v2::kTextHi, Align::Centre);
    ui.text(ui.at(rp(81, 372, 740, 24)), "Every finished match is recorded here.", v2::kBody, v2::kTextBody, Align::Centre);
    if (!replays_play_old()) {
        if (!dir.empty()) ui.text(ui.at(rp(81, 400, 740, 22)), dir, v2::kSmall, v2::kTextMuted, Align::Centre);
        Opts pl;
        pl.hint = "Play a match against the computer.";
        pl.trigger = "ReplaysPlayButton";
        pl.enabled = ctx.router.edge_for("ReplaysPlayButton") != nullptr;
        pl.why_disabled = "Playing is not reachable from here.";
        if (ui.button("replays/empty_play", ui.at(rp(361, 436, 180, 42)), "Play", ButtonKind::Primary, pl)) ctx.router.follow("ReplaysPlayButton");
    }
}

bool replay_rows(Ui& ui, ShellCtx& ctx, const Rows& rows, int& sel, std::string& kept) {
    const Rect vp = ui.at(rp(94, 202, 722, 466));
    const int flat_h = ui.px(rp(0, 0, 0, 35).h), row_h = ui.touch_row(flat_h), pitch = ui.px(rp(0, 0, 0, 36).h) + row_h - flat_h;
    int moved = sel;
    const Ui::Range rg = ui.list("replays/list", vp, int(rows.size()), pitch, row_h, 1, moved);
    if (moved != sel && moved >= 0 && moved < int(rows.size())) sel = moved;
    bool open_now = false;
    for (int i = rg.first; i < rg.first + rg.count; ++i) {
        const ShellCtx::RecordingRow& r = rows[std::size_t(i)];
        const Rect rr = ui.list_item_rect(i);
        Opts o;
        o.hint = r.path;
        if (ui.item(r.name, rr, i == sel, "", o)) {
            sel = i;
            open_now = pressed_twice(ui.double_clicked(), r.path, kept);
        }
        const theme::Rgb c = i == sel ? v2::kTextHi : v2::kTextBody;
        const auto col = [&](float x0, float x1, const std::string& s, theme::Rgb cc) {
            ui.text(Rect{ui.at(rp(x0, 0, 0, 0)).x0, rr.y0, ui.at(rp(x1, 0, 0, 0)).x0, rr.y1}, s, v2::kSmall, cc);
        };
        if (const IconAtlas::Icon* ic = file_row_icon(ctx, r, false)) ui.picture(Rect{ui.at(rp(104, 0, 0, 0)).x0, rr.y0 + ui.px(2.0f), ui.at(rp(134, 0, 0, 0)).x0, rr.y1 - ui.px(2.0f)}, ic);
        col(139, 640, r.readable && !r.map.empty() ? r.map : r.name, r.readable ? c : v2::kErr);
        col(652, 812, short_date(r.date), c);
    }
    ui.list_end();
    ui.scrollbar("replays/list", ui.at(rp(814, 202, 6, 466)));
    kept = path_to_keep(rows, sel, ctx.recordings_fresh(), kept);
    ctx.select_recording(sel);
    if (open_now && sel >= 0 && rows[std::size_t(sel)].readable && !rows[std::size_t(sel)].map_missing && !rows[std::size_t(sel)].foreign) {
        const std::string path = rows[std::size_t(sel)].path;
        if (!ctx.watch_replay(path, "Watch replay")) ctx.fx.toast("That recording could not be read.", true);
        return true;
    }
    return false;
}

void replay_details(Ui& ui, ShellCtx& ctx, const ShellCtx::RecordingRow* cur) {
    const int map_index = ctx.map_by_title(cur->map);
    const auto box = [&](const Rect& r) {
        ui.fill(r, theme::Rgb{2, 10, 24}, 190);
        ui.edge(r, theme::Rgb{14, 44, 84}, 1.0f);
    };
    const Rect pic = ui.at(rp(856, 200, 367, 146));
    box(pic);
    const bool old = campaign::native_switch("OMC_REPLAY_PICTURE_OLD");
    const IconAtlas::Icon* shot = old || cur->image.empty() ? nullptr : ctx.data_image(cur->image);
    ui.publish_region("replays/picture", pic, shot ? cur->image : std::string());
    if (shot) ui.image(pic.inset(ui.px(4.0f)), shot, draw::Fit::Cover, "", 0.0f);
    else ui.image(pic.inset(ui.px(4.0f)), map_index >= 0 ? ctx.map_preview(map_index) : nullptr, draw::Fit::Contain,
             cur->map_missing ? "Map not in the library" : "No preview in this map", 8.0f);
    const auto line = [&](float y, const std::string& s, theme::Type t, theme::Rgb c, Align a = Align::Left) { ui.text(ui.at(rp(868, y, 343, 20)), s, t, c, a); };
    box(ui.at(rp(856, 350, 367, 92)));
    line(356, cur->readable ? cur->map : cur->name, v2::kBody, v2::kTextHi);
    if (cur->readable) {
        line(380, "Duration:  " + clock_text(cur->ticks, ctx.ticks_per_second()), v2::kSmall, v2::kTextBody);
        const std::string mark = old || cur->foreign ? std::string() : save_version_mark(compare_save_version(cur->version, ctx.version()));
        const std::string version = !mark.empty() ? (cur->version.empty() ? mark : cur->version + " (" + mark + ")") : cur->old_build && !cur->version.empty() ? cur->version : "Current";
        line(398, "Version:  " + version, v2::kSmall, mark.empty() ? v2::kTextBody : v2::kWarn);
        ui.publish_region("replays/version", ui.at(rp(868, 398, 343, 20)), version);
        line(416, short_date(cur->date), v2::kSmall, v2::kTextMuted);
    } else {
        line(380, "This file does not read as a recording.", v2::kSmall, v2::kErr);
    }
    box(ui.at(rp(856, 446, 367, 236)));
    float y = 458;
    for (const auto& pl : cur->players) {
        if (y > 640) break;
        theme::Rgb tc{220, 220, 220};
        ctx.team_color(pl.colour, tc);
        line(y, pl.name, v2::kSmall, tc);
        line(y, pl.race, v2::kSmall, tc, Align::Right);
        y += 22;
    }
    if (cur->players.empty() && cur->readable) line(y, cur->matchup, v2::kSmall, v2::kTextBody);
    if (cur->map_missing && cur->readable) line(656, "Its map is not in the map library.", v2::kSmall, v2::kWarn);
}

void watch_buttons(Ui& ui, ShellCtx& ctx, const ShellCtx::RecordingRow* cur) {
    const bool can = cur && cur->readable && !cur->map_missing && !cur->foreign;
    Opts o;
    o.trigger = "Watch replay";
    o.enabled = can;
    o.hint = "Watch the recorded match.";
    o.why_disabled = !cur ? "Select a replay first." : cur->foreign ? "This client cannot play the installed game's replays yet." : (!cur->readable ? "This file does not read as a recording." : "Its map is not in the map library.");
    if (ui.button("replays/primary", ui.at(rp(85, 740, 216, 42)), "Watch solo", ButtonKind::Primary, o) && can && !ctx.watch_replay(cur->path, "Watch replay"))
        ctx.fx.toast("That recording could not be read.", true);
    Opts w;
    w.enabled = false;
    w.hint = "Watching together needs a connection.";
    w.why_disabled = "Watching together needs a connection.";
    ui.button("replays/with_others", ui.at(rp(314, 740, 217, 42)), "Watch with others", ButtonKind::Normal, w);
}

void more_menu(Ui& ui, ShellCtx& ctx, const std::string& dir, const ShellCtx::RecordingRow* cur) {
    UiState& st = ui.state();
    int& more = st.num["replays/more"];
    Opts o;
    o.hint = "Delete, show the file in its folder.";
    if (ui.button("replays/more", ui.at(rp(543, 740, 217, 42)), "More", ButtonKind::Normal, o)) more = more ? 0 : 1;
    if (more) {
        const Rect pop = ui.at(rp(543, 786, 217, 94));
        panel_look(ui, pop);
        Opts d;
        d.enabled = cur && !cur->foreign;
        d.danger = true;
        d.why_disabled = "Select a replay first (files of the installed game are never changed).";
        if (ui.item("replays/delete_item", ui.at(rp(545, 788, 213, 30)), false, "Delete", d)) {
            more = 0;
            ui.open_modal("replays/delete");
        }
        Opts f;
        std::error_code ec;
        f.enabled = !dir.empty() && ctx.has_folder_opener() && std::filesystem::is_directory(omc::platform::u8path(dir), ec);
        f.why_disabled = "The folder does not exist yet.";
        if (ui.item("replays/folder_item", ui.at(rp(545, 818, 213, 30)), false, "Show in folder", f)) {
            more = 0;
            if (!ctx.open_folder(dir)) ctx.fx.toast("The folder could not be opened.", true);
        }
        Opts sg;
        sg.enabled = ctx.router.edge_for("SavedGamesButton") != nullptr;
        sg.why_disabled = "The saved games window is not reachable from here.";
        if (ui.item("replays/saved_games", ui.at(rp(545, 848, 213, 30)), false, "Saved games", sg)) {
            more = 0;
            ctx.router.follow("SavedGamesButton");
        }
    }
}

}

bool screen_replays(Ui& ui, ShellCtx& ctx) {
    if (replays_look_old()) return replays_old_look(ui, ctx);
    chrome(ui, ctx, "REPLAYS AND SAVES", menu_chrome_flags());
    UiState& st = ui.state();
    const std::string& dir = ctx.replays_dir();
    if (!replays_keys_old() && ui.keys().ctrl_r && st.modal.empty()) ctx.rescan_recordings();
    const std::vector<ShellCtx::RecordingRow> rows = ctx.recordings(false);
    ui.fill(ui.view(), theme::Rgb{0, 8, 20}, 120);

    ui.text(ui.at(rp(82, 113, 120, 26)), "MY REPLAYS", v2::kSmall, v2::kTextHi);
    if (dir.empty() && !replays_folder_link_old()) no_folder_banner(ui, ctx);
    folder_icons(ui, ctx, dir);

    const Rect list_box = ui.at(rp(81, 165, 740, 525)), det_box = ui.at(rp(846, 165, 387, 525));
    panel_look(ui, list_box);
    panel_look(ui, det_box);
    ui.text(ui.at(rp(139, 173, 120, 20)), "Name", v2::kLabel, v2::kTextHi);
    ui.text(ui.at(rp(652, 173, 120, 20)), "Date", v2::kLabel, v2::kTextHi);
    ui.text(ui.at(rp(862, 173, 120, 20)), "Details", v2::kLabel, v2::kTextHi);

    int sel = ctx.selected_recording();
    std::string& kept = st.str["replays/kept"];
    int& lost = st.num["replays/lost"];
    sel = chosen_row(rows, sel, kept, lost);
    if (!row_choice_old() && sel < 0 && st.modal == "replays/delete") st.modal.clear();
    std::string& first_pick = st.str["replays/first_pick"];
    const bool foreign_pick = !row_choice_old() && sel > 0 && rows[std::size_t(sel)].foreign && !rows.front().foreign && rows[std::size_t(sel)].path == first_pick;
    if (foreign_pick || (sel < 0 && !rows.empty() && !st.num["replays/none"] && !lost)) {
        sel = 0;
        ctx.select_recording(0);
        kept.clear();
        first_pick = rows.front().path;
    }
    files_line(ui, rows);
    if (rows.empty()) no_replays(ui, ctx, dir);
    else if (replay_rows(ui, ctx, rows, sel, kept)) return true;

    const bool have = sel >= 0 && sel < int(rows.size());
    const ShellCtx::RecordingRow* cur = have ? &rows[std::size_t(sel)] : nullptr;
    if (cur) replay_details(ui, ctx, cur);

    if (!replays_keys_old() && ui.keys().del && st.modal.empty() && cur && !cur->foreign) ui.open_modal("replays/delete");
    watch_buttons(ui, ctx, cur);
    more_menu(ui, ctx, dir, cur);
    if (cur && confirm(ui, "replays/delete", "Delete this replay?", cur->name + "\nThe file is removed from the disk.", "Keep", "Delete", true) == Confirm::Yes) {
        if (!ctx.delete_recording(cur->path)) ctx.fx.toast("The file could not be deleted.", true);
        ctx.select_recording(-1);
    }
    toasts(ui, ctx);
    return true;
}

}
