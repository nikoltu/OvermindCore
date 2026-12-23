#include "omc/app/shell_screens.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

#include "omc/app/menu_frame.hpp"
#include "omc/app/shell_retail.hpp"

namespace omc::app::shell {

namespace {

constexpr float kWipeMs = 300.0f, kButtonsMs = 1000.0f;
constexpr float kSmallW = 560.0f, kSmallTop = 99.0f, kSmallH = 476.0f, kPictureTop = 87.0f, kPictureH = 171.0f, kPictureSide = 80.0f;
constexpr float kFirstRow = 268.0f, kRow = 70.0f, kButtonH = 54.0f, kSide = 94.0f, kWonWord = 1.8f, kLostWord = 0.8f;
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

void draw_word(Ui& ui, RetailGlue& rg, const ui::Rect& r, const std::string& word, float k) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out) return;
    const float wide = rg.text_width(word, kWordStyle, k);
    const Rect b = box_of(r);
    rg.draw_label(*out, ui.view_w(), ui.view_h(), b.x0, b.y0, b.x1, b.y1, word, kWordStyle, wide > r.w && wide > 0.0f ? k * r.w / wide : k, ui::FrameLook{},
                  1.0f);
}

void draw_band(std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h, float mid_y, float k, unsigned long rgb) {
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

void lost_window(Ui& ui, ShellCtx& ctx, RetailGlue& rg, const ShellCtx::ResultView& v) {
    const float k = float(ui.view_h()) / RetailGlue::kRefH;
    const float w = std::min(kSmallW * k, float(ui.view_w())), h = kSmallH * k;
    const ui::Rect panel{(float(ui.view_w()) - w) * 0.5f, kSmallTop * k, w, h};
    const ui::Rect top{panel.x + kPictureSide * k, panel.y + kPictureTop * k, panel.w - 2.0f * kPictureSide * k, kPictureH * k};
    if (ui.state().focus.empty()) ui.state().focus = "result/score_screen";
    ui.publish_region("result/dialog", box_of(panel), v.draw ? "DRAW" : "DEFEAT");
    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        const MenuFrameTarget t{*out, ui.view_w(), ui.view_h()};
        draw::fill_a(*out, t.w, t.h, 0, 0, int(t.w), int(t.h), 0, 0, 0, 170);
        paint_menu_frame(&rg, t, panel, std::string());
        const float plain[3] = {1.0f, 1.0f, 1.0f};
        paint_emblem(rg, t, top, result_emblem_ref(rg, t.w, t.h), plain, 200);
        draw_word(ui, rg, top, v.draw ? text_or(rg, "@UI/Text/Tie", "DRAW!") : text_or(rg, "@UI/Text/Defeat", "DEFEAT!"), k * kLostWord);
    }
    const auto row = [&](int i, const char* id, const std::string& text, const char* trigger, const char* hint) {
        const ui::Rect r{panel.x + kSide * k, panel.y + (kFirstRow + kRow * float(i)) * k, panel.w - 2.0f * kSide * k, kButtonH * k};
        Opts o;
        o.hint = hint;
        o.trigger = trigger;
        Ui::BareLook bl;
        bool hit = ui.bare_button(id, box_of(r), text, o, &bl);
        if (ui.state().focus == id && ui.enter_pending()) {
            ui.use_enter();
            hit = true;
        }
        ui::FrameLook lk = look_of(bl);
        if (ui.state().focus == id) lk.hover = 1.0f;
        if (std::vector<std::uint8_t>* out = ui.canvas()) paint_menu_button(&rg, {*out, ui.view_w(), ui.view_h()}, r, text, lk);
        return hit;
    };
    if (row(0, "result/options", text_or(rg, "@UI/Options", "Options"), "Options", "Sound, graphics and controls.")) ctx.router.follow("Options");
    if (row(1, "result/score_screen", text_or(rg, "@UI/GameResultDialog/ScoreScreen", "Score Screen"), "", "The numbers of this match."))
        ctx.close_result_dialog();
}

