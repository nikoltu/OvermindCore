#include "omc/app/shell_screens.hpp"
#include "omc/app/shell_scene_lease.hpp"
#include "omc/platform/file.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <utility>

#include "omc/app/front_end.hpp"
#include "omc/app/match_leave.hpp"
#include "omc/app/match_stats_view.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/app/score_pages.hpp"
#include "omc/app/shell_retail.hpp"

namespace omc::app::shell {

bool score_glue_old() {
    static const bool old = std::getenv("OMC_SCORE_GLUE_OLD") != nullptr;
    return old;
}

namespace {

Rect to_rect(const ui::Rect& r) {
    return Rect{int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h))};
}

bool score_old_layout() {
    static const bool old = std::getenv("OMC_SCORE_TABS_OLD") != nullptr;
    return old;
}

bool under(const RetailGlue::Scene& s, std::size_t j, int root) {
    if (root < 0 || j <= std::size_t(root)) return false;
    const int d = s.frames[std::size_t(root)].depth;
    for (std::size_t k = std::size_t(root) + 1; k <= j && k < s.frames.size(); ++k)
        if (s.frames[k].depth <= d) return false;
    return true;
}

void move_frame(RetailGlue::Scene& s, int root, float dx, float dw = 0.0f) {
    if (root < 0) return;
    for (std::size_t j = std::size_t(root); j < s.frames.size() && (j == std::size_t(root) || under(s, j, root)); ++j) {
        s.frames[j].rect.x += dx;
        s.frames[j].rect.w += dw;
    }
}

void settle_tabs(RetailGlue& rg, RetailGlue::Scene& s) {
    float x = -1.0f;
    for (int i = 0; i < int(ScorePage::Count); ++i) {
        const char* name = score_page_info(ScorePage(i)).button;
        const int b = rg.find(s, name);
        const int l = rg.find(s, "Label", name);
        if (b < 0 || l < 0) continue;
        const ui::Rect r = s.frames[std::size_t(b)].rect;
        if (x < 0.0f) x = r.x;
        const float w = 39.0f + std::max(130.0f, std::ceil(rg.text_width(s.frames[std::size_t(l)].text, s.props[std::size_t(l)].style, s.scale())));
        move_frame(s, b, x - r.x, w - r.w);
        x += w - 4.0f;
    }
}

struct MatchAverages {
    bool have = false;
    int unspent[2] = {0, 0}, capped[2] = {0, 0}, apm[2] = {0, 0};
};

MatchAverages match_averages(const StatLog& log, const int seats[2], long long secs) {
    MatchAverages a;
    if (log.empty() || log.points() == 0) return a;
    for (int i = 0; i < 2; ++i) {
        const int p = seats[i];
        if (p < 0 || std::size_t(p) >= log.players.size()) return a;
        a.unspent[i] = int(std::lround(log.total(p, StatTotal::AverageUnspentMinerals) + log.total(p, StatTotal::AverageUnspentVespene)));
        a.capped[i] = int(std::lround(double(secs) * log.total(p, StatTotal::SupplyCapped) / 100.0));
        a.apm[i] = int(std::lround(log.total(p, StatTotal::ActionsPerMinute)));
    }
    a.have = true;
    return a;
}

