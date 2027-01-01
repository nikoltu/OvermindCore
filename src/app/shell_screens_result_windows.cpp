#include "omc/app/shell_screens.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <map>

#include "omc/app/match_leave.hpp"
#include "omc/app/menu_frame.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/platform/file.hpp"

namespace omc::app::shell {

namespace {

constexpr float kWipeMs = 300.0f, kButtonsMs = 1000.0f;
constexpr float kSmallW = 560.0f, kSmallTop = 99.0f, kSmallH = 476.0f, kPictureTop = 87.0f, kPictureH = 171.0f, kPictureSide = 80.0f;
constexpr float kFirstRow = 268.0f, kRow = 70.0f, kButtonH = 54.0f, kSide = 94.0f, kWonWord = 1.8f, kLostWord = 0.8f, kWonPale = 0.75f, kLostPale = 0.25f;
constexpr float kWordTop = -362.0f, kWordBottom = -276.0f, kEmblemTop = -340.0f, kEmblemBottom = 60.0f, kNameTop = 20.0f, kNameBottom = 78.0f, kButtonTop = 110.0f, kWideButton = 300.0f;
constexpr char kWordStyle[] = "VictoryPanelVictory";

const char* skin_of(Race r) { return r == Race::Protoss ? "Prot" : (r == Race::Zerg ? "Zerg" : "Terr"); }

Rect box_of(const ui::Rect& r) {
    return Rect{int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h))};
}

std::string text_or(RetailGlue& rg, const char* ref, const char* own) {
    const std::string t = rg.text(ref);
    return t.empty() ? std::string(own) : t;
}

bool result_art_old() {
    static const bool old = std::getenv("OMC_RESULT_ART_OLD") != nullptr;
    return old;
}

void draw_word(Ui& ui, RetailGlue& rg, const ui::Rect& r, const std::string& word, float k, float pale) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out) return;
    const float wide = rg.text_width(word, kWordStyle, k);
    const float fit = wide > r.w && wide > 0.0f ? k * r.w / wide : k;
    if (!result_art_old()) {
        paint_glow_word(rg, {*out, ui.view_w(), ui.view_h()}, r, word, kWordStyle, fit, pale);
        return;
    }
    const Rect b = box_of(r);
    rg.draw_label(*out, ui.view_w(), ui.view_h(), b.x0, b.y0, b.x1, b.y1, word, kWordStyle, fit, ui::FrameLook{}, 1.0f);
}

void draw_band(std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h, float mid_y, float k, unsigned long rgb) {
    if (ui::probe_raw_paint()) return;
    const float tint[3] = {float((rgb >> 16) & 255u), float((rgb >> 8) & 255u), float(rgb & 255u)};
    const float mid_x = float(w) * 0.5f;
    const float lines[4] = {-369.0f, -269.0f, 17.0f, 85.0f};
    draw::fill_a(out, w, h, 0, 0, int(w), int(h), 0, 0, 0, 190);
    std::vector<float> across(w);
    for (std::uint32_t x = 0; x < w; ++x) {
        const float dx = (float(x) + 0.5f - mid_x) / (520.0f * k);
        across[x] = std::exp(-dx * dx);
    }
    const int y0 = std::max(0, int(mid_y - 520.0f * k)), y1 = std::min(int(h), int(mid_y + 240.0f * k));
    for (int y = y0; y < y1; ++y) {
        const float u = (float(y) + 0.5f - mid_y) / k, d = (u + 142.0f) / 170.0f;
        float glow = 0.45f * std::exp(-d * d), edge = 0.0f;
        for (const float l : lines) edge = std::max(edge, std::clamp(2.2f - std::fabs(u - l), 0.0f, 1.0f));
        for (std::uint32_t x = 0; x < w; ++x) {
            const float a = across[x] * glow + std::sqrt(across[x]) * edge * 0.7f;
            std::uint8_t* p = &out[(std::size_t(y) * w + x) * 4];
            for (int c = 0; c < 3; ++c) p[c] = std::uint8_t(std::min(255.0f, float(p[c]) + tint[c] * a));
        }
    }
}

