#include "omc/app/recording_list.hpp"
#include "omc/app/shell_screens.hpp"
#include "omc/app/shell_scene_lease.hpp"
#include "omc/platform/file.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <utility>
#include <vector>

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
    const SceneLease lease(base);
    RetailGlue::Scene& s = lease.scene();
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
        ui.state().num["loadgame/lost"] = 0;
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

namespace {

namespace box {

struct B {
    float x, y, w, h;
};

constexpr B kWindow{210, 98, 1118, 668};
constexpr B kFilter{255, 214, 228, 40};
constexpr float kFilterStep = 52.5f;
constexpr B kPath{506, 223, 446, 37};
constexpr B kNewFolder{955, 223, 44, 36};
constexpr B kShowAll{1005, 223, 44, 36};
constexpr B kNameHead{506, 268, 308, 27};
constexpr B kDateHead{814, 268, 228, 27};
constexpr float kRowsTop = 298.0f, kRowStep = 25.0f, kDateRight = 1026.0f;
constexpr float kLoadListEnd = 685.0f, kSaveListEnd = 605.0f;
constexpr B kDelete{941, 690, 44, 36};
constexpr B kKeepReplay{994, 690, 44, 36};
constexpr B kName{512, 674, 520, 50};
constexpr B kDetails{1057, 180, 233, 540};
constexpr B kPicture{1070, 324, 197, 112};
constexpr float kDifficultyY = 472.0f;
constexpr B kCancel{250, 725, 148, 30};
constexpr B kConfirm{1143, 725, 146, 30};

}

layout::R measured(const box::B& b) {
    constexpr float k = 2136.0f / 1536.0f;
    return layout::R{b.x * k, b.y * k, b.w * k, b.h * k};
}

void move_frame(RetailGlue::Scene& s, int frame, const Rect& to) {
    if (frame < 0) return;
    const std::size_t f = std::size_t(frame);
    const float k = s.scale();
    const ui::Rect from = s.frames[f].rect;
    const ui::Rect t{float(to.x0) / k, float(to.y0) / k, float(to.w()) / k, float(to.h()) / k};
    const auto map = [](float v, float r0, float rw, float t0, float tw) {
        const float lo = v - r0, hi = r0 + rw - v;
        return lo <= hi ? t0 + lo : t0 + tw - hi;
    };
    for (std::size_t j = f; j < s.frames.size(); ++j) {
        if (j > f && s.frames[j].depth <= s.frames[f].depth) break;
        ui::Rect& r = s.frames[j].rect;
        const float x0 = map(r.x, from.x, from.w, t.x, t.w), x1 = map(r.x + r.w, from.x, from.w, t.x, t.w);
        const float y0 = map(r.y, from.y, from.h, t.y, t.h), y1 = map(r.y + r.h, from.y, from.h, t.y, t.h);
        r = ui::Rect{x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
    }
}

std::string save_problem(const ShellCtx::RecordingRow& r) {
    if (!r.readable) return r.reason.empty() ? "The file cannot be read." : r.reason;
    if (r.map_missing) return "Its map is not in the map library.";
    if (r.foreign) return "This client cannot load the installed game's saved games yet.";
    return std::string();
}

std::string version_note(const ShellCtx& ctx, const ShellCtx::RecordingRow& r) {
    return save_version_old() || r.foreign || !r.readable ? std::string() : save_version_text(r.version, ctx.version());
}

std::string lower_name(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

class SaveWindowArt {
  public:
    SaveWindowArt(Ui& ui, ShellCtx& ctx, const std::string& title) : ui_(ui) {
        rg_ = dialog_frame_old() ? nullptr : ctx.retail();
        const RetailGlue::Scene* base = rg_ ? rg_->scene("LoadGameDialog/LoadGameDialog", ui.view_w(), ui.view_h()) : nullptr;
        const Rect win = ui.at(measured(box::kWindow));
        ui.publish_region("loadgame/window", win, title);
        if (!base) {
            rg_ = nullptr;
            lease_.take(nullptr);
            ui.fill(win, theme::Rgb{2, 8, 18}, 235);
            ui.edge(win, theme::Rgb{40, 110, 190}, 2.0f);
            return;
        }
        lease_.take(base);
        place_button_icon(*rg_, s_, "NewFolderButton", "@UI/Glues_Icons_NewFolder");
        place_button_icon(*rg_, s_, "ExploreFileButton", "@UI/Glues_Icons_ViewInFolder");
        keep("BackgroundFrame", win);
    }

    bool button(const std::string& id, const char* frame, const char* label, const box::B& b, ButtonKind kind, const Opts& o, bool on = false) {
        const Rect r = ui_.at(measured(b));
        if (!rg_ || !frame || rg_->find(s_, frame) < 0) {
            late_.push_back([this, id, label, r, kind, o, on] {
                const bool hit = ui_.button(id, r, label, kind, o);
                if (on) ui_.edge(r, theme::Rgb{120, 200, 255}, 2.0f);
                return hit;
            });
            late_ids_.push_back(id);
            return false;
        }
        Ui::BareLook bl;
        const bool hit = ui_.bare_button(id, r, label[0] ? label : id, o, &bl);
        keep(frame, r);
        if (const int t = rg_->find(s_, "Label", frame); t >= 0 && label[0]) {
            const bool own = kind == ButtonKind::Primary && !caption_old();
            s_.frames[std::size_t(t)].text = own ? "" : label;
            s_.props[std::size_t(t)].has_text = true;
            if (own) captions_.push_back({r, label, o.enabled});
        }
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        lk.disabled = !o.enabled;
        lk.toggled = on ? 1.0f : 0.0f;
        looks_[frame] = lk;
        rings_.emplace_back(r, bl.focused);
        return hit;
    }

    std::string paint() {
        if (rg_) {
            if (std::vector<std::uint8_t>* out = ui_.canvas())
                rg_->paint(s_, *out, ui_.view_w(), ui_.view_h(),
                           [this](const std::string& owner) {
                               auto it = looks_.find(owner);
                               return it != looks_.end() ? it->second : ui::FrameLook{};
                           },
                           [this](const ui::SolvedFrame& f) { return (f.name == "TitleLabel" && !caption_old()) || (!kept_.count(f.name) && !kept_.count(f.parent) && !above_.count(f.name)); });
            for (const Caption& c : captions_)
                ui_.text(c.at, c.text, v2::kLabel, c.enabled ? theme::Rgb{255, 214, 150} : theme::Rgb{120, 90, 60}, Align::Centre);
            for (const auto& [r, focused] : rings_) ui_.focus_outline(r, focused);
        }
        std::string hit;
        for (std::size_t i = 0; i < late_.size(); ++i)
            if (late_[i]()) hit = late_ids_[i];
        return hit;
    }

  private:
    struct Caption {
        Rect at;
        std::string text;
        bool enabled;
    };
    static bool caption_old() {
        static const bool old = std::getenv("OMC_SAVE_CAPTION_OLD") != nullptr;
        return old;
    }

    void keep(const char* frame, const Rect& to) {
        const int i = rg_->find(s_, frame);
        if (i < 0) return;
        kept_.insert(frame);
        int d = s_.frames[std::size_t(i)].depth;
        s_.props[std::size_t(i)].hidden = false;
        for (std::size_t j = std::size_t(i) + 1; j < s_.frames.size() && s_.frames[j].depth > d; ++j)
            if (s_.frames[j].parent == frame) s_.props[j].hidden = false;
        for (std::size_t a = std::size_t(i); a-- > 0 && d > 0;)
            if (s_.frames[a].depth < d) {
                s_.props[a].hidden = false;
                above_.insert(s_.frames[a].name);
                d = s_.frames[a].depth;
            }
        move_frame(s_, i, to);
    }

    Ui& ui_;
    RetailGlue* rg_ = nullptr;
    SceneLease lease_;
    RetailGlue::Scene& s_ = lease_.scene();
    std::set<std::string> kept_, above_;
    std::map<std::string, ui::FrameLook> looks_;
    std::vector<std::pair<Rect, bool>> rings_;
    std::vector<Caption> captions_;
    std::vector<std::function<bool()>> late_;
    std::vector<std::string> late_ids_;
};

using Rows = std::vector<ShellCtx::RecordingRow>;

struct SaveView {
    bool save;
    std::string title;
    int& tab;
    std::string& name;
    Rows rows = {};
    int sel = -1;
    const ShellCtx::RecordingRow* cur = nullptr;
    std::string problem = {};
    bool own = false;
    std::string pressed = {};
    bool load_now = false;
};

Rows rows_of_tab(const Rows& all, int tab) {
    Rows rows;
    for (const ShellCtx::RecordingRow& r : all) {
        const bool automatic = r.autosave || (r.foreign && is_autosave(r));
        const bool own_melee = !r.foreign && !automatic && r.kind.empty();
        if (tab == 0 || (tab == 1 && r.kind == "Campaign" && !automatic) || (tab == 2 && (r.kind == "Multiplayer" || own_melee)) ||
            (tab == 3 && r.kind == "Challenge") || (tab == 4 && automatic))
            rows.push_back(r);
    }
    std::stable_sort(rows.begin(), rows.end(), [](const ShellCtx::RecordingRow& a, const ShellCtx::RecordingRow& b) {
        return a.other_campaign != b.other_campaign ? b.other_campaign : a.other_campaign && a.campaign > b.campaign;
    });
    return rows;
}

void press(SaveWindowArt& art, SaveView& v, const std::string& id, const char* frame, const char* label, const box::B& b, ButtonKind kind, const Opts& o, bool on = false) {
    if (art.button(id, frame, label, b, kind, o, on)) v.pressed = id;
}

void tab_buttons(SaveWindowArt& art, SaveView& v) {
    static const char* const kFrames[] = {"RecentButton", "CampaignButton", "MultiplayerButton", "ChallengeButton", "AutoSaveButton"};
    for (int i = 0; i < 5; ++i) {
        Opts o;
        o.hint = std::string("Show ") + kTabs[i] + " saved games.";
        box::B b = box::kFilter;
        b.y += box::kFilterStep * float(i);
        press(art, v, std::string("loadgame/tab/") + kTabs[i], kFrames[i], kTabs[i], b, ButtonKind::Normal, o, i == v.tab);
    }
}

void folder_buttons(ShellCtx& ctx, SaveWindowArt& art, SaveView& v) {
    Opts o;
    o.enabled = false;
    o.why_disabled = o.hint = "Folders are not used here.";
    press(art, v, "loadgame/new_folder", "NewFolderButton", "+", box::kNewFolder, ButtonKind::Ghost, o);
    std::error_code ec;
    o.enabled = !ctx.saves_dir().empty() && ctx.has_folder_opener() && std::filesystem::is_directory(omc::platform::u8path(ctx.saves_dir()), ec);
    o.hint = "Show the saved games folder in the file browser.";
    o.why_disabled = "The folder cannot be shown here.";
    press(art, v, "loadgame/open_folder", "ExploreFileButton", "[]", box::kShowAll, ButtonKind::Ghost, o);
}

void file_buttons(ShellCtx& ctx, SaveWindowArt& art, SaveView& v) {
    Opts o;
    o.enabled = v.own;
    o.hint = "Delete the selected saved game.";
    o.why_disabled = v.cur ? "This file belongs to the installed game." : v.problem;
    press(art, v, "loadgame/delete", nullptr, "Del", box::kDelete, ButtonKind::Ghost, o);
    o.enabled = v.own && v.cur->readable && !ctx.replays_dir().empty();
    o.hint = "Keep the selected saved game as a replay.";
    o.why_disabled = v.own && !v.cur->readable ? v.problem : v.own ? "No replays folder is configured." : o.why_disabled;
    press(art, v, "loadgame/keep_replay", nullptr, "Rep", box::kKeepReplay, ButtonKind::Ghost, o);
}

void close_buttons(SaveWindowArt& art, SaveView& v) {
    Opts o;
    o.trigger = "CancelButton";
    o.hint = "Close the window (Esc).";
    press(art, v, "loadgame/close", "CloseButton", "Cancel", box::kCancel, ButtonKind::Normal, o);
    Opts c;
    if (!v.save) c.trigger = "LoadButton";
    c.enabled = v.save ? !v.name.empty() : v.problem.empty();
    c.hint = v.save ? "Save the game under this name." : "Load the saved game and play on.";
    c.why_disabled = v.save ? "Enter a name first." : v.problem;
    press(art, v, "loadgame/confirm", "AcceptButton", v.save ? "Save" : "Load", box::kConfirm, ButtonKind::Primary, c);
}

void list_heads(Ui& ui, const SaveView& v, const Rect& name_head, const Rect& date_head) {
    ui.text(ui.at(measured({253, 158, 228, 32})), v.title, v2::kH3, v2::kTextHi, Align::Centre);
    const Rect path = ui.at(measured(box::kPath));
    panel_look(ui, path);
    ui.publish_region("loadgame/path", path);
    ui.text(Rect{path.x0 + ui.px(12.0f), path.y0, path.x1, path.y1}, v.tab == 0 ? std::string("Saved games of every kind") : std::string(kTabs[v.tab]), v2::kSmall,
            theme::Rgb{120, 190, 255});
    panel_look(ui, name_head);
    panel_look(ui, date_head);
    ui.publish_region("loadgame/head/name", name_head);
    ui.publish_region("loadgame/head/date", date_head);
    ui.text(Rect{name_head.x0 + ui.px(12.0f), name_head.y0, name_head.x1, name_head.y1}, "Name", v2::kLabel, v2::kTextHi);
    ui.text(Rect{date_head.x0 + ui.px(12.0f), date_head.y0, date_head.x1, date_head.y1}, "Date", v2::kLabel, v2::kTextHi);
}

void save_rows(Ui& ui, ShellCtx& ctx, SaveView& v, const Rect& list, const Rect& name_head, const Rect& date_head) {
    const int date_x1 = ui.at(measured({0, 0, box::kDateRight, 1})).x1;
    const int pitch = std::max(1, ui.at(measured({0, 0, 1, box::kRowStep})).h());
    int moved = v.sel;
    const Ui::Range range = ui.list("loadgame/list", list, int(v.rows.size()), pitch, pitch, 1, moved);
    bool picked = moved != v.sel && moved >= 0 && moved < int(v.rows.size());
    if (picked) v.sel = moved;
    for (int i = range.first; i < range.first + range.count; ++i) {
        const ShellCtx::RecordingRow& r = v.rows[std::size_t(i)];
        const Rect rr = ui.list_item_rect(i);
        const std::string bad = save_problem(r);
        Opts o;
        const std::string other = version_note(ctx, r);
        o.hint = !bad.empty() ? bad : !other.empty() ? other : r.name;
        if (ui.item("loadgame/row/" + r.name, rr, i == v.sel, "", o)) {
            v.sel = i;
            picked = true;
            v.load_now = pressed_twice(ui.double_clicked(), r.path, ui.state().str["loadgame/kept"]);
        }
        const theme::Rgb c = !bad.empty() ? theme::Rgb{214, 110, 90} : i == v.sel ? v2::kTextHi : v2::kTextBody;
        const int icon = ui.px(34.0f);
        if (const IconAtlas::Icon* ic = file_row_icon(ctx, r, true)) ui.picture(Rect{rr.x0 + ui.px(8.0f), rr.y0, rr.x0 + ui.px(8.0f) + icon, rr.y1}, ic);
        const std::string mark = !other.empty() ? save_version_mark(compare_save_version(r.version, ctx.version())) : r.other_campaign ? "Other campaign" : "";
        const int mark_x0 = name_head.x1 - (mark.empty() ? 0 : ui.text_width(mark, v2::kSmall) + ui.px(16.0f));
        if (!mark.empty()) ui.text(Rect{mark_x0, rr.y0, name_head.x1, rr.y1}, mark, v2::kSmall, v2::kWarn, Align::Right);
        ui.text(Rect{rr.x0 + ui.px(16.0f) + icon, rr.y0, mark_x0, rr.y1}, (bad.empty() ? "" : "! ") + r.name, v2::kSmall, c);
        ui.text(Rect{date_head.x0, rr.y0, date_x1, rr.y1}, short_date(r.date), v2::kSmall, c, Align::Right);
    }
    ui.list_end();
    ui.scrollbar("loadgame/list", Rect{list.x1 - ui.px(8.0f), list.y0, list.x1, list.y1});
    if (picked && v.save && !v.rows[std::size_t(v.sel)].foreign && !v.rows[std::size_t(v.sel)].autosave) v.name = v.rows[std::size_t(v.sel)].name;
}

void problem_lines(Ui& ui, const std::string& problem, theme::Rgb ink) {
    std::string rest = problem;
    for (float y = 510.0f; !rest.empty() && y < 640.0f; y += 24.0f) {
        std::size_t cut = rest.size();
        while (cut > 0 && ui.text_width(rest.substr(0, cut), v2::kSmall) > ui.at(measured({1070, y, 212, 22})).w()) {
            const std::size_t sp = rest.rfind(' ', cut - 1);
            if (sp == std::string::npos || sp == 0) break;
            cut = sp;
        }
        ui.text(ui.at(measured({1070, y, 212, 22})), rest.substr(0, cut), v2::kSmall, ink);
        rest = cut < rest.size() ? rest.substr(cut + 1) : std::string();
    }
}

void save_details(Ui& ui, ShellCtx& ctx, const SaveView& v) {
    const Rect details = ui.at(measured(box::kDetails));
    panel_look(ui, details);
    ui.publish_region("loadgame/details", details);
    const ShellCtx::RecordingRow* cur = v.cur;
    if (!cur) return;
    const Rect picture = ui.at(measured(box::kPicture));
    ui.publish_region("loadgame/picture", picture);
    const IconAtlas::Icon* shot = !cur->image.empty() ? ctx.data_image(cur->image) : nullptr;
    const int map_index = ctx.map_by_title(cur->map);
    if (shot) ui.image(picture, shot, draw::Fit::Cover, "", 0.0f);
    else ui.image(picture, map_index >= 0 ? ctx.map_preview(map_index) : nullptr, draw::Fit::Contain, cur->map_missing ? "Map missing" : "No picture", 2.0f);
    const auto line = [&](float y, const std::string& text, theme::Rgb c) { ui.text(ui.at(measured({1070, y, 212, 22})), text, v2::kSmall, c); };
    line(192, cur->name, v2::kTextHi);
    if (cur->readable) {
        char dur[32];
        const long long secs = cur->ticks / std::max(1, ctx.ticks_per_second());
        std::snprintf(dur, sizeof dur, "%lld:%02lld", secs / 60, secs % 60);
        if (!cur->foreign || cur->ticks > 0) line(236, std::string("Duration: ") + dur, v2::kTextBody);
        if (!cur->version.empty()) line(262, "Version: " + std::string(cur->old_build ? "Old " : "") + cur->version, v2::kTextBody);
        if (cur->other_campaign) line(288, "Campaign " + cur->campaign, v2::kTextBody);
        if (!cur->map.empty()) line(442, cur->map, v2::kTextBody);
        if (!cur->difficulty.empty()) line(box::kDifficultyY, "Difficulty: " + cur->difficulty, v2::kTextBody);
    }
    if (!v.problem.empty()) problem_lines(ui, v.problem, theme::Rgb{214, 110, 90});
    else problem_lines(ui, version_note(ctx, *cur), v2::kWarn);
}

using Steps = std::function<void()>;

void save_pressed(Ui& ui, ShellCtx& ctx, SaveView& v, const Rows& all, const Steps& store, const Steps& leave) {
    UiState& st = ui.state();
    const std::string& pressed = v.pressed;
    if (pressed.rfind("loadgame/tab/", 0) == 0) {
        for (int i = 0; i < 5; ++i)
            if (pressed == std::string("loadgame/tab/") + kTabs[i] && i != v.tab) {
                v.tab = i;
                st.num["loadgame/sel"] = -1;
                st.num["loadgame/lost"] = 0;
                st.scroll_px["loadgame/list"] = 0;
            }
    } else if (pressed == "loadgame/open_folder") {
        if (!ctx.open_folder(ctx.saves_dir())) ctx.fx.toast("The folder could not be opened.", true);
    } else if (pressed == "loadgame/delete") {
        ui.open_modal("loadgame/ask_delete");
        st.str["loadgame/asked"] = v.cur->path;
    } else if (pressed == "loadgame/keep_replay") {
        const bool kept = ctx.copy_save_to_replays(v.cur->path);
        ctx.fx.toast(kept ? "Saved to the replays." : "The replay could not be written.", !kept);
    } else if (v.save && pressed == "loadgame/confirm") {
        static const bool listed_only = std::getenv("OMC_SAVE_TAKEN_OLD") != nullptr;
        std::error_code none;
        bool taken = !listed_only && std::filesystem::exists(omc::platform::u8path(ctx.saves_dir() + "/" + v.name + ".omcorders"), none);
        for (const ShellCtx::RecordingRow& r : all) taken = taken || (!r.foreign && !r.autosave && lower_name(r.name) == lower_name(v.name));
        if (taken) ui.open_modal("loadgame/ask_replace");
        else store();
    } else if (!v.save && (pressed == "loadgame/confirm" || v.load_now)) {
        const ShellCtx::RecordingRow* r = v.sel >= 0 ? &v.rows[std::size_t(v.sel)] : nullptr;
        std::string why = r ? save_problem(*r) : v.problem;
        if (why.empty() && !ctx.resume_save(r->path, "LoadButton", &why) && why.empty()) why = "That saved game could not be read.";
        if (!why.empty()) ctx.fx.toast(why, true);
    } else if (pressed == "loadgame/close") {
        leave();
    }
}

bool save_window(Ui& ui, ShellCtx& ctx) {
    UiState& st = ui.state();
    const bool over_match = ctx.saves_over_match();
    const bool save = over_match && st.num["loadgame/save"] != 0;
    SaveView v{save, save ? "SAVE GAME" : "LOAD GAME", st.num["loadgame/tab"], st.str["loadgame/name"]};
    chrome(ui, ctx, v.title, menu_chrome_flags());
    ui.fill(ui.view(), theme::Rgb{0, 0, 0}, 150);
    v.tab = std::clamp(v.tab, 0, 4);
    if (save && st.num["loadgame/named"] == 0) {
        st.num["loadgame/named"] = 1;
        if (v.name.empty()) v.name = ctx.match_title();
    }
    const auto leave = [&] {
        st.num["loadgame/named"] = 0;
        v.name.clear();
        st.num["loadgame/lost"] = 0;
        st.edit_field.clear();
        if (over_match) ctx.router.follow("SavesCloseButton");
        else ctx.router.cancel();
    };

    const Rows all = ctx.recordings(true);
    v.rows = rows_of_tab(all, v.tab);
    std::string& kept = st.str["loadgame/kept"];
    int& lost = st.num["loadgame/lost"];
    v.sel = chosen_row(v.rows, st.num.count("loadgame/sel") ? st.num["loadgame/sel"] : -1, kept, lost);
    if (v.sel < 0 && !v.rows.empty() && !save && !lost) v.sel = 0;
    v.cur = v.sel >= 0 ? &v.rows[std::size_t(v.sel)] : nullptr;
    v.problem = v.cur ? save_problem(*v.cur) : "Select a saved game first.";
    v.own = v.cur && !v.cur->foreign;
    if (!row_choice_old() && st.modal == "loadgame/ask_delete" && (!v.cur || v.cur->path != st.str["loadgame/asked"])) st.modal.clear();

    SaveWindowArt art(ui, ctx, v.title);
    tab_buttons(art, v);
    folder_buttons(ctx, art, v);
    if (!save) file_buttons(ctx, art, v);
    close_buttons(art, v);
    if (const std::string hit = art.paint(); !hit.empty()) v.pressed = hit;

    const Rect name_head = ui.at(measured(box::kNameHead)), date_head = ui.at(measured(box::kDateHead));
    list_heads(ui, v, name_head, date_head);

    const Rect list = ui.at(measured({506, box::kRowsTop, 536, (save ? box::kSaveListEnd : box::kLoadListEnd) - box::kRowsTop}));
    ui.publish_region("loadgame/rows", list);
    if (!v.rows.empty()) save_rows(ui, ctx, v, list, name_head, date_head);
    kept = path_to_keep(v.rows, v.sel, ctx.recordings_fresh(), kept);
    st.num["loadgame/sel"] = v.sel;
    if (save) {
        Opts o;
        o.hint = "The name of the saved game.";
        ui.text_field("loadgame/name", ui.at(measured(box::kName)), v.name, 60, "Name", o);
    }

    save_details(ui, ctx, v);

    const auto store = [&] {
        std::string why;
        if (ctx.save_as(v.name, &why).empty()) {
            ctx.fx.toast(why, true);
            return;
        }
        leave();
    };
    save_pressed(ui, ctx, v, all, store, leave);
    if (st.modal == "loadgame/ask_delete" && confirm(ui, "loadgame/ask_delete", "DELETE", "Delete this saved game?", "Keep", "Delete", true) == Confirm::Yes && v.own) {
        const std::string asked = row_choice_old() ? v.cur->path : st.str["loadgame/asked"];
        if (!ctx.delete_recording(asked)) ctx.fx.toast("The file could not be deleted.", true);
        st.num["loadgame/sel"] = -1;
    }
    if (st.modal == "loadgame/ask_replace" &&
        confirm(ui, "loadgame/ask_replace", "REPLACE", "A saved game with this name exists.\nReplace it?", "Keep", "Replace", true) == Confirm::Yes)
        store();
    if (ui.escape_pending() && st.modal.empty()) {
        ui.use_escape();
        leave();
    }
    toasts(ui, ctx);
    return true;
}

}

namespace {

struct TextWindow {
    const char* id;
    const char* title;
    const char* choice;
    const char* choice_hint;
    const char* close;
};

bool text_window(Ui& ui, std::string& text, bool start, const TextWindow& w) {
    const std::string kId = w.id;
    if (text.empty()) return false;
    UiState& st = ui.state();
    if (st.modal.empty() && ui.input()) ui.open_modal(kId);
    if (st.modal != kId) return false;
    const layout::R box{746.0f, 400.0f, 640.0f, 400.0f}, body{794.0f, 492.0f, 544.0f, 184.0f}, close{start ? 1074.0f : 934.0f, 696.0f, 264.0f, 72.0f}, again{794.0f, 696.0f, 264.0f, 72.0f};
    const std::vector<FluidSpan> spans = ui.fluid_spans();
    const std::vector<Ui::Remap> boxes = ui.remaps();
    ui.remap({});
    ui.fluid_centred(box.x, box.x + box.w);
    bool chosen = false, done = !ui.modal_begin(kId, ui.at(box), w.title);
    if (!done) {
        const Rect all = ui.at(body);
        ui.publish_region(kId + "/text", all, text);
        int y = all.y0;
        for (std::size_t at = 0; at < text.size();) {
            const std::size_t end = std::min(text.find('\n', at), text.size());
            y += text_block(ui, Rect{all.x0, y, all.x1, all.y1}, text.substr(at, end - at), v2::kBody, v2::kTextBody, ui.px(32.0f)) + ui.px(8.0f);
            at = end + 1;
        }
        Opts o, first;
        o.hint = "Enter";
        first.hint = w.choice_hint;
        chosen = start && ui.button(kId + "/start", ui.at(again), w.choice, ButtonKind::Normal, first);
        done = ui.button(kId + "/close", ui.at(close), w.close, ButtonKind::Primary, o) || chosen;
        ui.modal_end();
        if (done) ui.close_modal();
    }
    ui.fluid(spans);
    ui.remap(boxes);
    if (done) text.clear();
    return chosen;
}

}

bool load_failed_window(Ui& ui, std::string& text, bool start) {
    return text_window(ui, text, start, {"loadgame/failed", "SAVED GAME NOT LOADED", "Load the start",
                                         "Begin this mission again as it was when the save was started.", "Close"});
}

bool load_question_window(Ui& ui, std::string& text) {
    return text_window(ui, text, true, {"loadgame/lost", "RUNNING GAME NOT SAVED", "Load anyway",
                                        "Leave the running game without saving it.", "Stay"});
}

// The window the game opens for saved games: filter buttons on the left, the list of saves with name and date,
// the details of the chosen one with its map picture, SAVE / LOAD / CLOSE below. The client has no way to protect
// a save, so SAVE stays off. Campaign and Challenge hold nothing until the client writes such saves.
bool screen_load_game(Ui& ui, ShellCtx& ctx) {
    if (!save_window_old()) return save_window(ui, ctx);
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
            st.num["loadgame/lost"] = 0;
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
    std::string& kept = st.str["loadgame/kept"];
    int& lost = st.num["loadgame/lost"];
    sel = chosen_row(rows, sel, kept, lost);
    if (sel < 0 && !rows.empty() && !load_first_old() && !lost) sel = 0;  // the game opens with the first save chosen
    bool load_now = false;
    if (!rows.empty()) {
        const Rect vp = ui.at(rp(509, 234, 470, 420));
        const int flat_h = ui.px(rp(0, 0, 0, 36).h), row_h = ui.touch_row(flat_h), pitch = ui.px(rp(0, 0, 0, 40).h) + row_h - flat_h;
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
                load_now = pressed_twice(ui.double_clicked(), r.path, kept);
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
    kept = path_to_keep(rows, sel, ctx.recordings_fresh(), kept);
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
