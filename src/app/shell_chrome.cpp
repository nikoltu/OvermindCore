#include "omc/app/shell_screens.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <map>

#include "omc/app/front_end.hpp"
#include "omc/app/shell_emblem.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/core/client_identity.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;

constexpr std::uint8_t kOverMatchAlpha = 210;

ScreenFn screen_fn(ScreenId id) {
    switch (id) {
        case ScreenId::GlueRoot: return &screen_home;
        case ScreenId::Lobby: return &screen_setup;
        case ScreenId::Loading: return &screen_loading;
        case ScreenId::GameResult: return &screen_result;
        case ScreenId::Score: return &screen_score;
        case ScreenId::Options: return &screen_settings;
        case ScreenId::Profile: return &screen_profile;
        case ScreenId::Portraits: return &screen_portraits;
        case ScreenId::ReplayBrowse: return &screen_replays;
        case ScreenId::Credits: return &screen_about;
        case ScreenId::Widgets: return &screen_widgets;
        case ScreenId::Custom: return &screen_custom;
        case ScreenId::Campaign: return &screen_campaign;
        case ScreenId::CampaignDifficulty: return campaign::mission_catalog_old() ? nullptr : &screen_campaign_difficulty;
        case ScreenId::Lan: return &screen_lan;
        default: return nullptr;
    }
}

bool nav_edges_old() {
    static const bool old = std::getenv("OMC_SHELL_NAV_EDGES_OLD") != nullptr;
    return old;
}

namespace {

struct NavEntry {
    const char* frame;
    const char* trigger;
    const char* nav_trigger;
    const char* hint;
    ScreenId sel[2];
};

const NavEntry kNav[] = {
    {"HomeButton", "", "nav/HomeButton", "Home.", {ScreenId::GlueRoot, ScreenId::Home}},
    {"CampaignButton", "CampaignSoonButton", "nav/CampaignButton", "The story campaigns come after version 1.0.", {ScreenId::Campaign, ScreenId::Campaign}},
    {"CooperativeButton", nullptr, nullptr, "Co-op needs the online service and is not part of this client.", {ScreenId::Count, ScreenId::Count}},
    {"MultiplayerButton", "PlayButton", "nav/MultiplayerButton", "Pick the map, the races, the A.I. tier and the speed.", {ScreenId::Lobby, ScreenId::VersusAI}},
    {"CustomButton", "CustomButton", "nav/CustomButton", "Any map, every start location, the match options.", {ScreenId::Custom, ScreenId::Custom}},
    {"CollectionButton", "ProfileButton", "nav/CollectionButton", "Your name, race, portrait and record.", {ScreenId::Profile, ScreenId::Portraits}},
    {"ReplayButton", "ReplayButton", "nav/ReplayButton", "Watch a recorded match or resume a saved one.", {ScreenId::ReplayBrowse, ScreenId::ReplayBrowse}},
};

void go(ShellCtx& ctx, const char* trigger) {
    if (!trigger) return;
    if (!nav_edges_old()) {
        if (ctx.router.edge_for(trigger)) ctx.router.follow(trigger);
        return;
    }
    if (!trigger[0]) {
        ctx.router.unwind_to(ScreenId::GlueRoot);
        return;
    }
    if (ctx.router.edge_for(trigger)) {
        ctx.router.follow(trigger);
        return;
    }
    ctx.router.unwind_to(ScreenId::GlueRoot);
    ctx.router.follow(trigger);
}

Rect to_rect(const ui::Rect& r) {
    return Rect{int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h))};
}