ui::FrameLook look_of(const Ui::BareLook& bl) {
    ui::FrameLook lk;
    lk.hover = bl.focused ? 1.0f : bl.hover;
    lk.pressed = bl.pressed;
    return lk;
}

bool rewind_old() {
    static const bool old = std::getenv("OMC_RESULT_REWIND_OLD") != nullptr;
    return old;
}

char letter_at(const std::string& word, int at) {
    if (at < 0 || std::size_t(at) >= word.size()) return 0;
    return char(std::toupper(static_cast<unsigned char>(word[std::size_t(at)])));
}

bool can_rewind(const ShellCtx::ResultView& v) {
    std::error_code ec;
    return !v.replay.empty() && std::filesystem::exists(omc::platform::u8path(v.replay), ec);
}

void rewind_match(ShellCtx& ctx, const std::string& replay) {
    if (!ctx.watch_replay(replay, "WatchReplayButton")) ctx.fx.toast("That recording could not be read.", true);
}

struct LostRowText {
    const char* id;
    const char* ref;
    const char* own;
    const char* hint;
};

LostRowText lost_row_text(LostRow row) {
    switch (row) {
        case LostRow::Options: return {"result/options", "@UI/GameMenuOptions_Control", "Options", "Sound, graphics and controls."};
        case LostRow::Load: return {"result/load", "@UI/GameMenuLoad_Control", "Load", "Go on from a saved game."};
        case LostRow::Restart: return {"result/restart", "@UI/GameMenuRestart_Control", "Restart Mission", "Play this mission from the start."};
        case LostRow::Abort: return {"result/abort", "@UI/GameMenuAbortMission_Control", "Abort Mission", "Leave this mission and go on with the campaign."};
        case LostRow::QuitCampaign: break;
    }
    return {"result/quit_campaign", "@UI/GameMenuQuitCampaign_Control", "Quit Campaign", "Back to the campaign page."};
}

void lost_row_act(ShellCtx& ctx, LostRow row) {
    bool done = true;
    switch (row) {
        case LostRow::Options: done = ctx.router.follow("Options"); break;
        case LostRow::Load: done = ctx.open_saves_after_defeat(); break;
        case LostRow::Restart: done = ctx.restart_mission(); break;
        case LostRow::Abort: done = ctx.leave_mission("Return to campaign"); break;
        case LostRow::QuitCampaign: done = ctx.quit_campaign(); break;
    }
    if (!done) ctx.fx.hint("This is not possible now.");
}