void draw_player_table(std::vector<std::uint8_t>& out, const Ui& ui, RetailGlue& rg, const Rect& table, float k, ScorePage page,
                       const std::vector<ScoreRow>& score, const std::string& player, const std::string& rival, int workers[2], const MatchAverages& averages,
                       const int* races) {
    struct Column {
        std::string id, text;
        int value[2] = {0, 0};
        bool clock = false;
    };
    const std::uint32_t w = ui.view_w(), h = ui.view_h();
    std::vector<Column> cols;
    const auto add = [&](const std::string& from, const std::string& id, const std::string& own, bool swap) {
        for (const ScoreRow& r : score) {
            if (r.id != from) continue;
            Column c{id, rg.text("@ScoreResult/Name/" + id), {r.value[swap ? 1 : 0], r.value[swap ? 0 : 1]}};
            if (c.text.empty()) c.text = own;
            cols.push_back(c);
        }
    };
    if (page == ScorePage::Units) {
        add("UnitsProduced", "UnitsTrained", "Units Trained", false);
        add("UnitsLostCount", "KilledUnitCount", "Killed Unit Count", true);
        add("StructuresBuiltCount", "StructuresBuilt", "Structures Built", false);
        add("StructuresLostCount", "StructuresRazedCount", "Structures Razed Count", true);
    } else if (page == ScorePage::Performance && workers) {
        const auto pair = [&](const int (&v)[2]) { return std::pair<int, int>{averages.have ? v[0] : -1, averages.have ? v[1] : -1}; };
        const auto unspent = pair(averages.unspent), capped = pair(averages.capped), acted = pair(averages.apm);
        cols.push_back({"AverageUnspentResources", "Average Unspent Resources", {unspent.first, unspent.second}});
        cols.push_back({"TimeSupplyCapped", "Time Supply Capped", {capped.first, capped.second}, true});
        cols.push_back({"WorkersCreated", "Workers Created", {workers[0], workers[1]}});
        const std::string apm = rg.text("@UI/PlayerStatAPM");
        cols.push_back({"APM", apm.empty() ? std::string("APM") : apm, {acted.first, acted.second}});
    } else {
        add("MineralsCurrent", "MineralsCurrent", "Minerals", false);
        add("VespeneCurrent", "VespeneCurrent", "Vespene", false);
        if (page == ScorePage::Summary) {
            add("UnitsProduced", "UnitsProduced", "Units Produced", false);
            add("StructuresBuiltCount", "StructuresBuiltCount", "Structures Built", false);
        }
        add("UnitsLostCount", "UnitsLostCount", "Units Lost", false);
        add("StructuresLostCount", "StructuresLostCount", "Structures Lost", false);
    }
    if (cols.empty()) return;
    const ui::FrameLook none;
    const auto px = [&](float x, float y) { return std::pair<int, int>{table.x0 + int(std::lround(x * k)), table.y0 + int(std::lround(y * k))}; };
    const auto label = [&](float x, float y, float lw, float lh, const std::string& text, const char* style) {
        const auto a = px(x, y), b = px(x + lw, y + lh);
        rg.draw_label(out, w, h, a.first, a.second, b.first, b.second, text, style, k, none, 1.0f);
    };
    const float first = 466.0f, step = 980.0f / float(cols.size()), cell = step - 5.0f;
    label(16.0f, 5.0f, 100.0f, 42.0f, "Team", "ScoreScreenTableHeader");
    label(116.0f, 5.0f, 350.0f, 42.0f, "Player", "ScoreScreenTableHeader");
    for (std::size_t c = 0; c < cols.size(); ++c) label(first + step * float(c), 5.0f, cell, 42.0f, cols[c].text, "ScoreScreenTableHeader");
    const ui::PaintImage row = rg.image("@UI/SC2_UI_Battlenet_Glue_Arcade_MainListItem_Normal");
    ui::PaintTarget t;
    t.rgba = &out;
    t.w = w;
    t.h = h;
    const float section = page == ScorePage::Performance && workers ? 44.0f : 0.0f;
    if (section > 0.0f) label(16.0f, 49.0f, 420.0f, section, "This Match", "ScoreScreenTableHeader");
    for (int i = 0; i < 2; ++i) {
        const float y = 49.0f + section + 57.0f * float(i);
        const auto a = px(16.0f, y), b = px(16.0f + 1445.0f, y + 52.0f);
        if (row.ok()) ui::blit_frame(t, a.first, a.second, b.first, b.second, row, ui::SliceKind::NineSlice, false, k, 255, 255, 255, 1.0f, false);
        label(16.0f, y, 100.0f, 52.0f, std::to_string(i + 1), "ScoreScreenProgressLabel");
        const float icon = races ? 47.0f : 0.0f;
        if (const ui::PaintImage face = races ? rg.image(score_race_icon(races[i])) : ui::PaintImage{}; face.ok()) {
            const auto f0 = px(116.0f, y + 4.0f), f1 = px(153.0f, y + 48.0f);
            ui::blit_frame(t, f0.first, f0.second, f1.first, f1.second, face, ui::SliceKind::Stretch, false, k, 255, 255, 255, 1.0f, false);
        }
        label(116.0f + icon, y, 350.0f - icon, 52.0f, i == 0 ? player : rival, "ScoreScreenPlayerLabel");
        for (std::size_t c = 0; c < cols.size(); ++c) {
            const float x = first + step * float(c) + 8.0f, cw = cell - 16.0f;
            const int most = std::max({1, cols[c].value[0], cols[c].value[1]});
            const auto p0 = px(x, y + 8.0f), p1 = px(x + cw, y + 44.0f), p2 = px(x + cw * float(std::max(0, cols[c].value[i])) / float(most), y + 44.0f);
            draw::fill_a(out, w, h, p0.first, p0.second, p1.first, p1.second, 0, 0, 0, 200);
            draw::fill_a(out, w, h, p0.first, p0.second, p2.first, p2.second, 10, 40, 82, 255);
            const int value = cols[c].value[i];
            std::string shown = value < 0 ? std::string("-") : std::to_string(value);
            if (cols[c].clock && value > 0) shown = std::to_string(value / 60) + (value % 60 < 10 ? ":0" : ":") + std::to_string(value % 60);
            label(x, y, cw, 52.0f, shown, "ScoreScreenProgressLabel");
        }
    }
}