bool retail_top(Ui& ui, ShellCtx& ctx, RetailGlue& rg, unsigned flags, bool& back) {
    const RetailGlue::Scene* nav = rg.scene("ScreenNavigationSC2/ScreenNavigationSC2", ui.view_w(), ui.view_h());
    if (!nav) return false;
    std::map<std::string, ui::FrameLook> looks;
    const ScreenId top = ctx.router.top();
    const bool show_back = (flags & kChromeBack) != 0;
    for (const NavEntry& e : kNav) {
        const int i = rg.find(*nav, e.frame);
        if (i < 0) continue;
        if (show_back && std::string(e.frame) == "HomeButton") continue;
        const Rect r = to_rect(rg.hit_rect(*nav, i));
        const char* trig = nav_edges_old() ? e.trigger : e.nav_trigger;
        Opts o;
        o.trigger = trig ? trig : "";
        o.hint = e.hint;
        o.enabled = trig != nullptr;
        Ui::BareLook bl;
        const std::string label = rg.text(std::string("@UI/ScreenNavigationSC2/") + e.frame);
        if (ui.bare_button(std::string("nav/") + e.frame, r, label.empty() ? e.frame : label, o, &bl)) go(ctx, trig);
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        lk.disabled = !bl.enabled;
        lk.toggled = (top == e.sel[0] || top == e.sel[1]) ? 1.0f : 0.0f;
        looks[e.frame] = lk;
        ui.focus_outline(r, bl.focused);
    }
    if (show_back) {
        const int i = rg.find(*nav, "BackButton");
        if (i >= 0) {
            const FlowEdge* e = ctx.router.cancel_edge();
            Opts o;
            o.trigger = e ? e->trigger : "";
            o.hint = "Back (Esc).";
            Ui::BareLook bl;
            if (ui.bare_button("chrome/back", to_rect(rg.hit_rect(*nav, i)), "Back", o, &bl)) {
                ctx.router.cancel();
                back = true;
            }
            ui::FrameLook lk;
            lk.hover = bl.hover;
            lk.pressed = bl.pressed;
            looks["BackButton"] = lk;
        }
    }
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out) return true;
    rg.paint(*nav, *out, ui.view_w(), ui.view_h(),
             [&looks](const std::string& owner) {
                 auto it = looks.find(owner);
                 if (it != looks.end()) return it->second;
                 ui::FrameLook hidden;
                 hidden.hide = true;
                 return hidden;
             },
             [](const ui::SolvedFrame& f) {
                 return f.name == "PartyPanel" || f.name == "TournamentAlertFrame" || f.name == "NewContentFrame" ||
                        f.name == "CoopStimpackContainer" || f.name == "HomeIcon" || f.name == "HomeIconHover" ||
                        f.name == "ContentFeedCustomFeaturedPanel";
             });
    if (!show_back) {
        const int icon = rg.find(*nav, "HomeIcon", "HomeButton");
        if (icon >= 0) ui.picture(to_rect(rg.px_rect(*nav, icon)), &shell_emblem(true));
    }
    return true;
}

int retail_bottom(Ui& ui, ShellCtx& ctx, RetailGlue& rg, int right_edge) {
    const RetailGlue::Scene* fg = rg.scene("ScreenForegroundSC2/ScreenForegroundSC2", ui.view_w(), ui.view_h());
    if (!fg) return right_edge;
    const int menu = rg.find(*fg, "MenuButton");
    const int clock = rg.find(*fg, "GlueClock");
    if (menu < 0 || clock < 0) return right_edge;
    const Rect mr = to_rect(rg.hit_rect(*fg, menu));
    Opts o;
    o.trigger = "menu/Options";
    o.hint = "Settings: gameplay, video, audio and controls.";
    Ui::BareLook bl;
    if (ui.bare_button("chrome/menu", mr, "Menu", o, &bl)) go(ctx, "menu/Options");
    ui.focus_outline(mr, bl.focused);
    std::vector<std::uint8_t>* out = ui.canvas();
    if (out) {
        ui::FrameLook mlk;
        mlk.hover = bl.hover;
        mlk.pressed = bl.pressed;
        auto look = [mlk](const std::string& owner) { return owner == "MenuButton" ? mlk : ui::FrameLook{}; };
        for (const char* n : {"MenuButtonBlur", "GlueClockBlur", "MenuButton", "GlueClock"}) {
            const int i = rg.find(*fg, n);
            if (i >= 0) rg.paint(*fg, *out, ui.view_w(), ui.view_h(), look, nullptr, i);
        }
        const int label = rg.find(*fg, "Label", "GlueClock");
        if (label >= 0) {
            const std::time_t now = ctx.fe.wall_time();
            char buf[16] = {0};
            if (const std::tm* lt = std::localtime(&now)) std::strftime(buf, sizeof buf, "%H:%M", lt);
            const Rect lr = to_rect(rg.px_rect(*fg, label));
            rg.draw_label(*out, ui.view_w(), ui.view_h(), lr.x0, lr.y0, lr.x1, lr.y1, buf, "BattlenetGlueClock", fg->scale(), ui::FrameLook{},
                          1.0f);
        }
    }
    ui.publish_region("chrome/clock", to_rect(rg.px_rect(*fg, clock)));
    return std::min(right_edge, to_rect(rg.px_rect(*fg, menu)).x0);
}

}