void lost_window(Ui& ui, ShellCtx& ctx, RetailGlue& rg, const ShellCtx::ResultView& v) {
    const float k = RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH;
    const std::vector<LostRow> mission = lost_mission_rows(ctx.outcome(), v.mission != nullptr);
    const float more_rows = !mission.empty() ? float(mission.size()) - 2.0f : rewind_old() ? 0.0f : 1.0f;
    const float w = std::min(kSmallW * k, float(ui.view_w())), h = (kSmallH + more_rows * kRow) * k;
    const ui::Rect panel{(float(ui.view_w()) - w) * 0.5f, kSmallTop * k + (float(ui.view_h()) - RetailGlue::kRefH * k) * 0.5f, w, h};
    const ui::Rect top{panel.x + kPictureSide * k, panel.y + kPictureTop * k, panel.w - 2.0f * kPictureSide * k, kPictureH * k};
    if (ui.state().focus.empty()) ui.state().focus = mission.empty() ? "result/score_screen" : "result/restart";
    ui.publish_region("result/dialog", box_of(panel), v.draw ? "DRAW" : "DEFEAT");
    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        const MenuFrameTarget t{*out, ui.view_w(), ui.view_h()};
        draw::fill_a(*out, t.w, t.h, 0, 0, int(t.w), int(t.h), 0, 0, 0, 170);
        paint_menu_frame(&rg, t, panel, std::string());
        const float plain[3] = {1.0f, 1.0f, 1.0f};
        paint_emblem(rg, t, top, result_emblem_ref(rg, t.w, t.h), plain, 200);
        draw_word(ui, rg, top, v.draw ? text_or(rg, "@UI/Text/Tie", "DRAW!") : text_or(rg, "@UI/Text/Defeat", "DEFEAT!"), k * kLostWord, kLostPale);
    }
    const auto row = [&](int i, const char* id, const std::string& text, const char* trigger, const char* hint, int hot = -1, bool enabled = true) {
        const ui::Rect r{panel.x + kSide * k, panel.y + (kFirstRow + kRow * float(i)) * k, panel.w - 2.0f * kSide * k, kButtonH * k};
        Opts o;
        o.hint = hint;
        o.trigger = trigger;
        o.enabled = enabled;
        o.hotkey = letter_at(text, hot);
        Ui::BareLook bl;
        bool hit = ui.bare_button(id, box_of(r), text, o, &bl);
        if (ui.state().focus == id && ui.enter_pending()) {
            ui.use_enter();
            hit = true;
        }
        ui::FrameLook lk = look_of(bl);
        if (ui.state().focus == id) lk.hover = 1.0f;
        lk.disabled = !enabled;
        if (std::vector<std::uint8_t>* out = ui.canvas()) paint_menu_button(&rg, {*out, ui.view_w(), ui.view_h()}, r, text, lk, hot);
        return hit;
    };
    if (!mission.empty()) {
        const LostRow* picked = nullptr;
        for (std::size_t i = 0; i < mission.size(); ++i) {
            const LostRowText t = lost_row_text(mission[i]);
            if (row(int(i), t.id, text_or(rg, t.ref, t.own), "", t.hint, rg.hot_letter(t.ref))) picked = &mission[i];
        }
        if (ui.escape_pending()) ui.use_escape();
        if (picked) lost_row_act(ctx, *picked);
        toasts(ui, ctx);
        return;
    }
    const bool rewind = !rewind_old();
    if (row(0, "result/options", text_or(rg, rewind ? "@UI/GameMenuOptions_Control" : "@UI/Options", "Options"), "Options",
            "Sound, graphics and controls.", rewind ? rg.hot_letter("@UI/GameMenuOptions_Control") : -1))
        ctx.router.follow("Options");
    bool rewound = false;
    if (rewind) {
        rewound = row(1, "result/rewind", text_or(rg, "@UI/GameResultDialog/ConvertToReplay", "Rewind"), "", "Watch this match from the start.",
                      rg.hot_letter("@UI/GameResultDialog/ConvertToReplay"), can_rewind(v));
    }
    if (row(rewind ? 2 : 1, "result/score_screen", text_or(rg, "@UI/GameResultDialog/ScoreScreen", "Score Screen"), "", "The numbers of this match."))
        ctx.close_result_dialog();
    if (rewound) rewind_match(ctx, v.replay);
}

