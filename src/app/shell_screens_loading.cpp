#include "omc/app/panel_label.hpp"
#include "omc/app/shell_mission_panel.hpp"
#include "omc/app/shell_screens.hpp"

#include <algorithm>
#include <cstdio>

namespace omc::app::shell {

namespace v2 = theme::v2;
namespace L = layout::s30_loading;

namespace {
const char* race_word(Race r) { return r == Race::Protoss ? "Protoss" : (r == Race::Zerg ? "Zerg" : "Terran"); }
LobbyRace as_lobby(Race r) { return r == Race::Protoss ? LobbyRace::Protoss : (r == Race::Zerg ? LobbyRace::Zerg : LobbyRace::Terran); }
}

namespace {
void loading_heading(Ui& ui, RetailGlue& rg, const RetailGlue::Scene& sc, const campaign::MissionInfo& m, Rect body) {
    constexpr float kSubtitleGap = 20.0f, kTitleGap = 10.0f, kLine = 1.25f;
    const Align centre = Align::Centre;
    float bottom = float(body.y0) - kSubtitleGap * sc.scale();
    const auto line = [&](const char* label, const std::string& s) {
        std::string style;
        if (s.compare(0, 8, "<s val=\"") == 0) style = s.substr(8, s.find('"', 8) - 8);
        else if (const int i = rg.find(sc, label); i >= 0) style = sc.props[std::size_t(i)].style;
        const float top = bottom - font_line(rg, campaign_style(rg, style), kLine) * sc.scale();
        const Rect r{body.x0, int(top), body.x1, int(bottom)};
        if (!plain_text(s).empty()) retail_text(ui, rg, r, s, style, false, nullptr, &centre);
        ui.publish_region(std::string("layout/") + label, r, plain_text(s));
        bottom = top - kTitleGap * sc.scale();
    };
    line("CampaignSubtitleLabel", m.subtitle);
    line("CampaignTitleLabel", m.title);
}

bool mission_loading_layout(Ui& ui, ShellCtx& ctx, const ShellCtx::LoadView& v, RetailGlue& rg, const RetailGlue::Scene& sc) {
    const campaign::MissionInfo& m = *v.mission;
    chrome(ui, ctx, "", kChromeBare, "");
    const Rect full = ui.view();
    mission_loading_picture(ui, full, ctx.data_image(m.loading_image), m.loading_scale);
    ui.publish_region("loading/mission_image", full, m.loading_image);
    const float frac = v.bar;
    const bool placed = m.loading_text.placed();
    const bool headed = !placed && m.loading_text.w > 0 && m.loading_text.h > 0;
    std::map<std::string, std::string> text = {{"CampaignTitleLabel", placed || headed ? std::string() : m.title},
                                                     {"CampaignSubtitleLabel", headed ? std::string() : plain_text(m.subtitle)},
                                                     {"CampaignTextLabel", placed ? std::string() : m.summary},
                                                     {"LoadingBarLabel", placed || headed ? std::string() : v.total ? v.stage : std::string("Preparing")}};
    std::vector<std::string> skip = {"LoadingImage", "BackgroundImage", "MeleePanel", "CustomLoadingPanel", "LoadingHelpLabel",
                                     "LoadingHelpBackgroundImage", "LoadingLegalLabelKRNGL", "LoadingLegalBackgroundImageKRNGL",
                                     "LoadingStartupLabel", "LoadingBarCancelButton", "LoadingBarDownloadingFrame", "LoadingBarImage"};
    for (const auto& t : text) skip.push_back(t.first);
    paint_campaign_scene(ui, rg, sc, skip);
    if (headed)
        for (const char* own : {"CampaignTitleLabel", "CampaignSubtitleLabel"}) text.erase(own);
    campaign_labels(ui, rg, sc, text);
    if (headed) loading_heading(ui, rg, sc, m, frame_rect(loading_text_rect(m.loading_text, float(ui.view_w()), float(ui.view_h()), sc.scale())));
    if (placed) {
        const campaign::LoadingText& t = m.loading_text;
        const float k = sc.scale();
        const Rect at = frame_rect(loading_text_rect(t, float(ui.view_w()), float(ui.view_h()), k));
        placed_text(ui, rg, at, t.text);
        ui.publish_region("loading/placed_text", at, plain_text(t.text));
    }
    if (const int ti = rg.find(sc, "CampaignTitleLabel"); ti >= 0) ui.publish_region("loading/mission_title", frame_rect(rg.px_rect(sc, ti)), plain_text(m.title));
    if (const int si = rg.find(sc, "CampaignTextLabel"); si >= 0)
        ui.publish_region("loading/mission_summary", frame_rect(rg.px_rect(sc, si)), plain_text(m.summary));
    if (const int hi = v.help.empty() ? -1 : rg.find(sc, "LoadingHelpLabel"); hi >= 0) {
        const Rect at = frame_rect(rg.px_rect(sc, hi));
        retail_text(ui, rg, at, v.help, sc.props[std::size_t(hi)].style, true);
        ui.publish_region("loading/restart_help", at, plain_text(v.help));
    }
    const int fi = rg.find(sc, "LoadingBarFrameImage", "LoadingBar_Terr");
    const int bi = rg.find(sc, "LoadingBarImage", "LoadingBar_Terr");
    if (fi >= 0) {
        const Rect b = frame_rect(rg.px_rect(sc, fi));
        ui.publish_region("loading/bar", b);
        std::vector<std::uint8_t>* out = ui.canvas();
        if (out && bi >= 0 && frac > 0.0f) {
            const ui::PaintProps& p = sc.props[std::size_t(bi)];
            const ui::PaintImage img = rg.image(p.layer[0].texture);
            if (img.ok()) {
                const float k = sc.scale();
                const int pad_x = int(21.0f * k), pad_y = int(23.0f * k);
                const int x1 = b.x0 + int(float(b.w()) * frac);
                ui::PaintTarget t;
                t.rgba = out;
                t.w = ui.view_w();
                t.h = ui.view_h();
                ui::blit_frame(t, b.x0 - pad_x, b.y0 - pad_y, x1 + pad_x, b.y1 + pad_y, img, ui::SliceKind::Stretch, false, k, 255, 255,
                               255, p.alpha, p.additive);
                paint_campaign_scene(ui, rg, sc, {}, {}, fi);
            }
        }
    }
    toasts(ui, ctx);
    return true;
}

bool mission_loading(Ui& ui, ShellCtx& ctx, const ShellCtx::LoadView& v) {
    const campaign::MissionInfo& m = *v.mission;
    if (!campaign_layout_old())
        if (RetailGlue* rg = ctx.retail()) {
            const RetailGlue::SkinScope terran(*rg, "Terr");
            if (const RetailGlue::Scene* sc = rg->scene("ScreenLoading/ScreenLoading", ui.view_w(), ui.view_h(), {"LoadingBar_Terr"}))
                return mission_loading_layout(ui, ctx, v, *rg, *sc);
        }
    chrome(ui, ctx, "", kChromeBare, "");
    const Rect full = ui.view();
    ui.fill(full, v2::kBgBase);
    ui.image(full, ctx.data_image(m.loading_image), loading_fit(m.loading_scale), "");
    ui.publish_region("loading/mission_image", full, m.loading_image);
    const Rect band = ui.at(0.0f, 760.0f, layout::kCanvasW, 440.0f);
    ui.fill(Rect{full.x0, band.y0, full.x1, full.y1}, v2::kBgBase, 200);
    const Rect title = ui.at(120.0f, 790.0f, 1200.0f, 56.0f);
    ui.text(title, m.title, v2::kH1, v2::kTextHi);
    ui.publish_region("loading/mission_title", title, m.title);
    ui.text(ui.at(120.0f, 852.0f, 1200.0f, 28.0f), plain_text(m.subtitle), v2::kLabel, v2::kTextMuted);
    const Rect sum = ui.at(120.0f, 896.0f, 1300.0f, 150.0f);
    text_block(ui, sum, m.summary, v2::kBody, v2::kTextBody, ui.px(30.0f));
    ui.publish_region("loading/mission_summary", sum, plain_text(m.summary));
    const Rect bar = ui.at(120.0f, 1068.0f, 1893.0f, 16.0f);
    ui.progress(bar, v.total ? v.bar : -1.0f);
    ui.publish_region("loading/bar", bar);
    ui.text(ui.at(120.0f, 1096.0f, 1200.0f, 28.0f), v.total ? v.stage : std::string("Preparing"), v2::kSmall, v2::kTextBody);
    char buf[64];
    const int secs = int(v.elapsed_ms / 1000.0f);
    std::snprintf(buf, sizeof buf, "%d / %d   %d:%02d", int(v.done), int(v.total), secs / 60, secs % 60);
    ui.text(ui.at(1613.0f, 1096.0f, 400.0f, 28.0f), buf, v2::kSmall, v2::kTextMuted, Align::Right);
    toasts(ui, ctx);
    return true;
}
}

bool screen_loading(Ui& ui, ShellCtx& ctx) {
    const ShellCtx::LoadView v = ctx.loading();
    if (v.mission) return mission_loading(ui, ctx, v);
    if (!loading_glue_old() && screen_loading_glue(ui, ctx)) return true;
    chrome(ui, ctx, "", kChromeBare, "ESC Cancel");
    ui.fluid_centred(L::kH1MapName.x, L::kH1MapName.x + L::kH1MapName.w);

    ui.text(ui.at(L::kH1MapName), v.map, v2::kH1, v2::kTextHi, Align::Centre);
    std::vector<int> teams;
    for (const MeleeSlot& s : v.players) teams.push_back(s.team);
    const std::vector<std::vector<int>> cols = team_columns(teams);
    const std::string fmt = v.players.size() > 2 ? format_label(cols) : std::string("1V1");
    const std::string mode = v.replay ? std::string("REPLAY") : fmt + " MELEE - " + ShellSettings::speed_name(ctx.settings.game_speed());
    ui.text(ui.at(L::kLabel1v1Melee), mode, v2::kLabel, v2::kTextMuted, Align::Centre);

    if (v.players.size() > 2) {
        const float x0 = L::kPlayerCard.x, x1 = L::kPlayerCard2.x + L::kPlayerCard2.w;
        const float y0 = L::kPlayerCard.y, h = L::kPlayerCard.h, gap = 48.0f;
        std::size_t deepest = 1;
        for (const auto& c : cols) deepest = std::max(deepest, c.size());
        const float col_w = (x1 - x0 - gap * float(cols.size() - 1)) / float(cols.size());
        const float card_h = (h - 12.0f * float(deepest - 1)) / float(deepest);
        const int seat = ctx.own_seat();
        const int you = std::size_t(seat) < v.players.size() && v.players[std::size_t(seat)].controller == MeleeSlot::Controller::Human ? seat : -1;
        for (std::size_t c = 0; c < cols.size(); ++c) {
            const float cx = x0 + (col_w + gap) * float(c);
            if (c > 0) ui.text(ui.at(cx - gap, y0 + h / 2.0f - 20.0f, gap, 40.0f), "VS", v2::kLabel, v2::kTextFaint, Align::Centre);
            for (std::size_t k = 0; k < cols[c].size(); ++k) {
                const int p = cols[c][k];
                const MeleeSlot& s = v.players[std::size_t(p)];
                const Rect card = ui.at(cx, y0 + (card_h + 12.0f) * float(k), col_w, card_h);
                ui.panel(card);
                ui.publish_region("loading/player" + std::to_string(p), card);
                theme::Rgb tc{};
                if (ctx.player_color(p, tc)) ui.fill(Rect{card.x0, card.y0, card.x0 + ui.px(8.0f), card.y1}, tc);
                std::string name = ctx.seat_name(p);
                if (p != you && !v.replay && s.controller != MeleeSlot::Controller::Human)
                    name += std::string(" - ") + ShellSettings::difficulty_name(s.difficulty > 0 ? s.difficulty : ctx.settings.ai_difficulty());
                const int pad = ui.px(24.0f), mark = std::min(ui.px(48.0f), std::max(1, card.h() / 3));
                ui.text(Rect{card.x0 + pad, card.y0 + ui.px(12.0f), card.x1 - ui.px(12.0f), card.y0 + ui.px(48.0f)}, name, v2::kH3, v2::kTextHi);
                const IconAtlas::Icon* icon = ctx.race_mark(as_lobby(s.race));
                const Rect mr{card.x0 + pad, card.y0 + ui.px(56.0f), card.x0 + pad + mark, card.y0 + ui.px(56.0f) + mark};
                ui.picture(mr, icon);
                ui.text(Rect{icon ? mr.x1 + ui.px(12.0f) : mr.x0, mr.y0, card.x1 - ui.px(12.0f), mr.y1}, race_word(s.race), v2::kBody, v2::kTextBody);
            }
        }
    }

    if (v.players.size() <= 2) {
        ui.panel(ui.at(L::kPlayerCard));
        theme::Rgb tc{};
        const bool have_tc = ctx.player_color(ctx.own_seat(), tc);
        const Rect frame = ui.at(L::kPortraitFrame170x258);
        ui.portrait(frame, ctx.player_portrait());
        ui.publish_region("loading/you_portrait", frame);
        ui.text(ui.at(L::kName), ctx.seat_name(ctx.own_seat()), v2::kH3, v2::kTextHi);
        const Rect mark = ui.at(L::kRaceMark);
        const IconAtlas::Icon* icon = ctx.race_mark(as_lobby(v.race[0]));
        ui.picture(mark, icon);
        const Rect rr = ui.at(L::kRace);
        ui.text(icon ? rr : Rect{mark.x0, rr.y0, rr.x1, rr.y1}, race_word(v.race[0]), v2::kBody, v2::kTextBody);
        if (have_tc) ui.fill(ui.at(L::kTeamColourBar), tc);
    }
    if (v.players.size() <= 2) ui.text(ui.at(L::kVs), "VS", v2::kH1, v2::kTextFaint, Align::Centre);
    if (v.players.size() <= 2) {
        const Rect card = ui.at(L::kPlayerCard2);
        ui.panel(card);
        theme::Rgb tc{};
        const bool have_tc = ctx.player_color(ctx.rival_seat(), tc);
        const Rect frame = ui.at(L::kAIAvatarFrame);
        ui.image(frame, ctx.ai_avatar(), draw::Fit::Contain, "A.I.", 1.0f);
        ui.publish_region("loading/ai_portrait", frame);
        std::string name = ctx.seat_name(ctx.rival_seat());
        const std::size_t rival = std::size_t(ctx.rival_seat());
        const bool computer = rival >= v.players.size() || v.players[rival].controller != MeleeSlot::Controller::Human;
        if (!v.replay && computer) name += std::string(" - ") + ShellSettings::difficulty_name(ctx.settings.ai_difficulty());
        ui.text(ui.at(L::kAI), name, v2::kH3, v2::kTextHi, Align::Right);
        const Rect nr = ui.at(L::kAI);
        const int mark_side = ui.px(48.0f);
        const IconAtlas::Icon* icon = ctx.race_mark(as_lobby(v.race[1]));
        const Rect mark{nr.x1 - mark_side, nr.y1 + ui.px(16.0f), nr.x1, nr.y1 + ui.px(16.0f) + mark_side};
        ui.picture(mark, icon);
        ui.text(Rect{nr.x0, mark.y0 + ui.px(8.0f), icon ? mark.x0 - ui.px(12.0f) : nr.x1, mark.y0 + ui.px(36.0f)}, race_word(v.race[1]), v2::kBody, v2::kTextBody,
                Align::Right);
        if (have_tc) ui.fill(Rect{nr.x1 - ui.px(360.0f), mark.y1 + ui.px(24.0f), nr.x1, mark.y1 + ui.px(32.0f)}, tc);
    }

    ui.image(ui.at(L::kMapPreview240), v.map_index > 0 ? ctx.map_preview(v.map_index) : nullptr, draw::Fit::Contain, "No preview", 2.0f);
    ui.text(ui.at(L::kTipLine), "Hold Alt to show the life bars of every unit.", v2::kSmall, v2::kTextMuted, Align::Centre);

    const Rect bar = ui.at(L::kProgressBarDoneTotal);
    ui.progress(bar, v.total ? v.bar : -1.0f);
    ui.publish_region("loading/bar", bar);
    ui.text(ui.at(L::kStageLabel), v.total ? v.stage : std::string("Preparing"), v2::kSmall, v2::kTextBody);
    char buf[64];
    const int secs = int(v.elapsed_ms / 1000.0f);
    if (v.total) std::snprintf(buf, sizeof buf, "%d / %d   %d:%02d", int(v.done), int(v.total), secs / 60, secs % 60);
    else std::snprintf(buf, sizeof buf, "%d:%02d", secs / 60, secs % 60);
    ui.text(ui.at(L::kNTotal), buf, v2::kSmall, v2::kTextMuted, Align::Right);
    toasts(ui, ctx);
    return true;
}

}
