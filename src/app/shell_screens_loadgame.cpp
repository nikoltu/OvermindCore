#include "omc/app/shell_screens.hpp"
#include "omc/platform/file.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace omc::app::shell {

namespace v2 = theme::v2;

namespace {

// Retail pixel boxes (view 1538 wide) turned into layout units.
layout::R rp(float x, float y, float w, float h) {
    constexpr float k = 2136.0f / 1538.0f;
    return layout::R{x * k, y * k, w * k, h * k};
}

std::string short_date(const std::string& d) {
    if (d.size() >= 16 && d[4] == '-' && d[7] == '-')
        return std::to_string(std::atoi(d.c_str() + 5)) + "/" + std::to_string(std::atoi(d.c_str() + 8)) + "/" + d.substr(2, 2) + d.substr(10);
    return d;
}

bool is_autosave(const ShellCtx::RecordingRow& r) {
    std::string n = r.name;
    for (char& c : n) c = char(std::tolower(static_cast<unsigned char>(c)));
    return n.find("auto") != std::string::npos;
}

const char* const kTabs[] = {"Recent", "Campaign", "Multiplayer", "Challenge", "Autosave"};

void panel_look(Ui& ui, const Rect& r) {
    ui.fill(r, theme::Rgb{3, 10, 22}, 190);
    ui.edge(r, theme::Rgb{34, 70, 118}, 1.0f);
}


}  // namespace

// Puts the layout's icon image of a button (its "Icon" child, which the layout leaves without a size) at its native size
// in the middle of the button.
void place_button_icon(RetailGlue& rg, RetailGlue::Scene& s, const char* button, const char* fallback_texture) {
    const int b = rg.find(s, button);
    const int i = rg.find(s, "Icon", button);
    if (b < 0 || i < 0) return;
    if (s.props[std::size_t(i)].layer[0].texture.empty()) s.props[std::size_t(i)].layer[0].texture = fallback_texture;
    const ui::PaintImage im = rg.image(s.props[std::size_t(i)].layer[0].texture);
    if (!im.ok()) return;
    const ui::Rect br = s.frames[std::size_t(b)].rect;
    const float w = float(im.w), h = float(im.h) / float(std::max(1, s.props[std::size_t(i)].state_count));
    s.frames[std::size_t(i)].rect = ui::Rect{br.x + br.w * 0.5f - w * 0.5f, br.y + br.h * 0.5f - h * 0.5f, w, h};
    s.props[std::size_t(i)].hidden = false;
}

bool save_details_old() {
    static const bool old = std::getenv("OMC_SAVE_DETAILS_OLD") != nullptr;
    return old;
}

const IconAtlas::Icon* file_row_icon(ShellCtx& ctx, const ShellCtx::RecordingRow& r, bool save) {
    static const bool old = std::getenv("OMC_FILE_ICONS_OLD") != nullptr;
    if (old) return nullptr;
    std::string n = is_autosave(r) ? "Automatic" : r.kind.empty() ? "Multiplayer" : r.kind;
    return ctx.glue_image(std::string("@UI/IconFile") + (save ? "Save" : "Replay") + n);
}

namespace {

bool load_first_old() {
    static const bool old = std::getenv("OMC_LOADGAME_OLD") != nullptr;
    return old;
}

bool dialog_frame_old() {
    static const bool old = std::getenv("OMC_LOADGAME_FRAME_OLD") != nullptr;
    return old;
}

Rect glue_rect(const ui::Rect& r) {
    return Rect{int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h))};
}

struct DialogAct {
    bool load = false, close = false;
};