bool chrome(Ui& ui, ShellCtx& ctx, const std::string& title, unsigned flags, const std::string& legend) {
    namespace L = layout::s10_home;
    bool back = false;
    const std::vector<FluidSpan> body_spans = ui.fluid_spans();
    ui.fluid({FluidSpan{720.0f, 1700.0f, 1.0f}});
    ui.show_badges = ctx.settings.hotkey_badges();
    if (ctx.in_match()) ui.fill(Rect{0, 0, int(ui.view_w()), int(ui.view_h())}, v2::kBgBase, kOverMatchAlpha);
    else ui.background(ctx.settings.bg_motion());
    const int line = std::max(1, ui.px(v2::kLineW));
    RetailGlue* rg = (flags & kChromeBare) ? nullptr : ctx.retail();
    if (rg && ui.painting() && !ctx.in_match())
        if (const RetailGlue::Scene* home = rg->scene("ScreenHome/ScreenHome", ui.view_w(), ui.view_h())) {
            const int v = rg->find(*home, "Vignette");
            if (v >= 0) rg->paint(*home, *ui.canvas(), ui.view_w(), ui.view_h(), nullptr, nullptr, v);
        }
    if (rg && retail_top(ui, ctx, *rg, flags, back)) {
        if (!(flags & kChromeHome) && !title.empty()) ui.text(ui.at(64.0f, 80.0f, 1200.0f, 40.0f), title, v2::kH3, v2::kTextHi);
        if (flags & kChromePlate) {
            const Rect plate = ui.at(L::kIdentityPlate);
            const std::string name = ctx.player_name();
            Opts o;
            o.trigger = "ProfileButton";
            o.hint = "Your name, race, portrait and record.";
            Ui::BareLook bl;
            if (ctx.router.edge_for("ProfileButton") != nullptr) {
                if (ui.bare_button("chrome/plate", plate, name, o, &bl)) ctx.router.follow("ProfileButton");
            } else {
                ui.publish_region("chrome/plate", plate, name);
            }
            const Rect frame{plate.x0, plate.y0, plate.x0 + ui.px(47.0f), plate.y1};
            ui.portrait(frame, ctx.player_portrait());
            ui.publish_region("chrome/plate_portrait", frame);
            const int tx = frame.x1 + ui.px(16.0f);
            ui.text(Rect{tx, plate.y0 + ui.px(8.0f), plate.x1 - ui.px(12.0f), plate.y0 + ui.px(40.0f)}, name, v2::kH3,
                    bl.hover > 0.5f ? v2::kTextHi : v2::kTextBody);
            ui.text(Rect{tx, plate.y0 + ui.px(40.0f), plate.x1 - ui.px(12.0f), plate.y1 - ui.px(6.0f)}, lobby_race_name(ctx.settings.profile_race()),
                    v2::kSmall, v2::kTextMuted);
        }
        flags |= kChromeBare;
    } else {
        rg = nullptr;
    }
    if (!(flags & kChromeBare)) {
        const Rect bar = ui.band(L::kTopBar.y, L::kTopBar.h);
        ui.fill(bar, v2::kSurface1);
        ui.fill(Rect{bar.x0, bar.y1 - line, bar.x1, bar.y1}, v2::kLine1);
        ui.publish_region("chrome/top", bar);
        if (flags & kChromeHome) {
            const Rect em = ui.at(L::kEmblem);
            const IconAtlas::Icon& icon = shell_emblem(true);
            ui.picture(em, &icon);
            ui.text(ui.at(L::kProductWordmark), identity::kWordmark, v2::kH2, v2::kTextHi);
        } else {
            if (flags & kChromeBack) {
                const FlowEdge* e = ctx.router.cancel_edge();
                Opts o;
                o.trigger = e ? e->trigger : "";
                o.hint = "Back (Esc).";
                if (ui.button("chrome/back", ui.at(layout::s20_skirmish_setup::kBack), "<", ButtonKind::Ghost, o)) {
                    ctx.router.cancel();
                    back = true;
                }
            }
            ui.text(ui.at(layout::s20_skirmish_setup::kSkirmish), title, v2::kH2, v2::kTextHi);
        }
        if (flags & kChromePlate) {
            const Rect plate = ui.at(L::kIdentityPlate);
            const bool can_open = ctx.router.edge_for("ProfileButton") != nullptr;
            const std::string name = ctx.player_name();
            if (can_open) {
                Opts o;
                o.trigger = "ProfileButton";
                o.hint = "Your name, race, portrait and record.";
                if (ui.button("chrome/plate", plate, "", ButtonKind::Normal, o)) ctx.router.follow("ProfileButton");
            } else {
                ui.fill(plate, v2::kSurface2);
                ui.edge(plate, v2::kLine2);
                ui.publish_region("chrome/plate", plate, name);
            }
            const Rect frame{plate.x0, plate.y0, plate.x0 + ui.px(47.0f), plate.y1};
            ui.portrait(frame, ctx.player_portrait());
            ui.publish_region("chrome/plate_portrait", frame);
            const int tx = frame.x1 + ui.px(16.0f);
            ui.text(Rect{tx, plate.y0 + ui.px(8.0f), plate.x1 - ui.px(12.0f), plate.y0 + ui.px(40.0f)}, name, v2::kH3, v2::kTextHi);
            ui.text(Rect{tx, plate.y0 + ui.px(40.0f), plate.x1 - ui.px(12.0f), plate.y1 - ui.px(6.0f)}, lobby_race_name(ctx.settings.profile_race()), v2::kSmall,
                    v2::kTextMuted);
        }
    }
    const Rect hint = ui.band(L::kHintBar.y, L::kHintBar.h);
    ui.fill(hint, v2::kSurface1);
    ui.fill(Rect{hint.x0, hint.y0, hint.x1, hint.y0 + line}, v2::kLine1);
    ui.publish_region("chrome/hint", hint);
    const Rect block = ui.at(L::kHintBar);
    const int margin = ui.px(v2::kMargin);
    const std::string ver = std::string(identity::kSlug) + " " + ctx.version();
    const int vw = ui.text_width(ver, v2::kSmall);
    const int right = rg ? retail_bottom(ui, ctx, *rg, block.x1) : block.x1;
    const Rect vr{right - margin - vw, hint.y0, right - margin, hint.y1};
    ui.text(vr, ver, v2::kSmall, v2::kTextMuted, Align::Right);
    ui.publish_region("chrome/version", vr, ver);
    const int lw = legend.empty() ? 0 : ui.text_width(legend, v2::kSmall);
    const int lx = (block.x0 + block.x1 - lw) / 2;
    if (lw) ui.text(Rect{lx, hint.y0, lx + lw, hint.y1}, legend, v2::kSmall, v2::kTextMuted);
    const int help_x1 = lw ? lx - margin / 2 : vr.x0 - margin / 2;
    ui.text(Rect{block.x0 + margin, hint.y0, help_x1, hint.y1}, ui.hint(), v2::kSmall, v2::kTextBody);
    ui.fluid(body_spans);
    return back;
}