void won_band(Ui& ui, ShellCtx& ctx, RetailGlue& rg, const ShellCtx::ResultView& v) {
    const float k = RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH, mid_x = float(ui.view_w()) * 0.5f, mid_y = float(ui.view_h()) * 0.5f;
    const float ms = ctx.result_dialog_ms();
    const bool full = ms >= kButtonsMs;
    const RetailGlue::Scene* base = rg.scene("GameResultDialog/GameResultDialogTemplate", ui.view_w(), ui.view_h());
    RetailGlue::Scene s;
    if (base) s = *base;
    ui.publish_region("result/dialog", Rect{0, 0, int(ui.view_w()), int(ui.view_h())}, "VICTORY");
    if (!result_art_old()) ui.publish_region("result/art", Rect{0, 0, int(ui.view_w()), int(ui.view_h())});

    struct Choice {
        const char* frame;
        const char* id;
        std::string text;
        const char* hint;
        int side;
    };
    const bool rewind = !rewind_old();
    std::vector<Choice> choices{
        {"QuitButton", "result/score_screen", text_or(rg, "@UI/GameResultDialog/ScoreScreen", "Score Screen"), "The numbers of this match.", -1},
        {"ReturnToGameButton", "result/return_to_game", text_or(rg, "@UI/GameResultDialog/ReturnToGame", "Return to Game"), "Go on with this match.", 1}};
    std::map<std::string, int> hots;
    std::vector<std::pair<std::size_t, std::size_t>> labels;
    if (rewind) {
        choices.insert(choices.begin() + 1, {"ConvertToReplayButton", "result/rewind", text_or(rg, "@UI/GameResultDialog/ConvertToReplay", "Rewind"),
                                             "Watch this match from the start.", 1});
        hots["ConvertToReplayButton"] = rg.hot_letter("@UI/GameResultDialog/ConvertToReplay");
        hots["QuitButton"] = rg.hot_letter("@UI/GameResultDialog/ScoreScreen");
        hots["ReturnToGameButton"] = rg.hot_letter("@UI/GameResultDialog/ReturnToGame");
    }
    std::map<std::string, ui::FrameLook> looks;
    std::map<std::string, ui::Rect> boxes;
    std::vector<std::pair<ui::Rect, std::size_t>> own;
    std::string picked;
    if (full)
        for (std::size_t c = 0; c < choices.size(); ++c) {
            const Choice& ch = choices[c];
            const int at = base ? rg.find(s, ch.frame) : -1;
            const float x = mid_x - kWideButton * 0.5f * k;
            ui::Rect r{x, mid_y + (kButtonTop + (rewind ? 75.0f * float(c) : ch.side < 0 ? 0.0f : kRow)) * k, kWideButton * k, kButtonH * k};
            if (at >= 0) {
                const int d = s.frames[std::size_t(at)].depth;
                if (const int slot = rg.find(s, "ConvertToReplayButton"); !rewind && slot >= 0 && ch.side > 0) {
                    const float up = s.frames[std::size_t(at)].rect.y - s.frames[std::size_t(slot)].rect.y;
                    for (std::size_t j = std::size_t(at); j < s.frames.size() && (j == std::size_t(at) || s.frames[j].depth > d); ++j) s.frames[j].rect.y -= up;
                }
                r = rg.hit_rect(s, at);
                s.props[std::size_t(at)].hidden = false;
                for (std::size_t j = std::size_t(at) + 1; j < s.frames.size() && s.frames[j].depth > d; ++j) {
                    if (s.frames[j].name == "Label") {
                        s.frames[j].text = ch.text;
                        s.props[j].has_text = true;
                        labels.emplace_back(j, c);
                    }
                    if (s.frames[j].name == "NormalImage") s.props[j].layer[0].texture = "@@UI/GameResultButtonNormal";
                    if (s.frames[j].name == "HoverImage") s.props[j].layer[0].texture = "@@UI/GameResultButtonHover";
                }
            } else {
                own.emplace_back(r, c);
            }
            boxes[ch.frame] = r;
            Opts o;
            o.hint = ch.hint;
            o.hotkey = letter_at(ch.text, hots.count(ch.frame) ? hots[ch.frame] : -1);
            o.enabled = std::string(ch.id) != "result/rewind" || can_rewind(v);
            Ui::BareLook bl;
            if (ui.bare_button(ch.id, box_of(r), ch.text, o, &bl)) picked = ch.id;
            looks[ch.frame] = look_of(bl);
            looks[ch.frame].disabled = !o.enabled;
        }

    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        const std::uint32_t w = ui.view_w(), h = ui.view_h();
        const float open = std::clamp(ms / kWipeMs, 0.0f, 1.0f);
        std::vector<std::uint8_t> behind;
        if (open < 1.0f) behind = *out;
        const std::string own_emblem = result_emblem_ref(rg, w, h), badge = "@@UI/MultiplayerLoadingPanelPlayerFrameRaceIcon";
        const std::string emblem = rg.image(badge).ok() ? badge : own_emblem;
        const std::string glow = rg.race_constant("StandardBorder");
        const Race race = v.race[0];
        bool art = false;
        if (!result_art_old()) {
            draw::fill_a(*out, w, h, 0, 0, int(w), int(h), 0, 0, 0, 190);
            art = paint_victory_art(rg, {*out, w, h}, race == Race::Zerg ? 1 : (race == Race::Protoss ? 2 : 0));
        }
        if (!art) draw_band(*out, w, h, mid_y, k, glow.size() == 6 ? std::strtoul(glow.c_str(), nullptr, 16) : 0x3dcca3ul);
        if (base) {
            rg.paint(s, *out, w, h,
                     [&looks](const std::string& owner) {
                         auto it = looks.find(owner);
                         return it != looks.end() ? it->second : ui::FrameLook{};
                     },
                     [&](const ui::SolvedFrame& f) {
                         if (f.name == "FlashFrame" || (!rewind && f.name == "ConvertToReplayButton")) return true;
                         if (!full && (f.name == "QuitButton" || f.name == "ConvertToReplayButton" || f.name == "ReturnToGameButton")) return true;
                         if (rewind && f.type == "Label")
                             for (const auto& [j, c] : labels)
                                 if (j < s.frames.size() && &s.frames[j] == &f) return true;
                         return !emblem.empty() && f.texture == emblem;
                     });
            for (const auto& [j, c] : labels) {
                if (!rewind) break;
                const ui::Rect box = boxes[choices[c].frame];
                rg.draw_label(*out, w, h, int(box.x), int(box.y), int(box.x + box.w), int(box.y + box.h), choices[c].text, s.props[labels.front().first].style, s.scale(),
                              looks[choices[c].frame], 1.0f, hots[choices[c].frame]);
            }
        }
        const MenuFrameTarget t{*out, w, h};
        static const bool place_old = std::getenv("OMC_VICTORY_PLACE_OLD") != nullptr;
        const float lift = art && !place_old ? -8.0f : 0.0f;
        const ui::Rect word{0.0f, mid_y + (kWordTop + lift) * k, float(w), (kWordBottom - kWordTop) * k};
        if (full && !art) {
            theme::Rgb c{255, 255, 255};
            ctx.player_color(ctx.own_seat(), c);
            const float tint[3] = {float(c.r) / 255.0f, float(c.g) / 255.0f, float(c.b) / 255.0f};
            paint_emblem(rg, t, {0.0f, mid_y + kEmblemTop * k, float(w), (kEmblemBottom - kEmblemTop) * k}, emblem, tint, 255);
        }
        draw_word(ui, rg, word, text_or(rg, "@UI/Text/Victory", "VICTORY!"), k * kWonWord, kWonPale);
        if (full) {
            ui.text(box_of({0.0f, mid_y + kNameTop * k, float(w), (kNameBottom - kNameTop) * k}), ctx.seat_name(ctx.own_seat()), theme::v2::kH3, theme::v2::kTextHi,
                    Align::Centre);
            for (const auto& [r, c] : own)
                paint_menu_button(&rg, t, r, choices[c].text, looks[choices[c].frame], hots.count(choices[c].frame) ? hots[choices[c].frame] : -1);
        }
        if (!behind.empty()) {
            const std::size_t half = std::size_t(float(w) * 0.5f * open), left = std::size_t(w) / 2 - std::min(half, std::size_t(w) / 2),
                              right = std::min(std::size_t(w), std::size_t(w) / 2 + half);
            for (std::size_t y = 0; y < h; ++y) {
                const std::size_t at = y * w * 4;
                std::copy_n(behind.begin() + std::ptrdiff_t(at), left * 4, out->begin() + std::ptrdiff_t(at));
                std::copy_n(behind.begin() + std::ptrdiff_t(at + right * 4), (w - right) * 4, out->begin() + std::ptrdiff_t(at + right * 4));
            }
        }
    }
    if (picked == "result/score_screen") ctx.close_result_dialog();
    else if (picked == "result/rewind") rewind_match(ctx, v.replay);
    else if (!picked.empty()) ctx.return_to_game();
}

}

bool screen_result_windows(Ui& ui, ShellCtx& ctx) {
    const ShellCtx::ResultView v = ctx.result();
    RetailGlue* rg = ctx.retail();
    if (!v.decided || !rg) return false;
    const RetailGlue::SkinScope skin(*rg, skin_of(v.mission ? ctx.match_race() : v.race[0]));
    if (v.victory) won_band(ui, ctx, *rg, v);
    else lost_window(ui, ctx, *rg, v);
    return true;
}

}
