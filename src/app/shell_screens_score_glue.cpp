#include "omc/app/shell_screens.hpp"
#include "omc/platform/file.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>

#include "omc/app/front_end.hpp"
#include "omc/app/overlay_draw.hpp"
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

bool under(const RetailGlue::Scene& s, std::size_t j, int root) {
    if (root < 0 || j <= std::size_t(root)) return false;
    const int d = s.frames[std::size_t(root)].depth;
    for (std::size_t k = std::size_t(root) + 1; k <= j && k < s.frames.size(); ++k)
        if (s.frames[k].depth <= d) return false;
    return true;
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
};

}

bool screen_score_glue(Ui& ui, ShellCtx& ctx) {
    const ShellCtx::ResultView v = ctx.result();
    RetailGlue* rg = ctx.retail();
    if (!v.decided || !rg) return false;
    const RetailGlue::Scene* base = rg->scene("ScreenScore/ScreenScore", ui.view_w(), ui.view_h());
    if (!base) return false;
    RetailGlue::Scene s = *base;
    const float k = s.scale();

    std::error_code ec;
    const bool replay = !v.replay.empty() && std::filesystem::exists(omc::platform::u8path(v.replay), ec);
    std::vector<GlueButton> buttons;
    {
        GlueButton b{"CustomGamePlayAgainButton", "PlayAgainButton", text_or(*rg, "@UI/PlayAgain", "Play Again"), {}};
        b.opts.trigger = "PlayAgainButton";
        b.opts.hint = "The same setup again.";
        buttons.push_back(b);
    }
    {
        GlueButton b{"BackButton", "ChangeSetupButton", text_or(*rg, "@UI/Back", "Back"), {}};
        b.opts.trigger = ctx.custom_match() ? "ChangeCustomButton" : "ChangeSetupButton";
        b.opts.hotkey = 'S';
        b.opts.hint = ctx.custom_match() ? "Back to the custom game setup." : "Back to the skirmish setup.";
        buttons.push_back(b);
    }
    {
        GlueButton b{"WatchReplayButton", "WatchReplayButton", text_or(*rg, "@UI/ScreenNavigation/ReplayButton", "Watch"), {}};
        b.opts.trigger = "WatchReplayButton";
        b.opts.hotkey = 'W';
        b.opts.hint = "Watch the recording of this match.";
        b.shown = replay;
        buttons.push_back(b);
    }
    {
        GlueButton b{"CloseButton", "MainMenuButton", text_or(*rg, "@UI/MainMenu", "Main Menu"), {}};
        b.opts.trigger = "Leave";
        b.opts.hint = "Back to the main menu (Esc).";
        buttons.push_back(b);
    }

    const long long secs = ctx.ticks_per_second() > 0 ? v.ticks / ctx.ticks_per_second() : 0;
    char clock[32];
    std::snprintf(clock, sizeof clock, "%lld:%02lld", secs / 60, secs % 60);
    std::string word = rg->text(v.victory ? "@UI/Text/Victory" : "@UI/Text/Defeat");
    while (!word.empty() && word.back() == '!') word.pop_back();
    if (word.empty()) word = v.victory ? "Victory" : "Defeat";

    static const char* const kHide[] = {"CoopCampaignPanel", "ErrorContainer",  "IdleSpinner",      "MatchmakingPlayAgainButton",
                                        "RenameReplayButton", "MapInfoButton",  "OptionsButton",    "MapContextMenu",
                                        "ModFrame",          "ModNameLabel",    "ModSeparatorLabel", "ClanLabel",
                                        "ScoreScreenTooltip", "InvalidButton",  "InvalidFrame",     "LadderButton",
                                        "ExperienceButton",  "PerformanceButton", "UnitsButton",    "BuildOrderButton",
                                        "GraphsButton",      "TabFrame0",       "TabFrame1",        "TabFrame2",
                                        "TabFrame4",         "TabFrame5",       "TabFrame6"};
    int tab = -1, avatar = -1;
    for (std::size_t j = 0; j < s.frames.size(); ++j) {
        ui::SolvedFrame& f = s.frames[j];
        ui::PaintProps& p = s.props[j];
        if (s.frames[j].depth == 1 || f.parent == "ScreenScore") {
            if (f.name == "HeaderContainer" || f.name == "TabControl") p.hidden = false;
        }
        for (const char* h : kHide)
            if (f.name == h) p.hidden = true;
        if (f.name == "TabFrame3") {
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
        if (f.name == "MapNameLabel" && f.parent == "HeaderContainer") set_text(v.map);
        if (f.name == "MatchLengthLabel") set_text(clock);
        if (f.name == "UserNameLabel") set_text(ctx.player_name());
        for (GlueButton& b : buttons)
            if (f.name == b.frame) {
                p.hidden = !b.shown;
                for (std::size_t c = j + 1; c < s.frames.size() && under(s, c, int(j)); ++c)
                    if (s.frames[c].name == "Label") {
                        s.frames[c].text = b.label;
                        s.props[c].has_text = true;
                    }
            }
    }

    if (tab >= 0)
        for (std::size_t j = std::size_t(tab) + 1; j < s.frames.size() && under(s, j, tab); ++j)
            s.props[j].hidden = true;

    std::map<std::string, ui::FrameLook> looks;
    for (const GlueButton& b : buttons) {
        if (!b.shown) continue;
        const int i = rg->find(s, b.frame);
        if (i < 0) continue;
        Ui::BareLook bl;
        const Rect r = to_rect(rg->hit_rect(s, i));
        if (ui.bare_button(b.id, r, b.label, b.opts, &bl)) {
            const std::string id = b.id;
            if (id == "PlayAgainButton") {
                if (!ctx.start_selected_match("PlayAgainButton")) ctx.fx.toast("The match could not be started.", true);
            } else if (id == "WatchReplayButton") {
                if (!ctx.watch_replay(v.replay, "WatchReplayButton")) ctx.fx.toast("That recording could not be read.", true);
            } else {
                ctx.router.follow(b.opts.trigger);
            }
        }
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        looks[b.frame] = lk;
        ui.focus_outline(r, bl.focused);
    }

    Rect table{0, 0, 0, 0}, face{0, 0, 0, 0};
    if (tab >= 0) {
        table = to_rect(rg->px_rect(s, tab));
        ui.publish_region("result/score", table);
    }
    if (avatar >= 0) {
        face = to_rect(rg->px_rect(s, avatar));
        ui.publish_region("result/you_portrait", face);
    }
    ui.publish_region("result/glue", Rect{0, 0, int(ui.view_w()), int(ui.view_h())}, word);

    if (std::vector<std::uint8_t>* out = ui.canvas()) {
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
        if (table.x1 > table.x0 && v.score) {
            const std::vector<ScoreRow>& rows = *v.score;
            const ui::FrameLook none;
            const int pad = int(std::lround(40.0f * k)), head = int(std::lround(56.0f * k)), rh = int(std::lround(40.0f * k));
            const int c1 = table.x0 + table.w() * 55 / 100, c2 = table.x0 + table.w() * 78 / 100, cw = table.w() * 20 / 100;
            const int top = table.y0 + int(std::lround(24.0f * k));
            rg->draw_label(*out, ui.view_w(), ui.view_h(), c1 - cw / 2, top, c1 + cw / 2, top + head, ctx.player_name(), "ScoreScreenTableHeaderSelected", k, none,
                           1.0f);
            rg->draw_label(*out, ui.view_w(), ui.view_h(), c2 - cw / 2, top, c2 + cw / 2, top + head, "A.I.", "ScoreScreenTableHeader", k, none, 1.0f);
            const int shown = std::min(int(rows.size()), std::max(0, (table.y1 - top - head) / std::max(1, rh)));
            for (int i = 0; i < shown; ++i) {
                const ScoreRow& r = rows[std::size_t(i)];
                const int y0 = top + head + rh * i, y1 = y0 + rh;
                std::string name = r.publish_name;
                if (name.empty()) name = rg->text("@ScoreResult/Name/" + r.id);
                if (name.empty())
                    for (std::size_t c = 0; c < r.id.size(); ++c) {
                        if (c > 0 && std::isupper(static_cast<unsigned char>(r.id[c])) && !std::isupper(static_cast<unsigned char>(r.id[c - 1]))) name += ' ';
                        name += r.id[c];
                    }
                rg->draw_label(*out, ui.view_w(), ui.view_h(), table.x0 + pad, y0, c1 - cw / 2, y1, name,
                               "ScoreScreenPlayerLabel", k, none, 1.0f);
                rg->draw_label(*out, ui.view_w(), ui.view_h(), c1 - cw / 2, y0, c1 + cw / 2, y1, std::to_string(r.value[0]), "ScoreScreenProgressLabelHighlight", k,
                               none, 1.0f);
                rg->draw_label(*out, ui.view_w(), ui.view_h(), c2 - cw / 2, y0, c2 + cw / 2, y1, std::to_string(r.value[1]), "ScoreScreenProgressLabel", k, none,
                               1.0f);
            }
        }
    }
    toasts(ui, ctx);
    return true;
}

}