void settle_header(RetailGlue& rg, RetailGlue::Scene& s, const std::string& map) {
    const int back = rg.find(s, "BackButton");
    const float gap = back >= 0 ? s.frames[std::size_t(back)].rect.w + 10.0f : 0.0f;
    const int name = rg.find(s, "MapNameLabel", "HeaderContainer"), bar = rg.find(s, "MatchLengthSeparatorLabel", "HeaderContainer"),
              clock = rg.find(s, "MatchLengthLabel", "HeaderContainer");
    move_frame(s, rg.find(s, "ResultLabel"), -gap);
    move_frame(s, name, -gap);
    if (name < 0 || bar < 0 || clock < 0) return;
    const float wide = std::ceil(rg.text_width(map, s.props[std::size_t(name)].style, s.scale()));
    if (wide > s.frames[std::size_t(name)].rect.w) s.frames[std::size_t(name)].rect.w = wide;
    const ui::Rect n = s.frames[std::size_t(name)].rect, b = s.frames[std::size_t(bar)].rect, c = s.frames[std::size_t(clock)].rect;
    const float end = n.x + std::min(n.w, wide) + 5.0f;
    move_frame(s, bar, end - b.x);
    move_frame(s, clock, end + (c.x - b.x) - c.x);
}

std::string text_or(RetailGlue& rg, const char* ref, const char* fallback) {
    const std::string t = rg.text(ref);
    return t.empty() ? std::string(fallback) : t;
}

struct GlueButton {
    const char* frame;
    const char* id;
    std::string label;
    Opts opts;
    bool shown = true;
    int page = -1;
};

constexpr char kRenameModal[] = "score/rename";

