#include "omc/app/front_end.hpp"

#include <algorithm>

#include "omc/app/shell_emblem.hpp"
#include "omc/core/client_identity.hpp"
#include "omc/core/version.hpp"

#include "front_end_internal.hpp"
#include "pages.hpp"

namespace omc::app::front_page {

void draw_shell_root(const Board& b, const std::vector<Ctl>& ctls) {
    band_nav(b);
    const int navh = b.s(theme::kNavBarH);

    const int ex0 = b.s(theme::kMainEmblemLeft), ey0 = b.s(theme::kMainEmblemTop);
    const int esz = b.s(theme::kEmblemLarge);
    image_well(b, ex0, ey0, ex0 + esz, ey0 + esz, shell_emblem(false));
    const int wx = ex0 + esz + b.s(theme::kEmblemGapLarge);
    const int wh = draw::text_h_em(type_px(b, theme::kTypeWordmark)) * 2 + b.s(2);
    wordmark(b, wx, ey0 + (esz - wh) / 2, theme::kTypeWordmark, theme::kTypeWordmarkAccent);
    draw::fill_a(b.out, b.w, b.h, wx, ey0 + (esz + wh) / 2 + b.s(12), wx + b.s(theme::kEmblemLarge),
                 ey0 + (esz + wh) / 2 + b.s(12) + b.s(theme::kTabRuleH), theme::kAccentPure.r,
                 theme::kAccentPure.g, theme::kAccentPure.b, 255);

    {
        const std::string ver = "v" + std::to_string(omc::kVersionMajor) + "." +
                                std::to_string(omc::kVersionMinor) + "." +
                                std::to_string(omc::kVersionPatch);
        std::string stage = omc::kVersionStage;
        for (char& ch : stage)
            if (ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
        const std::string data_line = std::string(omc::identity::kSlug) + " " + omc::kVersion;
        const int padx = b.s(theme::kVersionPadX), pady = b.s(theme::kVersionPadY);
        const int wv = std::max(run_w(b, ver, theme::kTypeVersionBig),
                                run_w(b, data_line, theme::kTypeVersionFine)) +
                       padx * 2;
        const int hv = draw::text_h_em(type_px(b, theme::kTypeVersionBig)) +
                       draw::text_h_em(type_px(b, theme::kTypeVersionStage)) +
                       draw::text_h_em(type_px(b, theme::kTypeVersionFine)) + pady * 2 + b.s(8);
        const int x1 = b.rx(theme::kVersionRight), y1 = b.by(theme::kVersionBottom);
        const int x0 = x1 - wv, y0 = y1 - hv;
        draw::fill_a(b.out, b.w, b.h, x0, y0, x1, y1, theme::kBandGround.r, theme::kBandGround.g,
                     theme::kBandGround.b, theme::kAlphaVersion);
        draw::box_a(b.out, b.w, b.h, x0, y0, x1, y1, theme::kBorderVersion.r,
                    theme::kBorderVersion.g, theme::kBorderVersion.b, 255);
        draw::fill_a(b.out, b.w, b.h, x1 - b.s(theme::kVersionRimW), y0, x1, y1, theme::kAccent.r,
                     theme::kAccent.g, theme::kAccent.b, 255);
        int ty = y0 + pady;
        text_at(b, x1 - padx - run_w(b, ver, theme::kTypeVersionBig), ty, ver,
                theme::kTypeVersionBig, theme::kTextHi);
        ty += draw::text_h_em(type_px(b, theme::kTypeVersionBig)) + b.s(2);
        text_at(b, x1 - padx - run_w(b, stage, theme::kTypeVersionStage), ty, stage,
                theme::kTypeVersionStage, theme::kAccent);
        ty += draw::text_h_em(type_px(b, theme::kTypeVersionStage)) + b.s(6);
        text_at(b, x1 - padx - run_w(b, data_line, theme::kTypeVersionFine), ty, data_line,
                theme::kTypeVersionFine, theme::kTextFaint);
    }

    for (const Ctl& c : ctls) {
        if (c.y1 <= 0 || c.x1 <= c.x0) continue;
        const bool in_nav = (c.y0 + c.y1) / 2 < navh;
        if (in_nav) {
            const int dh = b.s(theme::kNavDividerH);
            const int dy = (navh - dh) / 2;
            draw::fill_a(b.out, b.w, b.h, c.x0, dy, c.x0 + 1, dy + dh, theme::kBorderCtl.r,
                         theme::kBorderCtl.g, theme::kBorderCtl.b, 255);
            if (c.live && (c.look.hover > 0.0f || c.look.focused)) {
                const int uw = int(float(c.x1 - c.x0) * (c.look.focused ? 1.0f : c.look.hover));
                draw::fill_a(b.out, b.w, b.h, c.x0 + (c.x1 - c.x0 - uw) / 2, navh - 1 - b.s(theme::kTabRuleH),
                             c.x0 + (c.x1 - c.x0 + uw) / 2, navh - 1, theme::kAccent.r, theme::kAccent.g,
                             theme::kAccent.b, 255);
            }
            text_box(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTypeNavItem,
                     c.live ? (c.look.hover > 0.5f || c.look.focused ? theme::kTextHi : theme::kTextBody)
                            : theme::kTextMuted2);
        } else {
            button_menu(b, c.x0, c.y0, c.x1, c.y1, c.label, false, c.live, c.look);
        }
    }
    band_footer(b);
}

void draw_play_hub(const Board& b, const std::vector<Ctl>& ctls) {
    band_flow_strip(b, "PLAY");
    const int ty = b.s(theme::kHomeEmblemTop);
    text_box(b, 0, ty, int(b.w), ty + draw::text_h_em(type_px(b, theme::kTypeLoadTitle)), "CHOOSE HOW TO PLAY",
             theme::kTypeLoadTitle, theme::kTextHi);
    struct Face { const char* key; const char* sub; const char* go; };
    static const Face kFaces[] = {
        {"FindMatchButton", "One-on-one against the computer on any map. Pick the races, the tier, the speed.", "-> LOBBY"},
        {"CustomButton", "Every melee map the install ships, plus any folder of your own, with a preview.", "-> CUSTOM GAMES"},
        {"ReplayButton", "Every match this client recorded, played back at its recorded seed.", "-> REPLAYS"},
    };
    for (const Ctl& c : ctls) {
        if (c.x1 <= c.x0 || c.y1 <= c.y0) continue;
        const Face* f = nullptr;
        for (const Face& k : kFaces)
            if (c.key == k.key) f = &k;
        if (f) card(b, c.x0, c.y0, c.x1, c.y1, c.label, f->sub, f->go, c.look);
        else button_secondary(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTypeSecondaryLg, c.look);
    }
    band_footer(b);
}

void draw_profile(const Board& b, const std::vector<Ctl>& ctls, const ProfileInfo& info) {
    band_flow_strip(b, "PROFILE");
    const int ex0 = b.s(theme::kHomeLeft), ey0 = b.s(theme::kHomeEmblemTop);
    const int esz = b.s(theme::kEmblemSmall);
    image_well(b, ex0, ey0, ex0 + esz, ey0 + esz, shell_emblem(false));
    const int lx = ex0 + esz + b.s(theme::kEmblemGapSmall);
    text_at(b, lx, ey0, info.name, theme::kTypeWordmarkSm, theme::kTextHi);
    text_at(b, lx, ey0 + draw::text_h_em(type_px(b, theme::kTypeWordmarkSm)) + b.s(6),
            std::to_string(info.matches) + " matches played, " + std::to_string(info.wins) + " won",
            theme::kTypeBody, theme::kTextMuted);
    const int cx0 = ex0, cy0 = b.s(theme::kHomeCardTop), cx1 = ex0 + b.s(theme::kHomeCardW);
    const int cy1 = cy0 + b.s(theme::kHomeCardPadY) * 2 + b.s(theme::kRowH) * 3;
    panel(b, cx0, cy0, cx1, cy1, theme::kSurfaceSel, theme::kAlphaCard, theme::kBorderSlot);
    int ry = cy0 + b.s(theme::kHomeCardPadY);
    const int rh = b.s(theme::kRowH), px = b.s(theme::kHomeCardPadX);
    const int lost = info.matches - info.wins - info.draws;
    const int pct = info.matches > 0 ? (info.wins * 100 + info.matches / 2) / info.matches : 0;
    struct Row { std::string k, v; };
    const Row rows[] = {{"MATCHES", std::to_string(info.matches)},
                        {"WON / LOST", std::to_string(info.wins) + " / " + std::to_string(lost)},
                        {"WIN RATE", std::to_string(pct) + " %"}};
    for (const Row& r : rows) {
        text_left(b, cx0 + px, ry, ry + rh, r.k, theme::kTypeCat, theme::kTextMuted2, cx0 + (cx1 - cx0) / 2);
        text_left(b, cx0 + (cx1 - cx0) / 2, ry, ry + rh, r.v, theme::kTypeBody, theme::kTextCell, cx1 - px);
        draw::fill_a(b.out, b.w, b.h, cx0 + px, ry + rh - 1, cx1 - px, ry + rh, theme::kBorderRow.r, theme::kBorderRow.g,
                     theme::kBorderRow.b, 255);
        ry += rh;
    }
    for (const Ctl& c : ctls) {
        if (c.x1 <= c.x0 || c.y1 <= c.y0) continue;
        if (c.action == kActProfileName) {
            panel(b, c.x0, c.y0, c.x1, c.y1, theme::kSurfaceCtl, 255, info.editing ? theme::kAccent : theme::kBorder);
            apply_look(b, c.x0, c.y0, c.x1, c.y1, c.look);
            const int pad = b.s(theme::kPulldownPadX);
            const int pen = draw::text_w_em(info.name, type_px(b, theme::kTypeSmall), theme::kTypeSmall.track);
            text_left(b, c.x0 + pad, c.y0, c.y1, info.name, theme::kTypeSmall, theme::kTextHi, c.x1 - pad);
            if (info.editing && info.caret > 0.5f)
                draw::fill_a(b.out, b.w, b.h, c.x0 + pad + pen + 1, c.y0 + b.s(8), c.x0 + pad + pen + 2, c.y1 - b.s(8),
                             theme::kAccent.r, theme::kAccent.g, theme::kAccent.b, 255);
            const int ch = draw::text_h_em(type_px(b, theme::kTypeCaption));
            text_at(b, c.x0, c.y0 - ch - b.s(3), info.editing ? "NAME  (type letters, Backspace, Space to finish)" : "NAME  (click to edit)",
                    theme::kTypeCaption, theme::kTextFaint, c.x1);
        } else if (c.action == kActProfileRace) {
            pulldown(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTextBody, c.look, "PREFERRED RACE");
        } else if (c.action == kActBack) {
            button_secondary(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTypeSecondaryLg, c.look);
        } else {
            button_menu(b, c.x0, c.y0, c.x1, c.y1, c.label, false, c.live, c.look);
        }
    }
    band_footer(b);
}

void draw_quit_dialog(const Board& b, const std::vector<Ctl>& ctls) {
    const int dw = b.s(theme::kDialogW);
    const int dh = b.s(theme::kDialogPadTop) + draw::text_h_em(type_px(b, theme::kTypeDialogTitle)) +
                   b.s(theme::kDialogTitleGap) + draw::text_h_em(type_px(b, theme::kTypeBody)) + b.s(theme::kDialogTitleGap) +
                   b.s(theme::kMenuBtnH) + b.s(theme::kDialogPadBottom);
    const int x0 = (int(b.w) - dw) / 2, y0 = (int(b.h) - dh) / 2;
    dialog_frame(b, x0, y0, x0 + dw, y0 + dh, "LEAVE THE CLIENT?", "Unsaved lobby choices are kept in the config.");
    for (const Ctl& c : ctls) {
        if (c.action == kActQuitYes) button_primary(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTypePrimaryMd, c.look);
        else if (c.action == kActQuitNo) button_secondary(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTypeSecondary, c.look);
    }
}

void draw_home(const Board& b, const std::vector<Ctl>& ctls) {
    band_flow_strip(b, "HOME");
    const int ex0 = b.s(theme::kHomeLeft), ey0 = b.s(theme::kHomeEmblemTop);
    const int esz = b.s(theme::kEmblemSmall);
    image_well(b, ex0, ey0, ex0 + esz, ey0 + esz, shell_emblem(false));
    const int wx = ex0 + esz + b.s(theme::kEmblemGapSmall);
    const int wh = draw::text_h_em(type_px(b, theme::kTypeWordmarkSm)) * 2 + b.s(2);
    wordmark(b, wx, ey0 + (esz - wh) / 2, theme::kTypeWordmarkSm, theme::kTypeWordmarkSmAccent);
    compose_controls(b, ctls);
    band_footer(b);
}

void draw_custom(const Board& b, const std::vector<Ctl>& ctls, const CustomInfo& info) {
    band_flow_strip(b, "CUSTOM GAMES - MAP SELECTION");
    const int pad = b.s(theme::kScreenPad);
    const int tabs_y = b.s(theme::kTabsTop);
    const int tab_h = b.s(theme::kTabPadY) * 2 + draw::text_h_em(type_px(b, theme::kTypeTab));
    draw::fill_a(b.out, b.w, b.h, pad, tabs_y + tab_h, int(b.w) - pad, tabs_y + tab_h + 1,
                 theme::kBorderFaint.r, theme::kBorderFaint.g, theme::kBorderFaint.b, 255);
    {
        const int tw = b.s(theme::kTabPadX) * 2 + run_w(b, "MELEE", theme::kTypeTab);
        text_box(b, pad, tabs_y, pad + tw, tabs_y + tab_h, "MELEE", theme::kTypeTab,
                 theme::kTextHi);
        draw::fill_a(b.out, b.w, b.h, pad, tabs_y + tab_h - b.s(theme::kTabRuleH), pad + tw,
                     tabs_y + tab_h, theme::kAccent.r, theme::kAccent.g, theme::kAccent.b, 255);
        text_left(b, pad + tw + b.s(theme::kTabPadX), tabs_y, tabs_y + tab_h, info.count_line, theme::kTypeMicro,
                  theme::kTextFaint, int(b.w) - pad);
    }
    const int top = b.s(theme::kCustomListTop);
    const int bot = b.by(theme::kCustomBottomGap);
    const int detail_x0 = b.rx(theme::kScreenPad) - b.s(theme::kCustomDetailW);
    panel(b, pad, top, pad + b.s(theme::kCustomListW), bot, theme::kSurface, theme::kAlphaPanelDim,
          theme::kBorderFaint);
    panel(b, detail_x0, top, b.rx(theme::kScreenPad), bot, theme::kSurface, theme::kAlphaPanel,
          theme::kBorder);
    const int pv = b.s(theme::kCustomPreview), dp = b.s(theme::kCustomDetailPad);
    if (info.preview) image_well(b, detail_x0 + dp, top + dp, detail_x0 + dp + pv, top + dp + pv, *info.preview);
    else image_well(b, detail_x0 + dp, top + dp, detail_x0 + dp + pv, top + dp + pv);
    if (!info.preview)
        text_box(b, detail_x0 + dp, top + dp, detail_x0 + dp + pv, top + dp + pv,
                 info.preview_pending ? "reading the minimap..." : "no minimap in this archive", theme::kTypeCaption,
                 theme::kTextFaint);
    int iy = top + dp + pv + dp;
    text_at(b, detail_x0 + dp, iy, info.selected, theme::kTypeDetailTitle, theme::kTextHi, b.rx(theme::kScreenPad) - dp);
    iy += draw::text_h_em(type_px(b, theme::kTypeDetailTitle)) + b.s(8);
    text_at(b, detail_x0 + dp, iy, info.size_line, theme::kTypeSmall, theme::kTextMuted, b.rx(theme::kScreenPad) - dp);
    if (!info.error.empty()) {
        iy += draw::text_h_em(type_px(b, theme::kTypeSmall)) + b.s(8);
        text_at(b, detail_x0 + dp, iy, info.error, theme::kTypeMicro, theme::kErr, b.rx(theme::kScreenPad) - dp);
    }
    for (const Ctl& c : ctls) {
        if (c.x1 <= c.x0 || c.y1 <= c.y0) continue;
        if (c.key == "CreateButton") button_primary(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTypePrimaryMd, c.look);
        else if (c.key == "BackButton") button_secondary(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTypeSecondaryMd, c.look);
        else if (c.action == kActMapsFolder) button_secondary(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTypeSecondaryMd, c.look);
        else if (c.action >= kMapRow0) list_row(b, c.x0, c.y0, c.x1, c.y1, c.label, c.selected, c.look);
        else pulldown(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTextBody, c.look);
    }
    band_footer(b);
}

void draw_options(const Board& b, const std::vector<Ctl>& ctls, const OptionsInfo& info) {
    band_flow_strip(b, "OPTIONS");
    const int dw = b.s(theme::kOptionsW), dh = b.s(theme::kOptionsH);
    const int x0 = (int(b.w) - dw) / 2, y0 = b.s(theme::kOptionsTop);
    const int x1 = x0 + dw, y1 = y0 + dh;
    panel(b, x0, y0, x1, y1, theme::kSurface, 255, theme::kBorderStrong);
    const int rail = x0 + b.s(theme::kOptionsRailW);
    draw::fill_a(b.out, b.w, b.h, rail, y0 + 1, rail + 1, y1 - 1, theme::kSurfaceHi.r,
                 theme::kSurfaceHi.g, theme::kSurfaceHi.b, 255);
    for (const Ctl& c : ctls) {
        if (c.action < kActOptRail0 || c.action >= kActOptRow0) continue;
        const int i = c.action == kActOptEngine ? kRailEngine : c.action - kActOptRail0;
        const bool on = i == info.selected_rail;
        if (on || c.look.hover > 0.0f || c.look.focused) {
            const std::uint8_t a = on ? theme::kAlphaCatActive : std::uint8_t(float(theme::kAlphaCatActive) * 0.6f * std::max(c.look.hover, c.look.focused ? 1.0f : 0.0f));
            draw::fill_a(b.out, b.w, b.h, c.x0, c.y0, c.x1, c.y1, theme::kSurfaceSel.r, theme::kSurfaceSel.g,
                         theme::kSurfaceSel.b, a);
        }
        if (on)
            draw::fill_a(b.out, b.w, b.h, c.x0, c.y0, c.x0 + b.s(theme::kCatRuleW), c.y1, theme::kAccent.r,
                         theme::kAccent.g, theme::kAccent.b, 255);
        if (c.look.focused) apply_look(b, c.x0, c.y0, c.x1, c.y1, Look{0.0f, false, true, c.look.pulse});
        text_left(b, c.x0 + b.s(theme::kCatPadX), c.y0, c.y1, c.label, theme::kTypeCat,
                  on || c.look.hover > 0.5f ? theme::kTextHi : theme::kTextMuted, c.x1);
    }
    band_footer(b);
    if (info.engine_page) {
        const int px = b.s(theme::kOptionsPadX), py = b.s(theme::kOptionsPadY);
        text_at(b, rail + px, y0 + py, "ENGINE", theme::kTypeSectionHead, theme::kAccent, x1 - px);
        text_at(b, rail + px, y0 + py + draw::text_h_em(type_px(b, theme::kTypeSectionHead)) + b.s(4),
                "Every row here is honoured by this client and saved as you change it. Left / Right nudge the focused row.",
                theme::kTypeMicro, theme::kTextMuted, x1 - px);
        const std::vector<EngineRow>& rows = engine_rows();
        for (const Ctl& c : ctls) {
            if (c.action < kActOptRow0 || c.action - kActOptRow0 >= int(rows.size())) continue;
            const std::size_t i = std::size_t(c.action - kActOptRow0);
            const EngineRow& r = rows[i];
            const std::string v = i < info.row_values.size() ? info.row_values[i] : std::string();
            const float f = i < info.row_fracs.size() ? info.row_fracs[i] : 0.0f;
            if (r.kind == EngineRow::Kind::Slider) {
                slider(b, c.x0, c.y0, c.x1, c.y1, r.label, f, v, c.look);
            } else {
                if (c.look.focused || c.look.hover > 0.0f)
                    draw::fill_a(b.out, b.w, b.h, c.x0, c.y0, c.x1, c.y1, theme::kSurfaceSel.r, theme::kSurfaceSel.g,
                                 theme::kSurfaceSel.b, std::uint8_t(60 + int(60.0f * c.look.hover)));
                text_left(b, c.x0 + b.s(theme::kPulldownPadX), c.y0, c.y1, r.label, theme::kTypeBody, theme::kTextBody,
                          c.x0 + (c.x1 - c.x0) / 2);
                const int wx0 = c.x0 + (c.x1 - c.x0) / 2, wy0 = c.y0 + (c.y1 - c.y0 - b.s(theme::kPulldownH)) / 2;
                if (r.kind == EngineRow::Kind::Pulldown) {
                    pulldown(b, wx0, wy0, c.x1 - b.s(theme::kPulldownPadX), wy0 + b.s(theme::kPulldownH), v, theme::kTextCell,
                             Look{c.look.hover, c.look.pressed, false, 0.0f});
                } else {
                    const int cb = b.s(18), cy = (c.y0 + c.y1) / 2 - cb / 2;
                    panel(b, wx0, cy, wx0 + cb, cy + cb, theme::kSurfaceDim, 255,
                          mix_rgb(theme::kBorderCtl, theme::kAccentHot, c.look.hover));
                    if (f > 0.5f)
                        draw::fill_a(b.out, b.w, b.h, wx0 + cb / 4, cy + cb / 4, wx0 + cb - cb / 4, cy + cb - cb / 4,
                                     theme::kAccent.r, theme::kAccent.g, theme::kAccent.b, 255);
                    text_left(b, wx0 + cb + b.s(theme::kPulldownPadX), c.y0, c.y1, v, theme::kTypeSmall, theme::kTextCell, c.x1);
                }
                if (c.look.focused) apply_look(b, c.x0, c.y0, c.x1, c.y1, Look{0.0f, false, true, c.look.pulse});
            }
        }
        for (const Ctl& c : ctls)
            if (c.action == 0) button_menu(b, c.x0, c.y0, c.x1, c.y1, c.label, false, c.live, c.look);
        return;
    }
    for (const Ctl& c : ctls)
        if (c.action == 0) button_menu(b, c.x0, c.y0, c.x1, c.y1, c.label, false, c.live, c.look);
    const std::string note = "the OptionsDialog + its " + std::string(kRailNames[info.selected_rail < 0 ? 0 : info.selected_rail]) +
                             " panel (of " + std::to_string(std::max(0, info.documents - 1)) +
                             " panel documents, one shown at a time) - the ENGINE row holds the settings this client applies";
    text_at(b, b.s(theme::kScreenPad), b.by(theme::kFooterH + theme::kPagePad), note,
            theme::kTypeCaption, theme::kTextMuted, int(b.w) - b.s(theme::kScreenPad));
}

void draw_pause(const Board& b, const std::vector<Ctl>& ctls) {
    draw::fill_a(b.out, b.w, b.h, 0, 0, int(b.w), int(b.h), 0, 0, 0, theme::kAlphaScrim);
    const int dw = b.s(theme::kDialogW);
    const int btn_h = b.s(theme::kMenuBtnH), gap = b.s(theme::kMenuBtnGap);
    const int title_h = draw::text_h_em(type_px(b, theme::kTypeDialogTitle));
    const int n = int(ctls.size());
    const int dh = b.s(theme::kDialogPadTop) + title_h + b.s(theme::kDialogTitleGap) +
                   (n > 0 ? n * btn_h + (n - 1) * gap : 0) + b.s(theme::kDialogPadBottom);
    const int x0 = (int(b.w) - dw) / 2, y0 = (int(b.h) - dh) / 2;
    panel_grad(b, x0, y0, x0 + dw, y0 + dh, theme::kSurfaceRaised, theme::kSurface, 255,
               theme::kBorderStrong);
    text_box(b, x0, y0 + b.s(theme::kDialogPadTop), x0 + dw,
             y0 + b.s(theme::kDialogPadTop) + title_h, "GAME MENU", theme::kTypeDialogTitle,
             theme::kTextHi);
    compose_controls(b, ctls);
    mark_version(b);
}

void draw_loading(const Board& b, const LoadInfo& info) {
    band_flow_strip(b, "LOADING");
    const int ty = b.s(theme::kLoadTitleTop);
    text_box(b, 0, ty, int(b.w), ty + draw::text_h_em(type_px(b, theme::kTypeLoadTitle)),
             info.map_name, theme::kTypeLoadTitle, theme::kTextHi);
    text_box(b, 0, ty + draw::text_h_em(type_px(b, theme::kTypeLoadTitle)) + b.s(6), int(b.w),
             ty + draw::text_h_em(type_px(b, theme::kTypeLoadTitle)) + b.s(6) +
                 draw::text_h_em(type_px(b, theme::kTypeScreenTitle)),
             "1V1 - MELEE", theme::kTypeScreenTitle, theme::kTextMuted);

    const int plate = b.s(theme::kLoadPlate), gap = b.s(theme::kLoadPlateGap);
    const int vsw = run_w(b, "VS", theme::kTypeVs);
    const int side = plate + gap + b.s(theme::kLoadPlayerBarW);
    const int total = side * 2 + vsw + b.s(theme::kLoadVsGap) * 2;
    int x = (int(b.w) - total) / 2;
    const int vy = b.s(theme::kLoadVsTop);
    auto side_block = [&](int px0, const std::string& race, theme::Rgb col, bool mirror) {
        const int pl_x = mirror ? px0 + b.s(theme::kLoadPlayerBarW) + gap : px0;
        panel(b, pl_x, vy, pl_x + plate, vy + plate, theme::kSurfaceCtl, 255, col);
        const int tx = mirror ? px0 : px0 + plate + gap;
        text_at(b, tx, vy + b.s(8), race, theme::kTypeSlotName, theme::kTextBody);
        const int bary = vy + b.s(8) + draw::text_h_em(type_px(b, theme::kTypeSlotName)) + b.s(8);
        panel(b, tx, bary, tx + b.s(theme::kLoadPlayerBarW), bary + b.s(theme::kLoadPlayerBarH),
              theme::kMenuBtnBottom, 255, theme::kBorderInset);
    };
    side_block(x, info.p0_race, info.have_colors ? info.p0_color : theme::kBorderSel, false);
    x += side + b.s(theme::kLoadVsGap);
    text_at(b, x, vy + (plate - draw::text_h_em(type_px(b, theme::kTypeVs))) / 2, "VS",
            theme::kTypeVs, theme::kBorderCtl);
    x += vsw + b.s(theme::kLoadVsGap);
    side_block(x, info.p1_race, info.have_colors ? info.p1_color : theme::kBorderSel, true);

    const int bw = b.s(theme::kLoadBarW), bh = b.s(theme::kLoadBarH);
    const int bx0 = (int(b.w) - bw) / 2, by0 = b.by(theme::kLoadBarBottom);
    panel(b, bx0, by0, bx0 + bw, by0 + bh, theme::kSurfaceDim, 255, theme::kBorder);
    if (info.total > 0) {
        const int fill = int(std::int64_t(bw) * info.done / info.total);
        if (fill > 0)
            panel(b, bx0, by0, bx0 + fill, by0 + bh, theme::kBorderSel, 255, theme::kBorderSel);
        if (fill < bw) {
            const int sw = std::max(4, bw / 12);
            const int sx = bx0 + fill + int(float(bw - fill - sw) * info.pulse);
            draw::fill_a(b.out, b.w, b.h, std::max(bx0 + fill, sx), by0 + 1, std::min(bx0 + bw, sx + sw), by0 + bh - 1,
                         theme::kAccentHot.r, theme::kAccentHot.g, theme::kAccentHot.b, 70);
        }
        text_at(b, bx0, by0 + bh + b.s(6),
                info.stage + "  -  " + std::to_string(info.done) + " / " +
                    std::to_string(info.total),
                theme::kTypeCaption, theme::kTextFaint, bx0 + bw);
    } else {
        text_at(b, bx0, by0 + bh + b.s(6), "Preparing the load plan", theme::kTypeCaption, theme::kTextFaint, bx0 + bw);
    }
    if (!info.difficulty.empty()) {
        const std::string line = "A.I. " + info.difficulty + "   -   speed " + info.speed + "   -   Esc cancels";
        text_box(b, 0, by0 - b.s(theme::kRowH), int(b.w), by0 - b.s(theme::kRowH) + draw::text_h_em(type_px(b, theme::kTypeSmall)),
                 line, theme::kTypeSmall, theme::kTextMuted);
    }
    text_box(b, 0, b.by(theme::kLoadTipBottom), int(b.w),
             b.by(theme::kLoadTipBottom) + draw::text_h_em(type_px(b, theme::kTypeBody)),
             "TIP: Hold Alt to see the life bars of every unit on screen.", theme::kTypeBody,
             theme::kTextMuted);
    band_footer(b);
}

void draw_lobby(const Board& b, const std::vector<Ctl>& ctls, const LobbyInfo& info, int act_start,
                int act_back, int act_folder, int map_row0) {
    band_nav(b);
    const int pad = b.s(theme::kScreenPad);
    text_at(b, pad, b.s(14), "GAME LOBBY", theme::kTypePanelTitle, theme::kTextHi);
    text_at(b, pad + run_w(b, "GAME LOBBY", theme::kTypePanelTitle) + b.s(theme::kPagePad), b.s(22),
            "1V1 MELEE  -  Tab / arrows move, Space picks, Esc leaves", theme::kTypeMicro, theme::kTextFaint);

    const int slots_y = b.s(theme::kLobbySlotsTop);
    const int slot_h = b.s(theme::kPulldownH) + b.s(theme::kSlotPadY) * 2;
    const int slots_w = b.s(theme::kLobbySlotsW);
    for (int i = 0; i < 2; ++i) {
        const int ry = slots_y + i * (slot_h + b.s(theme::kSlotRowGap));
        panel(b, pad, ry, pad + slots_w, ry + slot_h, theme::kSurfaceRow, theme::kAlphaPanelDim,
              i == 0 ? theme::kBorderSlot : theme::kBorderFaint);
        pulldown(b, pad + b.s(theme::kSlotPadX), ry + b.s(theme::kSlotPadY),
                 pad + b.s(theme::kSlotPadX) + b.s(theme::kColPlayer),
                 ry + b.s(theme::kSlotPadY) + b.s(theme::kPulldownH),
                 i == 0 ? info.host_name + "  (Host)" : "A.I. SLOT", theme::kTextBody, Look{},
                 i == 0 ? "PLAYER" : "");
    }
    const int band_y = b.s(theme::kLobbyOptionsTop);
    panel(b, pad, band_y, pad + slots_w, b.by(theme::kFooterH) - b.s(theme::kPagePad),
          theme::kSurface, theme::kAlphaPanelDim, theme::kBorderFaint);
    text_at(b, pad + b.s(theme::kMapRowPadX), band_y - draw::text_h_em(type_px(b, theme::kTypeCaption)) - b.s(3),
            "MAP  -  wheel / Page Up / Page Down scroll the library", theme::kTypeCaption, theme::kTextFaint,
            pad + slots_w);

    const int mi_x1 = b.rx(theme::kScreenPad), mi_x0 = mi_x1 - b.s(theme::kMapInfoW);
    const int mi_h = b.s(theme::kMinimapBox) + b.s(theme::kMapInfoPad) * 2;
    panel(b, mi_x0, slots_y, mi_x1, slots_y + mi_h, theme::kSurface, theme::kAlphaPanel,
          theme::kBorder);
    const int mm = b.s(theme::kMinimapBox), mp = b.s(theme::kMapInfoPad);
    if (info.preview) image_well(b, mi_x0 + mp, slots_y + mp, mi_x0 + mp + mm, slots_y + mp + mm, *info.preview);
    else {
        image_well(b, mi_x0 + mp, slots_y + mp, mi_x0 + mp + mm, slots_y + mp + mm);
        text_box(b, mi_x0 + mp, slots_y + mp, mi_x0 + mp + mm, slots_y + mp + mm,
                 info.preview_pending ? "reading..." : "no minimap", theme::kTypeCaption, theme::kTextFaint);
    }
    const int inf_x = mi_x0 + mp + mm + mp;
    text_at(b, inf_x, slots_y + mp, info.selected, theme::kTypeDetailTitle, theme::kTextBody,
            mi_x1 - mp);
    text_at(b, inf_x, slots_y + mp + b.s(30), info.count_line, theme::kTypeMicro,
            theme::kTextMuted, mi_x1 - mp);
    if (!info.error.empty())
        text_at(b, inf_x, slots_y + mp + b.s(52), info.error, theme::kTypeMicro, theme::kErr,
                mi_x1 - mp);

    for (const Ctl& c : ctls) {
        if (c.x1 <= c.x0 || c.y1 <= c.y0) continue;
        if (c.action == act_start) {
            button_primary(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTypePrimaryLg, c.look);
        } else if (c.action == act_back) {
            button_secondary(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTypeSecondaryLg, c.look);
        } else if (c.action == act_folder) {
            button_secondary(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTypeSecondary, c.look);
        } else if (c.action >= map_row0) {
            list_row(b, c.x0, c.y0, c.x1, c.y1, c.label, c.selected, c.look);
        } else if (c.action == kActP0Race || c.action == kActP1Race) {
            pulldown(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTextBody, c.look, c.action == kActP0Race ? "RACE" : "");
        } else if (c.action == kActAiDiff) {
            pulldown(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTextBody, c.look, "");
        } else if (c.action == kActSpeed) {
            pulldown(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTextBody, c.look, "");
        } else {
            pulldown(b, c.x0, c.y0, c.x1, c.y1, c.label, theme::kTextBody, c.look);
        }
    }
    for (const Ctl& c : ctls) {
        if (c.action != kActAiDiff && c.action != kActSpeed) continue;
        const int ch = draw::text_h_em(type_px(b, theme::kTypeCaption));
        text_at(b, c.x0, slots_y - ch - b.s(3), c.action == kActAiDiff ? "A.I. DIFFICULTY" : "GAME SPEED",
                theme::kTypeCaption, theme::kTextFaint, c.x1);
    }
    mark_version(b);
}

}