// The dialog's own art from its layout: the glowing frame, the five filter buttons, the three folder icons and the
// SAVE / LOAD / CLOSE buttons, with the layout's labels. Everything else (list, details) is drawn by the caller.
// False when the layout is not available.
bool dialog_art(Ui& ui, ShellCtx& ctx, int& tab, bool can_load, DialogAct& act, bool can_open_folder) {
    RetailGlue* rg = ctx.retail();
    if (!rg || dialog_frame_old()) return false;
    const RetailGlue::Scene* base = rg->scene("LoadGameDialog/LoadGameDialog", ui.view_w(), ui.view_h());
    if (!base) return false;
    RetailGlue::Scene s = *base;
    static const char* const kKeep[] = {"BackgroundFrame", "TitleLabel", "RecentButton", "CampaignButton", "MultiplayerButton", "ChallengeButton",
                                        "AutoSaveButton", "FolderUpButton", "NewFolderButton", "ExploreFileButton", "SaveFileButton", "AcceptButton",
                                        "CloseButton"};
    const auto kept = [&](const std::string& n) {
        for (const char* k : kKeep)
            if (n == k) return true;
        return false;
    };
    // Dialogs start hidden in the layout (the game shows them from code): show every kept frame and the frames above it.
    std::set<std::string> above;  // the frames over a kept one are painted too (skipping a frame skips what is inside it)
    for (std::size_t j = 0; j < s.frames.size(); ++j) {
        if (!kept(s.frames[j].name) && !kept(s.frames[j].parent)) continue;
        s.props[j].hidden = false;
        int d = s.frames[j].depth;
        for (std::size_t a = j; a-- > 0 && d > 0;)
            if (s.frames[a].depth < d) {
                s.props[a].hidden = false;
                above.insert(s.frames[a].name);
                d = s.frames[a].depth;
            }
    }
    const auto set_text = [&](const char* frame, const std::string& text, bool child) {
        const int i = rg->find(s, frame);
        if (i < 0) return;
        const int t = child ? rg->find(s, "Label", frame) : i;
        if (t < 0) return;
        s.frames[std::size_t(t)].text = text;
        s.props[std::size_t(t)].has_text = true;
    };
    place_button_icon(*rg, s, "FolderUpButton", "@UI/Glues_Icons_UpOneFolder");
    place_button_icon(*rg, s, "NewFolderButton", "@UI/Glues_Icons_NewFolder");
    place_button_icon(*rg, s, "ExploreFileButton", "@UI/Glues_Icons_ViewInFolder");
    set_text("TitleLabel", "LOAD GAME", false);
    struct Btn {
        const char* frame;
        const char* id;
        const char* label;
        int tab;  // 0..4 filter, -1 folder up, -2 open folder, -3 save, -4 load, -5 close, -6 new folder
    };
    const Btn btns[] = {{"RecentButton", "loadgame/tab/Recent", "Recent", 0},
                        {"CampaignButton", "loadgame/tab/Campaign", "Campaign", 1},
                        {"MultiplayerButton", "loadgame/tab/Multiplayer", "Multiplayer", 2},
                        {"ChallengeButton", "loadgame/tab/Challenge", "Challenge", 3},
                        {"AutoSaveButton", "loadgame/tab/Autosave", "Autosave", 4},
                        {"FolderUpButton", "loadgame/folder_up", "", -1},
                        {"NewFolderButton", "loadgame/new_folder", "", -6},
                        {"ExploreFileButton", "loadgame/open_folder", "", -2},
                        {"SaveFileButton", "loadgame/save", "Save", -3},
                        {"AcceptButton", "loadgame/load", "Load", -4},
                        {"CloseButton", "loadgame/close", "Close", -5}};
    std::map<std::string, ui::FrameLook> looks;
    std::vector<Rect> rings;
    std::vector<bool> ring_focus;
    int new_tab = tab;
    Rect load_rect{};
    bool load_on = false;
    for (const Btn& b : btns) {
        const int i = rg->find(s, b.frame);
        if (i < 0 || s.props[std::size_t(i)].hidden) continue;
        if (b.label[0]) set_text(b.frame, b.tab == -4 ? std::string() : std::string(b.label), true);
        Opts o;
        o.enabled = b.tab >= 0 || b.tab == -5 || (b.tab == -2 && can_open_folder) || (b.tab == -4 && can_load);
        o.why_disabled = b.tab == -4 ? "Select a saved game the client can load." : "Not available here.";
        o.hint = b.tab >= 0 ? std::string("Show ") + b.label + " saved games." : b.tab == -4 ? "Load the saved game and play on." : b.tab == -5 ? "Close the window (Esc)." : "";
        if (b.tab == -4) o.trigger = "LoadButton";
        if (b.tab == -5) o.trigger = "CancelButton";
        Ui::BareLook bl;
        const Rect r = glue_rect(rg->hit_rect(s, i));
        if (ui.bare_button(b.id, r, b.label[0] ? b.label : b.id, o, &bl)) {
            if (b.tab >= 0) new_tab = b.tab;
            else if (b.tab == -2) {
                if (!ctx.open_folder(ctx.saves_dir())) ctx.fx.toast("The folder could not be opened.", true);
            } else if (b.tab == -4) act.load = true;
            else if (b.tab == -5) act.close = true;
        }
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        lk.disabled = !o.enabled;
        lk.toggled = b.tab == tab ? 1.0f : 0.0f;
        looks[b.frame] = lk;
        if (b.tab == -4) load_rect = r, load_on = o.enabled;
        rings.push_back(r);
        ring_focus.push_back(bl.focused);
    }
    if (new_tab != tab) {
        tab = new_tab;
        ui.state().num["loadgame/sel"] = -1;
        ui.state().scroll_px["loadgame/list"] = 0;
    }
    ui.publish_region("loadgame/window", glue_rect(rg->px_rect(s, rg->find(s, "BackgroundFrame"))), "LOAD GAME");
    if (std::vector<std::uint8_t>* out = ui.canvas())
        rg->paint(s, *out, ui.view_w(), ui.view_h(),
                  [&looks](const std::string& owner) {
                      auto it = looks.find(owner);
                      return it != looks.end() ? it->second : ui::FrameLook{};
                  },
                  [&kept, &above](const ui::SolvedFrame& f) { return !kept(f.name) && !kept(f.parent) && !above.count(f.name); });
    // The layout's own label on this orange button is a small default one; the game shows a centred caption.
    ui.text(load_rect, "LOAD", v2::kLabel, load_on ? theme::Rgb{255, 214, 150} : theme::Rgb{120, 90, 60}, Align::Centre);
    for (std::size_t k = 0; k < rings.size(); ++k) ui.focus_outline(rings[k], ring_focus[k]);
    return true;
}

}