void rename_dialog(Ui& ui, ShellCtx& ctx) {
    if (!ui.modal_begin(kRenameModal, ui.at(640.0f, 420.0f, 640.0f, 280.0f), "RENAME REPLAY")) return;
    std::string& name = ui.state().str[kRenameModal];
    ui.text_field("score/rename/name", ui.at(700.0f, 520.0f, 520.0f, 48.0f), name, 80, "", Opts{});
    const bool ok = ui.button("score/rename/ok", ui.at(700.0f, 610.0f, 250.0f, 52.0f), "OK", ButtonKind::Primary, Opts{});
    const bool cancel = ui.button("score/rename/cancel", ui.at(970.0f, 610.0f, 250.0f, 52.0f), "Cancel", ButtonKind::Normal, Opts{});
    ui.modal_end();
    if (ok && !ctx.rename_last_replay(name)) ctx.fx.toast("The replay could not be renamed.", true);
    else if (ok || cancel) ui.close_modal();
}

}

namespace {

bool score_widgets_old() {
    static const bool old = std::getenv("OMC_SCORE_WIDGETS_OLD") != nullptr;
    return old;
}

struct ScoreScene {
    RetailGlue& rg;
    RetailGlue::Scene& s;
    ScorePage page;
    int tab = -1, avatar = -1;
};

void settle_scene(RetailGlue& rg, RetailGlue::Scene& s, const std::string& map) {
    settle_tabs(rg, s);
    settle_header(rg, s, map);
    const int first = rg.find(s, "MatchmakingPlayAgainButton"), own = rg.find(s, "CustomGamePlayAgainButton");
    if (first >= 0 && own >= 0) {
        const float slot = s.frames[std::size_t(own)].rect.x - s.frames[std::size_t(first)].rect.x;
        for (const char* n : {"CustomGamePlayAgainButton", "MapInfoButton", "WatchReplayButton", "RenameReplayButton"}) move_frame(s, rg.find(s, n), -slot);
    }
    for (const char* n : {"ScanlinesLeft", "ScanlinesRight"})
        if (const int i = rg.find(s, n); i >= 0) s.props[std::size_t(i)].hidden = true;
}

std::vector<GlueButton> score_buttons(ShellCtx& ctx, RetailGlue& rg, bool pages, bool replay) {
    std::vector<GlueButton> buttons;
    {
        GlueButton b{"CustomGamePlayAgainButton", "PlayAgainButton", text_or(rg, "@UI/PlayAgain", "Play Again"), {}};
        b.opts.trigger = "PlayAgainButton";
        b.opts.hint = "The same setup again.";
        buttons.push_back(b);
    }
    {
        GlueButton b{"BackButton", "ChangeSetupButton", text_or(rg, "@UI/Back", "Back"), {}};
        b.opts.trigger = ctx.custom_match() ? "ChangeCustomButton" : "ChangeSetupButton";
        b.opts.hotkey = 'S';
        b.opts.hint = ctx.custom_match() ? "Back to the custom game setup." : "Back to the skirmish setup.";
        b.shown = !pages;
        buttons.push_back(b);
    }
    {
        GlueButton b{"WatchReplayButton", "WatchReplayButton", text_or(rg, "@UI/WatchReplay_Control", "Watch Replay"), {}};
        b.opts.trigger = "WatchReplayButton";
        b.opts.hotkey = 'W';
        b.opts.hint = "Watch the recording of this match.";
        b.shown = replay;
        buttons.push_back(b);
    }
    {
        GlueButton b{"MapInfoButton", "MapInfoButton", text_or(rg, "@UI/MapInfo", "Map Info"), {}};
        b.opts.trigger = "MapInfoButton";
        b.opts.hint = "About the map of this match.";
        b.shown = pages;
        if (pages) buttons.push_back(b);
    }
    {
        GlueButton b{"RenameReplayButton", "RenameReplayButton", text_or(rg, "@UI/RenameReplay", "Rename Replay"), {}};
        b.opts.hint = "Give the recording of this match a name.";
        b.shown = replay;
        if (pages) buttons.push_back(b);
    }
    for (int i = 0; i < int(ScorePage::Count) && pages; ++i) {
        const ScorePageInfo& info = score_page_info(ScorePage(i));
        GlueButton b{info.button, info.button, info.own_text, {}};
        b.opts.enabled = !info.ranked;
        b.opts.why_disabled = "Only for ranked matches.";
        b.page = i;
        buttons.push_back(b);
    }
    {
        GlueButton b{"CloseButton", "MainMenuButton", text_or(rg, "@UI/MainMenu", "Main Menu"), {}};
        b.opts.trigger = "Leave";
        b.opts.hint = "Back to the main menu (Esc).";
        buttons.push_back(b);
    }
    return buttons;
}

std::string result_word(RetailGlue& rg, const ShellCtx::ResultView& v) {
    std::string word = rg.text(v.undecided ? "@UI/Text/Undecided" : v.victory ? "@UI/Text/Victory" : v.draw ? "@UI/Text/Tie" : "@UI/Text/Defeat");
    if (word.empty()) word = v.undecided ? "Undecided" : v.victory ? "Victory" : v.draw ? "Draw" : "Defeat";
    return word;
}

void fill_scene(ScoreScene& scene, std::vector<GlueButton>& buttons, const std::string& word, const std::string& map, const char* clock, const std::string& user) {
    RetailGlue::Scene& s = scene.s;
    int &tab = scene.tab, &avatar = scene.avatar;
    static const char* const kHide[] = {"CoopCampaignPanel", "ErrorContainer",  "IdleSpinner",      "MatchmakingPlayAgainButton",
                                        "RenameReplayButton", "MapInfoButton",  "OptionsButton",    "MapContextMenu",
                                        "ModFrame",          "ModNameLabel",    "ModSeparatorLabel", "ClanLabel",
                                        "ScoreScreenTooltip", "InvalidButton",  "InvalidFrame",     "LadderButton",
                                        "ExperienceButton",  "PerformanceButton", "UnitsButton",    "BuildOrderButton",
                                        "GraphsButton",      "TabFrame0",       "TabFrame1",        "TabFrame2",
                                        "TabFrame4",         "TabFrame5",       "TabFrame6"};
    for (std::size_t j = 0; j < s.frames.size(); ++j) {
        ui::SolvedFrame& f = s.frames[j];
        ui::PaintProps& p = s.props[j];
        if (s.frames[j].depth == 1 || f.parent == "ScreenScore") {
            if (f.name == "HeaderContainer" || f.name == "TabControl") p.hidden = false;
        }
        for (const char* h : kHide)
            if (f.name == h) p.hidden = true;
        if (f.name == "TabFrame3") p.hidden = true;
        if (f.name == "TabFrame" + std::to_string(int(scene.page))) {
            p.hidden = false;
            tab = int(j);
        }
        if (f.name == "ScoreSummaryButton") p.hidden = false;
        if (f.name == "AvatarFrame") avatar = int(j);
        auto set_text = [&](const std::string& t) {
            f.text = t;
            p.has_text = !t.empty();
        };
        if (f.name == "ResultLabel") set_text(word);
        if (f.name == "MapNameLabel" && f.parent == "HeaderContainer") set_text(map);
        if (f.name == "MatchLengthLabel") set_text(clock);
        if (f.name == "UserNameLabel") set_text(user);
        for (GlueButton& b : buttons)
            if (f.name == b.frame) {
                p.hidden = !b.shown;
                for (std::size_t c = j + 1; c < s.frames.size() && under(s, c, int(j)); ++c)
                    if (s.frames[c].name == "Label") {
                        if (b.page >= 0 && !s.frames[c].text.empty()) b.label = s.frames[c].text;
                        s.frames[c].text = b.label;
                        s.props[c].has_text = true;
                    }
            }
    }

    if (tab >= 0)
        for (std::size_t j = std::size_t(tab) + 1; j < s.frames.size() && under(s, j, tab); ++j)
            s.props[j].hidden = score_old_layout() || s.frames[j].name != "BackgroundImage" || s.frames[j].depth != s.frames[std::size_t(tab)].depth + 1;
}

void score_button_pressed(Ui& ui, ShellCtx& ctx, const ShellCtx::ResultView& v, const GlueButton& b) {
    const std::string id = b.id;
    if (id == "PlayAgainButton") {
        if (!ctx.start_selected_match("PlayAgainButton")) ctx.fx.toast("The match could not be started.", true);
    } else if (id == "WatchReplayButton") {
        if (!ctx.watch_replay(v.replay, "WatchReplayButton")) ctx.fx.toast("That recording could not be read.", true);
    } else if (id == "RenameReplayButton") {
        ui.state().str[kRenameModal] = omc::platform::u8string(omc::platform::u8path(v.replay).stem());
        ui.open_modal(kRenameModal);
    } else if (b.page >= 0) {
        ctx.set_score_page(ScorePage(b.page));
    } else {
        ctx.router.follow(b.opts.trigger);
    }
}

std::map<std::string, ui::FrameLook> press_buttons(Ui& ui, ShellCtx& ctx, const ScoreScene& scene, const ShellCtx::ResultView& v, const std::vector<GlueButton>& buttons) {
    std::map<std::string, ui::FrameLook> looks;
    for (const GlueButton& b : buttons) {
        if (!b.shown) continue;
        const int i = scene.rg.find(scene.s, b.frame);
        if (i < 0) continue;
        Ui::BareLook bl;
        const Rect r = to_rect(scene.rg.hit_rect(scene.s, i));
        if (ui.bare_button(b.id, r, b.label, b.opts, &bl)) {
            score_button_pressed(ui, ctx, v, b);
        }
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        lk.disabled = !b.opts.enabled;
        lk.toggled = b.page == int(scene.page) ? 1.0f : 0.0f;
        looks[b.frame] = lk;
        ui.focus_outline(r, bl.focused);
    }
    return looks;
}

std::string score_row_name(RetailGlue& rg, const ScoreRow& r) {
    std::string name = r.publish_name;
    if (name.empty()) name = rg.text("@ScoreResult/Name/" + r.id);
    if (name.empty())
        for (std::size_t c = 0; c < r.id.size(); ++c) {
            if (c > 0 && std::isupper(static_cast<unsigned char>(r.id[c])) && !std::isupper(static_cast<unsigned char>(r.id[c - 1]))) name += ' ';
            name += r.id[c];
        }
    return name;
}

struct ScoreRows {
    std::vector<ScoreRow> rows;
    std::vector<std::string> cells[2];
};

ScoreRows score_rows(ShellCtx& ctx, ScorePage page, const std::vector<ScoreRow>& score) {
    ScoreRows out;
    const auto put = [&](const ScoreRow& r, const std::string& a, const std::string& b) {
        out.rows.push_back(r);
        out.cells[0].push_back(a);
        out.cells[1].push_back(b);
    };
    if (page == ScorePage::Units) {
        for (const auto& [id, u] : ctx.score_units()) {
            ScoreRow r;
            r.id = id;
            r.publish_name = ctx.unit_name(id);
            put(r, std::to_string(u.made[0]) + " / " + std::to_string(u.lost[0]), std::to_string(u.made[1]) + " / " + std::to_string(u.lost[1]));
        }
    } else if (page == ScorePage::Performance || page == ScorePage::Summary) {
        for (const ScoreRow& r : score)
            if (page == ScorePage::Summary || (r.id != "MineralsCurrent" && r.id != "VespeneCurrent"))
                put(r, std::to_string(r.value[0]), std::to_string(r.value[1]));
    }
    return out;
}

void draw_plain_table(std::vector<std::uint8_t>& out, Ui& ui, ShellCtx& ctx, RetailGlue& rg, const Rect& table, float k, ScorePage page, const std::vector<ScoreRow>& score) {
    const auto [rows, cells] = score_rows(ctx, page, score);
    const ui::FrameLook none;
    const int pad = int(std::lround(40.0f * k)), head = int(std::lround(56.0f * k)), rh = int(std::lround(40.0f * k));
    const int c1 = table.x0 + table.w() * 55 / 100, c2 = table.x0 + table.w() * 78 / 100, cw = table.w() * 20 / 100;
    const int top = table.y0 + int(std::lround(24.0f * k));
    rg.draw_label(out, ui.view_w(), ui.view_h(), c1 - cw / 2, top, c1 + cw / 2, top + head, ctx.seat_name(ctx.own_seat()), "ScoreScreenTableHeaderSelected", k, none,
                  1.0f);
    rg.draw_label(out, ui.view_w(), ui.view_h(), c2 - cw / 2, top, c2 + cw / 2, top + head, ctx.seat_name(ctx.rival_seat()), "ScoreScreenTableHeader", k, none, 1.0f);
    const std::string note = page == ScorePage::Units ? "Made / Lost" : "";
    if (!note.empty())
        rg.draw_label(out, ui.view_w(), ui.view_h(), table.x0 + pad, top, c1 - cw / 2, top + head, note, "ScoreScreenPlayerLabel", k, none, 1.0f);
    const int shown = std::min(int(rows.size()), std::max(0, (table.y1 - top - head) / std::max(1, rh)));
    for (int i = 0; i < shown; ++i) {
        const ScoreRow& r = rows[std::size_t(i)];
        const int y0 = top + head + rh * i, y1 = y0 + rh;
        const std::string name = score_row_name(rg, r);
        rg.draw_label(out, ui.view_w(), ui.view_h(), table.x0 + pad, y0, c1 - cw / 2, y1, name,
                      "ScoreScreenPlayerLabel", k, none, 1.0f);
        rg.draw_label(out, ui.view_w(), ui.view_h(), c1 - cw / 2, y0, c1 + cw / 2, y1, cells[0][std::size_t(i)], "ScoreScreenProgressLabelHighlight", k,
                      none, 1.0f);
        rg.draw_label(out, ui.view_w(), ui.view_h(), c2 - cw / 2, y0, c2 + cw / 2, y1, cells[1][std::size_t(i)], "ScoreScreenProgressLabel", k, none,
                      1.0f);
    }
}

void draw_grid_table(std::vector<std::uint8_t>& out, Ui& ui, ShellCtx& ctx, RetailGlue& rg, const Rect& table, float k, ScorePage page,
                     const ShellCtx::ResultView& v, long long secs, bool performance) {
    if (table.x1 <= table.x0) return;
    int workers[2] = {0, 0};
    if (performance)
        for (const auto& [id, u] : ctx.score_units())
            if (id == "SCV" || id == "Probe" || id == "Drone")
                for (int i = 0; i < 2; ++i) workers[i] += u.made[i];
    const int seats[2] = {ctx.own_seat(), ctx.rival_seat()};
    const MatchAverages averages = performance ? match_averages(ctx.match_statistics(), seats, secs) : MatchAverages{};
    const int races[2] = {int(v.race[0]), int(v.race[1])};
    if (!score_widgets_old()) score_art(ui, rg, "@UI/Battlenet_Glue_Ladder_Score_OuterContainer", table, k, ui::SliceKind::NineSlice);
    if (v.score)
        draw_player_table(out, ui, rg, table, k, page, *v.score, ctx.seat_name(ctx.own_seat()), ctx.seat_name(ctx.rival_seat()), performance ? workers : nullptr,
                          averages, score_widgets_old() ? nullptr : races);
}

}