void toasts(Ui& ui, ShellCtx& ctx) {
    if (!ui.painting()) return;
    const std::vector<ShellFx::Toast>& ts = ctx.fx.toasts();
    int y = ui.at(0, 112, 0, 0).y0;
    const int h = ui.px(64.0f), pad = ui.px(32.0f), gap = ui.px(8.0f);
    for (const ShellFx::Toast& t : ts) {
        const int tw = std::min(int(ui.view_w()) - pad * 2, ui.text_width(t.text, v2::kBody) + pad * 2);
        const int x0 = (int(ui.view_w()) - tw) / 2;
        const Rect r{x0, y, x0 + tw, y + h};
        const float fade = t.ttl_ms < 400.0f ? t.ttl_ms / 400.0f : 1.0f;
        ui.fill(r, v2::kSurface2, std::uint8_t(255.0f * fade));
        ui.edge(r, t.error ? v2::kErr : v2::kLine3, v2::kLineW, std::uint8_t(255.0f * fade));
        if (fade > 0.5f) ui.text(r.inset(ui.px(12.0f)), t.text, v2::kBody, t.error ? v2::kErr : v2::kTextBody, Align::Centre);
        y += h + gap;
    }
}

Confirm confirm(Ui& ui, const std::string& id, const std::string& title, const std::string& body, const std::string& no_label,
                const std::string& yes_label, bool danger) {
    namespace M = layout::m01_confirm;
    const bool was_open = ui.state().modal == id;
    const std::vector<FluidSpan> body_spans = ui.fluid_spans();
    ui.fluid_centred(M::kDialog640x320.x, M::kDialog640x320.x + M::kDialog640x320.w);
    if (!ui.modal_begin(id, ui.at(M::kDialog640x320), title)) {
        ui.fluid(body_spans);
        return was_open ? Confirm::No : Confirm::None;
    }
    Confirm out = Confirm::None;
    const Rect br = ui.at(M::kBody);
    const int lh = br.h() / 3;
    std::size_t start = 0;
    for (int line = 0; line < 3 && start <= body.size(); ++line) {
        std::size_t nl = body.find('\n', start);
        if (nl == std::string::npos) nl = body.size();
        ui.text(Rect{br.x0, br.y0 + lh * line, br.x1, br.y0 + lh * (line + 1)}, body.substr(start, nl - start), v2::kBody, v2::kTextBody, Align::Centre);
        start = nl + 1;
    }
    Opts no;
    no.hint = "Esc";
    if (ui.button(id + "/no", ui.at(M::kCancel), no_label, ButtonKind::Normal, no)) out = Confirm::No;
    Opts yes;
    yes.danger = danger;
    yes.hint = "Enter";
    if (ui.button(id + "/yes", ui.at(M::kConfirm), yes_label, danger ? ButtonKind::Normal : ButtonKind::Primary, yes)) out = Confirm::Yes;
    ui.modal_end();
    ui.fluid(body_spans);
    if (out != Confirm::None) ui.close_modal();
    return out;
}

}