// The window the game opens for saved games: filter buttons on the left, the list of saves with name and date,
// the details of the chosen one with its map picture, SAVE / LOAD / CLOSE below. The client has no way to protect
// a save, so SAVE stays off. Campaign and Challenge hold nothing until the client writes such saves.
bool screen_load_game(Ui& ui, ShellCtx& ctx) {
    chrome(ui, ctx, "LOAD GAME", menu_chrome_flags());
    UiState& st = ui.state();
    ui.fill(ui.view(), theme::Rgb{0, 0, 0}, 150);

    int& tab = st.num["loadgame/tab"];
    tab = std::clamp(tab, 0, 4);
    const std::string& dir = ctx.saves_dir();
    DialogAct act;
    bool can_open_dir = false;
    {
        std::error_code ec;
        can_open_dir = !dir.empty() && ctx.has_folder_opener() && std::filesystem::is_directory(omc::platform::u8path(dir), ec);
    }
    const bool art = dialog_art(ui, ctx, tab, st.num["loadgame/can"] != 0, act, can_open_dir);
    if (!art) {
        const Rect box = ui.at(rp(222, 107, 1094, 648));
        ui.publish_region("loadgame/window", box, "LOAD GAME");
        ui.fill(box, theme::Rgb{2, 8, 18}, 235);
        ui.edge(box, theme::Rgb{40, 110, 190}, 2.0f);
        ui.text(ui.at(rp(222, 128, 1094, 30)), "LOAD GAME", v2::kH3, v2::kTextHi, Align::Centre);
    }
    for (int i = 0; !art && i < 5; ++i) {
        Opts o;
        o.hint = std::string("Show ") + kTabs[i] + " saved games.";
        const Rect tr = ui.at(rp(245, 161.0f + 52.5f * float(i), 233, 35));
        const bool hit = ui.button(std::string("loadgame/tab/") + kTabs[i], tr, kTabs[i], ButtonKind::Normal, o);
        if (i == tab) ui.edge(tr, theme::Rgb{120, 200, 255}, 2.0f);
        if (hit && tab != i) {
            tab = i;
            st.num["loadgame/sel"] = -1;
            st.scroll_px["loadgame/list"] = 0;
        }
    }

    if (!art) {
        const bool can_open = can_open_dir;
        struct Icon {
            const char* id;
            const char* glyph;
            float x;
            bool on;
        };
        const Icon icons[] = {{"loadgame/folder_up", "^", 503, false}, {"loadgame/new_folder", "+", 538, false}, {"loadgame/open_folder", "[]", 573, can_open}};
        for (const Icon& ic : icons) {
            Opts o;
            o.enabled = ic.on;
            o.hint = ic.on ? "Show the saved games folder in the file browser." : "Folders are not used here.";
            o.why_disabled = o.hint;
            if (ui.button(ic.id, ui.at(rp(ic.x, 157, 26, 24)), ic.glyph, ButtonKind::Ghost, o) && !ctx.open_folder(dir)) ctx.fx.toast("The folder could not be opened.", true);
        }
    }
    ui.text(ui.at(rp(612, 160, 360, 20)), tab == 0 ? std::string("Shows saved games across all filters.") : std::string(kTabs[tab]) + "\\", v2::kSmall,
            theme::Rgb{120, 190, 255});

    std::vector<ShellCtx::RecordingRow> all = ctx.recordings(true), rows;
    for (const ShellCtx::RecordingRow& r : all) {
        const bool auto_save = is_autosave(r);
        const bool own = !r.foreign;
        const bool keep = tab == 0 || (tab == 1 && r.kind == "Campaign") || (tab == 2 && (r.kind == "Multiplayer" || (own && !auto_save))) ||
                          (tab == 3 && r.kind == "Challenge") || (tab == 4 && own && auto_save);
        if (keep) rows.push_back(r);
    }

    panel_look(ui, ui.at(rp(496, 201, 486, 460)));
    panel_look(ui, ui.at(rp(1010, 201, 277, 460)));
    ui.text(ui.at(rp(553, 209, 120, 20)), "Name", v2::kLabel, v2::kTextHi);
    ui.text(ui.at(rp(814, 209, 120, 20)), "Date", v2::kLabel, v2::kTextHi);
    ui.text(ui.at(rp(1026, 209, 120, 20)), "Details", v2::kLabel, v2::kTextHi);

    int sel = st.num.count("loadgame/sel") ? st.num["loadgame/sel"] : -1;
    if (sel >= int(rows.size())) sel = -1;
    if (sel < 0 && !rows.empty() && !load_first_old()) sel = 0;  // the game opens with the first save chosen
    bool load_now = false;
    if (!rows.empty()) {
        const Rect vp = ui.at(rp(509, 234, 470, 420));
        const int pitch = ui.px(rp(0, 0, 0, 40).h), row_h = ui.px(rp(0, 0, 0, 36).h);
        int moved = sel;
        const Ui::Range rg = ui.list("loadgame/list", vp, int(rows.size()), pitch, row_h, 1, moved);
        if (moved != sel && moved >= 0 && moved < int(rows.size())) sel = moved;
        for (int i = rg.first; i < rg.first + rg.count; ++i) {
            const ShellCtx::RecordingRow& r = rows[std::size_t(i)];
            const Rect rr = ui.list_item_rect(i);
            Opts o;
            o.hint = r.path;
            if (!r.readable) o.tag = "UNREADABLE";
            else if (r.map_missing) o.tag = "MAP MISSING";
            if (ui.item("loadgame/row/" + r.name, rr, i == sel, "", o)) {
                sel = i;
                load_now = ui.double_clicked();
            }
            const theme::Rgb c = i == sel ? v2::kTextHi : v2::kTextBody;
            const auto col = [&](float x0, float x1, const std::string& s) {
                ui.text(Rect{ui.at(rp(x0, 0, 0, 0)).x0, rr.y0, ui.at(rp(x1, 0, 0, 0)).x0, rr.y1}, s, v2::kSmall, c);
            };
            if (const IconAtlas::Icon* ic = file_row_icon(ctx, r, true)) ui.picture(Rect{ui.at(rp(518, 0, 0, 0)).x0, rr.y0 + ui.px(2.0f), ui.at(rp(548, 0, 0, 0)).x0, rr.y1 - ui.px(2.0f)}, ic);
            col(553, 800, save_details_old() ? (r.readable && !r.map.empty() ? r.map : r.name) : r.name);
            col(814, 975, short_date(r.date));
        }
        ui.list_end();
        ui.scrollbar("loadgame/list", ui.at(rp(974, 234, 6, 420)));
    }
    st.num["loadgame/sel"] = sel;

    const bool have = sel >= 0 && sel < int(rows.size());
    const ShellCtx::RecordingRow* cur = have ? &rows[std::size_t(sel)] : nullptr;
    if (cur) {
        const int map_index = ctx.map_by_title(cur->map);
        const IconAtlas::Icon* shot = !save_details_old() && cur->foreign && !cur->image.empty() ? ctx.data_image(cur->image) : nullptr;
        if (shot) ui.image(ui.at(rp(1021, 235, 254, 145)), shot, draw::Fit::Cover, "", 0.0f);
        else
            ui.image(ui.at(rp(1021, 235, 254, 145)), map_index >= 0 ? ctx.map_preview(map_index) : nullptr, draw::Fit::Contain,
                     cur->map_missing ? "Map not in the library" : "No preview in this map", 2.0f);
        panel_look(ui, ui.at(rp(1021, 386, 254, 103)));
        std::string title = cur->readable && !cur->map.empty() ? cur->map : cur->name;
        if (cur->foreign && cur->map.empty()) {  // "Lab Rat (2)" is the save of the map "Lab Rat"
            const std::size_t paren = title.rfind(" (");
            if (paren != std::string::npos && title.back() == ')') title = title.substr(0, paren);
        }
        ui.text(ui.at(rp(1035, 396, 230, 20)), title, v2::kSmall, v2::kTextHi);
        const auto row = [&](float y, const char* key, const std::string& val) {
            ui.text(ui.at(rp(1035, y, 70, 18)), key, v2::kSmall, theme::Rgb{70, 150, 230});
            ui.text(ui.at(rp(1105, y, 165, 18)), val, v2::kSmall, v2::kTextBody);
        };
        char dur[32];
        const int tps = std::max(1, ctx.ticks_per_second());
        const long long secs = cur->ticks / tps;
        std::snprintf(dur, sizeof dur, "%lld:%02lld", secs / 60, secs % 60);
        if (!cur->foreign || cur->ticks > 0) row(421, "Duration:", cur->readable ? dur : "-");
        if (!save_details_old() && cur->foreign && !cur->version.empty()) {
            row(441, "Version:", (cur->old_build ? "Old " : "") + cur->version);
            if (!cur->difficulty.empty()) row(461, "Difficulty:", cur->difficulty);
        } else if (!cur->foreign || !cur->matchup.empty())
            row(441, "Players:", cur->readable ? cur->matchup : "-");
    }

    const bool can_load = cur && cur->readable && !cur->map_missing && !cur->foreign;
    st.num["loadgame/can"] = can_load ? 1 : 0;
    if (art) {
        if ((act.load || load_now) && can_load && !ctx.resume_save(cur->path, "LoadButton")) ctx.fx.toast("That saved game could not be read.", true);
        if (act.close) ctx.router.cancel();
    } else {
        Opts s;
        s.enabled = false;
        s.hint = "Protecting a save from being replaced is not part of this client yet.";
        s.why_disabled = s.hint;
        ui.button("loadgame/save", ui.at(rp(497, 687, 215, 36)), "Save", ButtonKind::Normal, s);
        const bool can = cur && cur->readable && !cur->map_missing && !cur->foreign;
        Opts o;
        o.enabled = can;
        o.trigger = "LoadButton";
        o.hint = "Load the saved game and play on.";
        o.why_disabled = !cur ? "Select a saved game first." : cur->foreign ? "This client cannot load the installed game's saved games yet." : (!cur->readable ? "This file does not read as a saved game." : "Its map is not in the map library.");
        if ((ui.button("loadgame/load", ui.at(rp(727, 687, 215, 36)), "Load", ButtonKind::Primary, o) || (load_now && can)) && can) {
            if (!ctx.resume_save(cur->path, "LoadButton")) ctx.fx.toast("That saved game could not be read.", true);
        }
        Opts c;
        c.trigger = "CancelButton";
        c.hint = "Close the window (Esc).";
        if (ui.button("loadgame/close", ui.at(rp(1053, 687, 233, 36)), "Close", ButtonKind::Normal, c)) ctx.router.cancel();
    }
    if (ui.escape_pending()) {
        ui.use_escape();
        ctx.router.cancel();
    }
    toasts(ui, ctx);
    return true;
}

}