void won_band(Ui& ui, ShellCtx& ctx, RetailGlue& rg) {
    const float k = float(ui.view_h()) / RetailGlue::kRefH, mid_x = float(ui.view_w()) * 0.5f, mid_y = float(ui.view_h()) * 0.5f;
    const float ms = ctx.result_dialog_ms();
    const bool full = ms >= kButtonsMs;
    const RetailGlue::Scene* base = rg.scene("GameResultDialog/GameResultDialogTemplate", ui.view_w(), ui.view_h());
    RetailGlue::Scene s;
    if (base) s = *base;
    ui.publish_region("result/dialog", Rect{0, 0, int(ui.view_w()), int(ui.view_h())}, "VICTORY");

    struct Choice {
        const char* frame;
        const char* id;
        std::string text;
        const char* hint;
        int side;
    };
    const Choice choices[2] = {
        {"QuitButton", "result/score_screen", text_or(rg, "@UI/GameResultDialog/ScoreScreen", "Score Screen"), "The numbers of this match.", -1},
        {"ReturnToGameButton", "result/return_to_game", text_or(rg, "@UI/GameResultDialog/ReturnToGame", "Return to Game"), "Go on with this match.", 1}};
    std::map<std::string, ui::FrameLook> looks;
    std::vector<std::pair<ui::Rect, std::size_t>> own;
    std::string picked;
    if (full)
        for (std::size_t c = 0; c < 2; ++c) {
            const Choice& ch = choices[c];
            const int at = base ? rg.find(s, ch.frame) : -1;
            const float x = mid_x - kWideButton * 0.5f * k;
            ui::Rect r{x, mid_y + (kButtonTop + (ch.side < 0 ? 0.0f : kRow)) * k, kWideButton * k, kButtonH * k};
            if (at >= 0) {
                const int d = s.frames[std::size_t(at)].depth;
                if (const int rewind = rg.find(s, "ConvertToReplayButton"); rewind >= 0 && ch.side > 0) {
                    const float up = s.frames[std::size_t(at)].rect.y - s.frames[std::size_t(rewind)].rect.y;
                    for (std::size_t j = std::size_t(at); j < s.frames.size() && (j == std::size_t(at) || s.frames[j].depth > d); ++j) s.frames[j].rect.y -= up;
                }
                r = rg.hit_rect(s, at);
                s.props[std::size_t(at)].hidden = false;
                for (std::size_t j = std::size_t(at) + 1; j < s.frames.size() && s.frames[j].depth > d; ++j) {
                    if (s.frames[j].name == "Label") {
                        s.frames[j].text = ch.text;
                        s.props[j].has_text = true;
                    }
                    if (s.frames[j].name == "NormalImage") s.props[j].layer[0].texture = "@@UI/GameResultButtonNormal";
                    if (s.frames[j].name == "HoverImage") s.props[j].layer[0].texture = "@@UI/GameResultButtonHover";
                }
            } else {
                own.emplace_back(r, c);
            }
            Opts o;
            o.hint = ch.hint;
            Ui::BareLook bl;
            if (ui.bare_button(ch.id, box_of(r), ch.text, o, &bl)) picked = ch.id;
            looks[ch.frame] = look_of(bl);
        }

    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        const std::uint32_t w = ui.view_w(), h = ui.view_h();
        const float open = std::clamp(ms / kWipeMs, 0.0f, 1.0f);
        std::vector<std::uint8_t> behind;
        if (open < 1.0f) behind = *out;
        const std::string own_emblem = result_emblem_ref(rg, w, h), badge = "@@UI/MultiplayerLoadingPanelPlayerFrameRaceIcon";
        const std::string emblem = rg.image(badge).ok() ? badge : own_emblem;
        const std::string glow = rg.race_constant("StandardBorder");
        draw_band(*out, w, h, mid_y, k, glow.size() == 6 ? std::strtoul(glow.c_str(), nullptr, 16) : 0x3dcca3ul);
        if (base) {
            rg.paint(s, *out, w, h,
                     [&looks](const std::string& owner) {
                         auto it = looks.find(owner);
                         return it != looks.end() ? it->second : ui::FrameLook{};
                     },
                     [&](const ui::SolvedFrame& f) {
                         if (f.name == "ConvertToReplayButton" || f.name == "FlashFrame") return true;
                         if (!full && (f.name == "QuitButton" || f.name == "ReturnToGameButton")) return true;
                         return !emblem.empty() && f.texture == emblem;
                     });
        }
        const MenuFrameTarget t{*out, w, h};
        const ui::Rect word{0.0f, mid_y + kWordTop * k, float(w), (kWordBottom - kWordTop) * k};
        if (full) {
            theme::Rgb c{255, 255, 255};
            ctx.team_color(0, c);
            const float tint[3] = {float(c.r) / 255.0f, float(c.g) / 255.0f, float(c.b) / 255.0f};
            paint_emblem(rg, t, {0.0f, mid_y + kEmblemTop * k, float(w), (kEmblemBottom - kEmblemTop) * k}, emblem, tint, 255);
        }
        draw_word(ui, rg, word, text_or(rg, "@UI/Text/Victory", "VICTORY!"), k * kWonWord);
        if (full) {
            ui.text(box_of({0.0f, mid_y + kNameTop * k, float(w), (kNameBottom - kNameTop) * k}), ctx.player_name(), theme::v2::kH3, theme::v2::kTextHi,
                    Align::Centre);
            for (const auto& [r, c] : own) paint_menu_button(&rg, t, r, choices[c].text, looks[choices[c].frame]);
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
    else if (!picked.empty()) ctx.return_to_game();
}

}

bool screen_result_windows(Ui& ui, ShellCtx& ctx) {
    const ShellCtx::ResultView v = ctx.result();
    RetailGlue* rg = ctx.retail();
    if (!v.decided || !rg) return false;
    const RetailGlue::SkinScope skin(*rg, skin_of(v.race[0]));
    if (v.victory) won_band(ui, ctx, *rg);
    else lost_window(ui, ctx, *rg, v);
    return true;
}

}