bool screen_score_glue(Ui& ui, ShellCtx& ctx) {
    const ShellCtx::ResultView v = ctx.result();
    RetailGlue* rg = ctx.retail();
    if ((!v.decided && !v.undecided) || !rg) return false;
    const RetailGlue::Scene* base = rg->scene("ScreenScore/ScreenScore", ui.view_w(), ui.view_h());
    if (!base) return false;
    const SceneLease lease(base);
    RetailGlue::Scene& s = lease.scene();
    const float k = s.scale();

    if (!score_old_layout()) settle_scene(*rg, s, v.map);

    std::error_code ec;
    const bool replay = !v.replay.empty() && std::filesystem::exists(omc::platform::u8path(v.replay), ec);
    const bool pages = !leave_dialog_old();
    const ScorePage page = pages ? ctx.score_page() : ScorePage::Summary;
    std::vector<GlueButton> buttons = score_buttons(ctx, *rg, pages, replay);

    const long long secs = ctx.ticks_per_second() > 0 ? v.ticks / ctx.ticks_per_second() : 0;
    char clock[32];
    std::snprintf(clock, sizeof clock, "%lld:%02lld", secs / 60, secs % 60);
    const std::string word = result_word(*rg, v);
    ScoreScene scene{*rg, s, page};
    fill_scene(scene, buttons, word, v.map, clock, ctx.seat_name(ctx.own_seat()));
    const std::map<std::string, ui::FrameLook> looks = press_buttons(ui, ctx, scene, v, buttons);

    Rect table{0, 0, 0, 0}, face{0, 0, 0, 0};
    if (scene.tab >= 0) {
        table = to_rect(rg->px_rect(s, scene.tab));
        ui.publish_region("result/score", table);
    }
    if (scene.avatar >= 0) {
        face = to_rect(rg->px_rect(s, scene.avatar));
        ui.publish_region("result/you_portrait", face);
    }
    if (pages) ui.publish_region("result/page", table, score_page_info(page).own_text);
    ui.publish_region("result/glue", Rect{0, 0, int(ui.view_w()), int(ui.view_h())}, word);

    const bool recorded = !score_old_layout() && (page == ScorePage::BuildOrder || page == ScorePage::Graphs);
    static const bool columns_old = std::getenv("OMC_SCORE_PERFORMANCE_OLD") != nullptr;
    if (page == ScorePage::Performance && !columns_old) ui.publish_region("result/performance", table);
    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        ui::probe_raw_paint();
        std::fill(out->begin(), out->end(), std::uint8_t(0));
        for (std::size_t i = 3; i < out->size(); i += 4) (*out)[i] = 255;
        rg->paint(s, *out, ui.view_w(), ui.view_h(),
                  [&looks](const std::string& owner) {
                      auto it = looks.find(owner);
                      return it != looks.end() ? it->second : ui::FrameLook{};
                  },
                  nullptr);
        if (face.x1 > face.x0) {
            if (const IconAtlas::Icon* pic = ctx.player_portrait(); pic && pic->ok())
                draw::blit_fit(*out, ui.view_w(), ui.view_h(), face.x0, face.y0, face.x1, face.y1, pic->rgba.data(), pic->w, pic->h, draw::Fit::Contain,
                               64.0f);
        }
        const bool grid = !score_old_layout() && (page == ScorePage::Performance || page == ScorePage::Summary || page == ScorePage::Units);
        if (grid) draw_grid_table(*out, ui, ctx, *rg, table, k, page, v, secs, page == ScorePage::Performance && !columns_old);
        else if (!recorded && table.x1 > table.x0 && v.score) draw_plain_table(*out, ui, ctx, *rg, table, k, page, *v.score);
    }
    if (recorded && table.x1 > table.x0) {
        StatView stats = match_stat_view(ctx);
        if (!score_widgets_old()) stats.art = rg, stats.unit = k;
        const Rect area = score_widgets_old() ? table.inset(ui.px(24.0f)) : table;
        if (page == ScorePage::Graphs) stat_graph(ui, area, stats);
        else stat_build_order(ui, area, stats);
    }
    if (pages) rename_dialog(ui, ctx);
    toasts(ui, ctx);
    return true;
}

}
