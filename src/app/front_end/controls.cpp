#include "omc/app/front_end.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>

#include "front_end_internal.hpp"
#include "page_kit.hpp"

namespace omc::app {

using namespace front_page;

namespace {

int label_w(std::uint32_t view_h, const std::string& s, theme::Type t) {
    return draw::text_w_em(s, std::max(1, theme::scaled(t.px, view_h)), t.track);
}

constexpr const char* kMainMenuLayoutPath =
    "mods/core.sc2mod/base.sc2data/UI/Layout/Glue/ScreenNavigationSC2.SC2Layout";

const std::map<std::string, std::string>& nav_labels(casc::Storage& store, std::uint32_t w,
                                                     std::uint32_t h) {
    static std::map<std::pair<std::uint32_t, std::uint32_t>, std::map<std::string, std::string>>
        cache;
    const std::pair<std::uint32_t, std::uint32_t> key{w, h};
    std::map<std::pair<std::uint32_t, std::uint32_t>,
             std::map<std::string, std::string>>::iterator it = cache.find(key);
    if (it != cache.end()) return it->second;
    if (cache.size() >= 32) cache.clear();
    std::map<std::string, std::string> found;
    const ui::Rect canvas{0.0f, 0.0f, float(w), float(h)};
    if (std::optional<GlueScreen> g =
            GlueScreen::harvest(store, {"Glue/ScreenNavigationSC2.SC2Layout"}, canvas))
        for (const ui::SolvedFrame& f : g->controls())
            if (!f.text.empty()) found.emplace(f.name, f.text);
    return cache.emplace(key, std::move(found)).first->second;
}

}

int FrontEnd::lobby_rows_per_page(std::uint32_t view_h) const {
    const int pitch = theme::scaled(theme::kPulldownH, view_h) +
                      theme::scaled(theme::kSlotRowGap, view_h);
    const int top = theme::scaled(theme::kLobbyOptionsTop, view_h) +
                    theme::scaled(theme::kMapRowPadY, view_h);
    const int bottom = int(view_h) - theme::scaled(theme::kFooterH, view_h) -
                       theme::scaled(theme::kPagePad, view_h) - pitch * 2;
    return std::max(1, (bottom - top) / std::max(1, pitch));
}

void FrontEnd::clamp_map_scroll(std::uint32_t view_h) {
    const int page = lobby_rows_per_page(view_h);
    const int max_scroll = std::max(0, int(setup_.maps.size()) - page);
    setup_.map_scroll = std::max(0, std::min(setup_.map_scroll, max_scroll));
}

const MainMenu* FrontEnd::real_menu(std::uint32_t view_w, std::uint32_t view_h) {
    if (real_menu_disabled_ || !view_w || !view_h) return nullptr;
    if (real_menu_forced_) return real_menu_ ? &*real_menu_ : nullptr;
    if (real_menu_tried_ && real_menu_w_ == view_w && real_menu_h_ == view_h)
        return real_menu_ ? &*real_menu_ : nullptr;
    real_menu_tried_ = true;
    real_menu_w_ = view_w;
    real_menu_h_ = view_h;
    real_menu_.reset();

    std::string dir = menu_data_dir_;
    if (dir.empty())
        if (const char* env = std::getenv("OMC_DATA_DIR")) dir = env;
    if (dir.empty()) return nullptr;

    const float shell_ref = float(app::theme::kDesignRefH);
    const float ref_scale = float(view_h) / shell_ref;
    const ui::Rect canvas{0, 0, shell_ref * float(view_w) / float(view_h), shell_ref};
    std::optional<MainMenu> m = MainMenu::from_store(store_, kMainMenuLayoutPath, canvas);
    if (!m) return nullptr;
    m->scale(ref_scale);

    const float canvas_area = float(view_w) * float(view_h);
    bool usable = false;
    for (const ui::SolvedFrame& sf : m->buttons()) {
        if (MainMenu::classify(sf.name) == MenuAction::None) continue;
        if (sf.rect.w <= 1.0f || sf.rect.h <= 1.0f) continue;
        if (sf.rect.w * sf.rect.h < 0.9f * canvas_area) { usable = true; break; }
    }
    if (!usable) return nullptr;
    real_menu_ = std::move(m);
    return &*real_menu_;
}

std::vector<FrontEnd::Button> FrontEnd::menu_buttons(std::uint32_t view_w, std::uint32_t view_h) {
    std::vector<Button> out;
    if (const MainMenu* m = real_menu(view_w, view_h)) {
        const std::map<std::string, std::string>& resolved =
            nav_labels(store_, view_w, view_h);
        out.reserve(m->buttons().size());
        for (std::size_t i = 0; i < m->buttons().size(); ++i) {
            const ui::Rect& r = m->hit_rect(i);
            const std::string& name = m->buttons()[i].name;
            std::string text = m->buttons()[i].text;
            if (text.empty()) {
                const std::map<std::string, std::string>::const_iterator it = resolved.find(name);
                if (it != resolved.end()) text = it->second;
            }
            out.push_back({int(r.x), int(r.y), int(r.x + r.w), int(r.y + r.h),
                           text.empty() ? name : text, name, 0});
        }
    }

    struct OwnEntry { const char* label; const char* trigger; };
    static const OwnEntry kOwn[] = {
        {"VERSUS A.I.", "PlayButton"},
        {"CUSTOM GAME", "CustomButton"},
        {"REPLAYS", "ReplayButton"},
        {"PROFILE", "ProfileButton"},
        {"OPTIONS", "menu/Options"},
        {"CREDITS", "Credits entry"},
        {"QUIT", "Quit game"},
    };
    const int bw = theme::scaled(theme::kMenuBtnW, view_h);
    const int bh = theme::scaled(theme::kMenuBtnH, view_h);
    const int gap = theme::scaled(theme::kMenuBtnGap, view_h);
    const int x0 = theme::scaled(theme::kMainEmblemLeft, view_h);
    int y = theme::scaled(theme::kMainContentTop, view_h);
    for (const Button& b : out)
        if (b.y1 + gap > y && b.x1 > x0 && b.x0 < x0 + bw) y = b.y1 + gap;
    for (const OwnEntry& e : kOwn) {
        out.push_back({x0, y, x0 + bw, y + bh, e.label, e.trigger, e.trigger == std::string("Quit game") ? kActQuit : 0});
        y += bh + gap;
    }
    return out;
}

std::vector<FrontEnd::Button> FrontEnd::quit_dialog_buttons(std::uint32_t view_w, std::uint32_t view_h) const {
    std::vector<Button> out;
    auto S = [view_h](int a) { return theme::scaled(a, view_h); };
    const int dw = S(theme::kDialogW);
    const int th = S(20), bh_body = S(13);
    const int dh = S(theme::kDialogPadTop) + th + S(theme::kDialogTitleGap) + bh_body + S(theme::kDialogTitleGap) +
                   S(theme::kMenuBtnH) + S(theme::kDialogPadBottom);
    const int x0 = (int(view_w) - dw) / 2, y0 = (int(view_h) - dh) / 2;
    const int by = y0 + dh - S(theme::kDialogPadBottom) - S(theme::kMenuBtnH);
    const int col = S(theme::kMenuBtnW), gap = S(theme::kActionGap);
    const int half = (col - gap) / 2, cx0 = x0 + S(theme::kDialogPadX);
    out.push_back({cx0, by, cx0 + half, by + S(theme::kMenuBtnH), "LEAVE", "Confirm quit", kActQuitYes});
    out.push_back({cx0 + half + gap, by, cx0 + col, by + S(theme::kMenuBtnH), "STAY", "Cancel quit", kActQuitNo});
    return out;
}

std::vector<FrontEnd::Button> FrontEnd::play_hub_buttons(std::uint32_t view_w, std::uint32_t view_h) const {
    std::vector<Button> out;
    auto S = [view_h](int a) { return theme::scaled(a, view_h); };
    const int tw = S(theme::kTileW), th = S(theme::kTileH), gap = S(theme::kTileGap);
    const int total = tw * 3 + gap * 2;
    int x = (int(view_w) - total) / 2;
    const int y = S(theme::kHomeCardTop);
    struct Tile { const char* label; const char* key; };
    static const Tile kTiles[] = {{"VERSUS A.I.", "FindMatchButton"}, {"CUSTOM GAME", "CustomButton"}, {"REPLAYS", "ReplayButton"}};
    for (const Tile& t : kTiles) {
        out.push_back({x, y, x + tw, y + th, t.label, t.key, 0});
        x += tw + gap;
    }
    const int bw = S(theme::kPrimaryW), bh = S(theme::kPrimaryH);
    const int bx = (int(view_w) - bw) / 2, by = y + th + S(theme::kHomeCardGap) * 2;
    out.push_back({bx, by, bx + bw, by + bh, "BACK", "BackButton", 0});
    return out;
}

int FrontEnd::custom_rows_per_page(std::uint32_t view_h) const {
    const int pitch = theme::scaled(theme::kPulldownH, view_h) + theme::scaled(theme::kMapRowGap, view_h);
    const int top = theme::scaled(theme::kCustomListTop, view_h) + theme::scaled(theme::kMapRowPadY, view_h);
    const int bottom = int(view_h) - theme::scaled(theme::kCustomBottomGap, view_h) - pitch * 2;
    return std::max(1, (bottom - top) / std::max(1, pitch));
}

void FrontEnd::clamp_custom_scroll(std::uint32_t view_h) {
    const int max_scroll = std::max(0, int(setup_.maps.size()) - custom_rows_per_page(view_h));
    setup_.custom_scroll = std::max(0, std::min(setup_.custom_scroll, max_scroll));
}

std::vector<FrontEnd::Button> FrontEnd::custom_buttons(std::uint32_t view_w, std::uint32_t view_h) const {
    std::vector<Button> out;
    auto S = [view_h](int a) { return theme::scaled(a, view_h); };
    const int pad = S(theme::kScreenPad);
    const int lx0 = pad + S(theme::kMapRowPadX), lx1 = pad + S(theme::kCustomListW) - S(theme::kMapRowPadX);
    const int listy = S(theme::kCustomListTop) + S(theme::kMapRowPadY);
    const int pd_h = S(theme::kPulldownH), pitch = pd_h + S(theme::kMapRowGap);
    const int page = custom_rows_per_page(view_h);
    for (int i = 0; i < page && setup_.custom_scroll + i < int(setup_.maps.size()); ++i) {
        const int y = listy + i * pitch;
        out.push_back({lx0, y, lx1, y + pd_h, setup_.maps[std::size_t(setup_.custom_scroll + i)].name, "", kMapRow0 + setup_.custom_scroll + i});
    }
    if (int(setup_.maps.size()) > page) {
        const int sy = listy + page * pitch;
        const int half = (lx1 - lx0 - S(theme::kSlotGapX)) / 2;
        out.push_back({lx0, sy, lx0 + half, sy + pd_h, "Prev", "", kActScrollUp});
        out.push_back({lx1 - half, sy, lx1, sy + pd_h, "Next", "", kActScrollDown});
    }
    const int dx1 = int(view_w) - pad, dx0 = dx1 - S(theme::kCustomDetailW), dp = S(theme::kCustomDetailPad);
    const int bot = int(view_h) - S(theme::kCustomBottomGap);
    const int ah = S(theme::kActionH);
    const int cw = label_w(view_h, "CREATE GAME", theme::kTypePrimaryMd) + S(theme::kActionPadX) * 2;
    out.push_back({dx1 - dp - cw, bot - dp - ah, dx1 - dp, bot - dp, "CREATE GAME", "CreateButton", 0});
    if (maps_folder_cb_) {
        const int fw = label_w(view_h, "MAPS FOLDER...", theme::kTypeSecondaryMd) + S(theme::kActionPadX) * 2;
        out.push_back({dx1 - dp - cw - S(theme::kActionGap) - fw, bot - dp - ah, dx1 - dp - cw - S(theme::kActionGap), bot - dp,
                       "MAPS FOLDER...", "", kActMapsFolder});
    }
    const int bw = S(theme::kPrimaryW);
    out.push_back({dx0 + dp, bot - dp - ah, dx0 + dp + bw, bot - dp, "BACK", "BackButton", 0});
    return out;
}

std::vector<FrontEnd::Button> FrontEnd::profile_buttons(std::uint32_t view_w, std::uint32_t view_h) const {
    std::vector<Button> out;
    auto S = [view_h](int a) { return theme::scaled(a, view_h); };
    const int x0 = S(theme::kHomeLeft) + S(theme::kHomeCardW) + S(theme::kHomeCardGap);
    const int y0 = S(theme::kHomeCardTop) + S(theme::kHomeCardPadY) + S(12);
    const int w = S(theme::kColPlayer) + S(theme::kColRace);
    out.push_back({x0, y0, x0 + w, y0 + S(theme::kPulldownH), settings_.profile_name(), "Profile name", kActProfileName});
    const int y1 = y0 + S(theme::kPulldownH) + S(theme::kRowH);
    out.push_back({x0, y1, x0 + w, y1 + S(theme::kPulldownH), lobby_race_name(settings_.profile_race()), "Profile race", kActProfileRace});
    const int bw = S(theme::kPrimaryW), bh = S(theme::kPrimaryH);
    const int bx1 = int(view_w) - S(theme::kScreenPad), by = int(view_h) - S(theme::kFooterH) - S(theme::kPagePad) - bh;
    out.push_back({bx1 - bw, by, bx1, by + bh, "BACK", "BackButton", kActBack});
    return out;
}

std::vector<FrontEnd::Button> FrontEnd::options_shell_buttons(std::uint32_t view_w, std::uint32_t view_h,
                                                              const std::vector<Button>& authored) const {
    auto free_slot = [&authored](int x0, int y0, int x1, int y1) {
        const float cx = float(x0 + x1) * 0.5f, cy = float(y0 + y1) * 0.5f;
        for (const Button& a : authored) {
            if (a.x1 <= a.x0 || a.y1 <= a.y0) continue;
            const float ax = float(a.x0 + a.x1) * 0.5f, ay = float(a.y0 + a.y1) * 0.5f;
            if (ax >= float(x0) && ax < float(x1) && ay >= float(y0) && ay < float(y1)) return false;
            if (a.hit(cx, cy)) return false;
        }
        return true;
    };
    std::vector<Button> out;
    auto S = [view_h](int a) { return theme::scaled(a, view_h); };
    const int dw = S(theme::kOptionsW);
    const int x0 = (int(view_w) - dw) / 2, y0 = S(theme::kOptionsTop);
    const int y1 = y0 + S(theme::kOptionsH);
    const int rail = x0 + S(theme::kOptionsRailW);
    const int cat_h = S(theme::kCatPadY) * 2 + S(12);
    int cy = y0 + S(theme::kOptionsRailPadY);
    for (int i = 0; i < kRailCount; ++i) {
        const std::string key = i == kRailHotkeys ? std::string("HotkeysButton") : std::string("rail/") + kRailNames[i];
        if (i == kRailEngine) {
            int ey = cy;
            while (ey + cat_h <= y1 && !free_slot(x0 + 1, ey, rail, ey + cat_h)) ey += cat_h;
            if (ey + cat_h > y1) ey = y1 - cat_h;
            out.push_back({x0 + 1, ey, rail, ey + cat_h, kRailNames[i], key, kActOptEngine});
        } else if (free_slot(x0 + 1, cy, rail, cy + cat_h)) {
            out.push_back({x0 + 1, cy, rail, cy + cat_h, kRailNames[i], key, kActOptRail0 + i});
        }
        cy += cat_h;
    }
    if (options_engine_page_) {
        const int px = S(theme::kOptionsPadX), py = S(theme::kOptionsPadY);
        const int rx0 = rail + px, rx1 = x0 + dw - px;
        int ry = y0 + py + S(17) + S(4) + S(11) + S(theme::kPagePad);
        const int rh = S(theme::kRowH);
        const std::vector<EngineRow>& rows = engine_rows();
        for (std::size_t i = 0; i < rows.size(); ++i) {
            while (ry + rh <= y1 && !free_slot(rx0, ry, rx1, ry + rh)) ry += rh + S(theme::kMapRowGap);
            if (ry + rh > y1) break;
            out.push_back({rx0, ry, rx1, ry + rh, rows[i].label, rows[i].key, kActOptRow0 + int(i)});
            ry += rh + S(theme::kMapRowGap);
        }
    }
    return out;
}

std::vector<FrontEnd::Button> FrontEnd::screen_buttons(std::uint32_t view_w, std::uint32_t view_h) {
    const ScreenId id = router_.top();
    if (id == ScreenId::GlueRoot) return quit_confirm_ ? quit_dialog_buttons(view_w, view_h) : menu_buttons(view_w, view_h);
    if (id == ScreenId::Lobby) return lobby_buttons(view_w, view_h);
    if (id == ScreenId::ReplayBrowse) return replay_buttons(view_w, view_h);
    if (id == ScreenId::VersusAI) return play_hub_buttons(view_w, view_h);
    if (id == ScreenId::Custom) return custom_buttons(view_w, view_h);
    if (id == ScreenId::Profile) return profile_buttons(view_w, view_h);
    std::vector<Button> out;
    if (const GlueScreen* s = glue_screen(id, view_w, view_h))
        for (std::size_t i = 0; i < s->controls().size(); ++i) {
            const ui::Rect& r = s->hit_rect(i);
            const ui::SolvedFrame& f = s->controls()[i];
            out.push_back({int(r.x), int(r.y), int(r.x + r.w), int(r.y + r.h), f.text.empty() ? f.name : f.text, f.name, 0});
        }
    if (id == ScreenId::Options) {
        const std::vector<Button> shell = options_shell_buttons(view_w, view_h, out);
        out.insert(out.end(), shell.begin(), shell.end());
    }
    if (id == ScreenId::Home) {
        auto S = [view_h](int a) { return theme::scaled(a, view_h); };
        const int x0 = S(theme::kHomeLeft), y0 = S(theme::kHomeCardTop);
        out.push_back({x0, y0, x0 + S(theme::kHomeCardW), y0 + S(theme::kHomeCardPadY) * 2 + S(theme::kHomeThumb), "PLAY", "PlayButton", 0});
    }
    return out;
}

const GlueScreen* FrontEnd::glue_screen(ScreenId id, std::uint32_t view_w, std::uint32_t view_h) {
    if (id >= ScreenId::Count || !view_w || !view_h) return nullptr;
    GlueCacheEntry& e = glue_cache_[std::size_t(id)];
    if (e.tried && e.w == view_w && e.h == view_h) return e.screen ? &*e.screen : nullptr;
    e.tried = true;
    e.w = view_w;
    e.h = view_h;
    e.screen.reset();
    const std::vector<const char*>& docs = screen_layouts(id);
    if (docs.empty()) return nullptr;
    std::vector<std::string> paths(docs.begin(), docs.end());
    GlueScreen::HarvestOptions opts;
    if (id == ScreenId::Options) {
        opts.screen_docs = 1;
        const std::vector<const char*>& panels = options_panels();
        if (!options_engine_page_ && options_panel_ >= 0 && std::size_t(options_panel_) < panels.size())
            opts.shown.push_back(panels[std::size_t(options_panel_)]);
    }
    static const bool hotkeys_dialog_old = std::getenv("OMC_HOTKEYS_DIALOG_OLD") != nullptr;
    if (id == ScreenId::Hotkeys && !hotkeys_dialog_old) opts.hidden.push_back("HotkeyCreateProfileDialog");
    const float shell_ref = float(app::theme::kDesignRefH);
    e.screen = GlueScreen::harvest(store_, paths, ui::Rect{0, 0, shell_ref * float(view_w) / float(view_h), shell_ref}, opts);
    if (e.screen) e.screen->scale(float(view_h) / shell_ref);
    return e.screen ? &*e.screen : nullptr;
}

void FrontEnd::click_glue_screen(ScreenId id, float mx, float my, std::uint32_t view_w,
                                 std::uint32_t view_h) {
    const GlueScreen* s = glue_screen(id, view_w, view_h);
    if (!s) return;
    const ui::SolvedFrame* f = s->hit(mx, my);
    if (!f) return;
    if (id == ScreenId::Options && f->name.size() > 6 && f->name.compare(f->name.size() - 6, 6, "Button") == 0) {
        const std::string panel = f->name.substr(0, f->name.size() - 6) + "OptionsPanel";
        const std::vector<const char*>& panels = options_panels();
        for (std::size_t i = 0; i < panels.size(); ++i)
            if (panel == panels[i]) {
                select_options_panel(int(i));
                return;
            }
    }
    if (id == ScreenId::Options && f->name.size() > 8 && f->name.compare(f->name.size() - 8, 8, "CheckBox") == 0) {
        toggle_option(f->name);
        return;
    }
    router_.follow(trigger_for_control(id, f->name));
}

std::vector<FrontEnd::Button> FrontEnd::lobby_buttons(std::uint32_t view_w,
                                                      std::uint32_t view_h) const {
    std::vector<Button> out;
    const int W = int(view_w), H = int(view_h);
    auto S = [view_h](int authored) { return theme::scaled(authored, view_h); };

    const int pad = S(theme::kScreenPad);
    const int slots_w = S(theme::kLobbySlotsW);
    const int pd_h = S(theme::kPulldownH);
    const int pitch = pd_h + S(theme::kSlotRowGap);

    const int slot_h = pd_h + S(theme::kSlotPadY) * 2;
    const int race_x0 = pad + S(theme::kSlotPadX) + S(theme::kColPlayer) + S(theme::kSlotGapX);
    const int race_x1 = race_x0 + S(theme::kColRace);
    for (int i = 0; i < 2; ++i) {
        const int ry = S(theme::kLobbySlotsTop) + i * (slot_h + S(theme::kSlotRowGap)) +
                       S(theme::kSlotPadY);
        out.push_back({race_x0, ry, race_x1, ry + pd_h,
                       lobby_race_name(i == 0 ? lobby_.p0_pick : lobby_.p1_pick), "",
                       i == 0 ? kActP0Race : kActP1Race});
        if (i == 1) {
            const int diff_x0 = race_x1 + S(theme::kSlotGapX) + S(theme::kColColor) + S(theme::kSlotGapX) +
                                S(theme::kColTeam) + S(theme::kSlotGapX) + S(theme::kColHandicap) + S(theme::kSlotGapX);
            const int diff_x1 = diff_x0 + S(theme::kColAiDiff);
            out.push_back({diff_x0, ry, diff_x1, ry + pd_h, ShellSettings::difficulty_name(settings_.ai_difficulty()),
                           "", kActAiDiff});
            const int sp_x0 = diff_x1 + S(theme::kSlotGapX);
            out.push_back({sp_x0, ry, sp_x0 + S(theme::kColAiBuild), ry + pd_h,
                           ShellSettings::speed_name(settings_.game_speed()), "", kActSpeed});
        }
    }

    const int lx0 = pad + S(theme::kMapRowPadX);
    const int lx1 = pad + slots_w - S(theme::kMapRowPadX);
    const int listy = S(theme::kLobbyOptionsTop) + S(theme::kMapRowPadY);
    const int page = lobby_rows_per_page(view_h);
    const int first = setup_.map_scroll;
    for (int i = 0; i < page && first + i < int(setup_.maps.size()); ++i) {
        const int y = listy + i * pitch;
        out.push_back({lx0, y, lx1, y + pd_h, setup_.maps[first + i].name, "", kMapRow0 + first + i});
    }
    if (int(setup_.maps.size()) > page) {
        const int sy = listy + page * pitch;
        const int half = (lx1 - lx0 - S(theme::kSlotGapX)) / 2;
        out.push_back({lx0, sy, lx0 + half, sy + pd_h, "Prev", "", kActScrollUp});
        out.push_back({lx1 - half, sy, lx1, sy + pd_h, "Next", "", kActScrollDown});
    }
    if (maps_folder_cb_) {
        const int mi_x1 = W - pad, mi_x0 = mi_x1 - S(theme::kMapInfoW);
        const int mp = S(theme::kMapInfoPad);
        const int by = S(theme::kLobbySlotsTop) + mp + S(theme::kMinimapBox) - S(theme::kActionH);
        out.push_back({mi_x0 + mp + S(theme::kMinimapBox) + mp, by, mi_x1 - mp, by + S(theme::kActionH),
                       "Maps Folder...", "", kActMapsFolder});
    }
    const int bw = S(theme::kPrimaryW), bh = S(theme::kPrimaryH);
    const int by = H - S(theme::kLobbyActionsBottom) - bh;
    const int sx1 = W - pad;
    out.push_back({sx1 - bw, by, sx1, by + bh, "START GAME", "", kActStart});
    out.push_back({sx1 - bw - S(theme::kActionGap) - bw, by, sx1 - bw - S(theme::kActionGap),
                   by + bh, "LEAVE LOBBY", "", kActBack});
    return out;
}

std::vector<FrontEnd::Button> FrontEnd::replay_buttons(std::uint32_t view_w, std::uint32_t view_h) const {
    std::vector<Button> out;
    const int W = int(view_w), H = int(view_h);
    auto S = [view_h](int authored) { return theme::scaled(authored, view_h); };
    const int pad = S(theme::kScreenPad);
    const int row_h = S(theme::kPulldownH) + S(theme::kMapRowPadY) * 2;
    const int listy = S(theme::kFlowStripH) + S(theme::kPagePad) * 2;
    const int lx0 = pad, lx1 = W - pad;
    const int bh = S(theme::kPrimaryH);
    const int by = H - S(theme::kFooterH) - S(theme::kPagePad) - bh;
    const int rows = std::max(0, (by - S(theme::kPagePad) - listy) / (row_h + S(theme::kMapRowGap)));
    for (int i = 0; i < rows && i < int(recordings_.replays.size()); ++i) {
        const int y = listy + i * (row_h + S(theme::kMapRowGap));
        out.push_back({lx0, y, lx1, y + row_h, recordings_.replays[std::size_t(i)].name, "", kReplayRow0 + i});
    }
    const int bw = S(theme::kPrimaryW);
    if (recordings_.sel_replay >= 0 && recordings_.sel_replay < int(recordings_.replays.size()))
        out.push_back({lx1 - bw, by, lx1, by + bh, "WATCH", "Watch replay", kActWatch});
    out.push_back({lx0, by, lx0 + bw, by + bh, "BACK", "BackButton", kActBack});
    return out;
}

std::vector<std::pair<std::string, ui::Rect>> FrontEnd::screen_controls(std::uint32_t view_w,
                                                                       std::uint32_t view_h) {
    std::vector<std::pair<std::string, ui::Rect>> out;
    {
        std::vector<shell::Control> cs;
        if (run_shell_screen(shell::Pass::Collect, view_w, view_h, nullptr, nullptr, 0.0f, &cs, nullptr)) {
            for (const shell::Control& c : cs)
                if (!c.region)
                    out.push_back({c.trigger.empty() || !c.enabled ? c.id : c.trigger,
                                   ui::Rect{float(c.rect.x0), float(c.rect.y0), float(c.rect.w()), float(c.rect.h())}});
            return out;
        }
    }
    for (const Button& b : screen_buttons(view_w, view_h))
        out.push_back({b.trigger.empty() ? b.label : b.trigger,
                       ui::Rect{float(b.x0), float(b.y0), float(b.x1 - b.x0), float(b.y1 - b.y0)}});
    return out;
}

bool FrontEnd::current_screen_is_authored(std::uint32_t view_w, std::uint32_t view_h) {
    const ScreenId id = router_.top();
    if (shell_v2_screen()) return false;
    if (id == ScreenId::GlueRoot) return real_menu(view_w, view_h) != nullptr;
    if (id == ScreenId::Lobby || id == ScreenId::VersusAI || id == ScreenId::Custom || id == ScreenId::Profile) return false;
    const GlueScreen* s = glue_screen(id, view_w, view_h);
    return s && !s->controls().empty();
}

void FrontEnd::draw_glue_screen(ScreenId id, std::uint32_t view_w, std::uint32_t view_h,
                                std::vector<std::uint8_t>& out) {
    Board b{out, view_w, view_h};
    host_.dress(b);
    band_flow_strip(b, screen_name(id));

    if ((id == ScreenId::GameResult || id == ScreenId::Score) &&
        host_.last_outcome != MatchResult::Outcome::Ongoing) {
        const bool won = host_.last_outcome == MatchResult::Outcome::Victory;
        const int ty = b.s(theme::kLoadTitleTop);
        text_box(b, 0, ty, int(view_w), ty + draw::text_h_em(type_px(b, theme::kTypeLoadTitle)),
                 MatchResult::banner_text(host_.last_outcome, &cat_.strings()), theme::kTypeLoadTitle,
                 won ? theme::kOk : theme::kErr);
        const int sy = ty + draw::text_h_em(type_px(b, theme::kTypeLoadTitle)) + b.s(8);
        text_box(b, 0, sy, int(view_w), sy + draw::text_h_em(type_px(b, theme::kTypeBody)),
                 id == ScreenId::GameResult ? "CONTINUE opens the score screen; CLOSE returns to the main menu (Esc)"
                                            : "SAVE REPLAY keeps the recording; CONTINUE returns to the main menu (Esc)",
                 theme::kTypeBody, theme::kTextMuted);
    }

    const GlueScreen* s = glue_screen(id, view_w, view_h);
    const std::vector<const char*>& docs = screen_layouts(id);
    const int pad = b.s(theme::kScreenPad);
    const int y = b.s(theme::kFlowStripH) + b.s(theme::kPagePad);
    if (!s || s->controls().empty()) {
        const std::string why =
            docs.empty()
                ? std::string("this screen has no authored layout document")
                : (!s ? std::string("this install did not supply ") + docs[0] + " and " +
                            std::to_string(docs.size() - 1) + " more"
                      : std::string("read ") + std::to_string(s->documents()) + " of " +
                            std::to_string(docs.size()) + " documents; the solver placed no "
                                                          "clickable control");
        text_at(b, pad, y, why, theme::kTypeBody, theme::kWarn, int(view_w) - pad);
        text_at(b, pad, y + b.s(theme::kRowH), "nothing is drawn here rather than a made-up panel",
                theme::kTypeMicro, theme::kTextMuted, int(view_w) - pad);
        text_at(b, pad, y + b.s(theme::kRowH) * 2, "Esc goes back", theme::kTypeMicro, theme::kTextMuted, int(view_w) - pad);
        band_footer(b);
        return;
    }
    const std::string src = std::to_string(s->controls().size()) + " authored controls from " +
                            std::to_string(s->documents()) + " of " + std::to_string(docs.size()) +
                            " documents";
    text_at(b, pad, y, src, theme::kTypeCaption, theme::kTextFaint, int(view_w) - pad);
    band_footer(b);
}

RetailGlue::Backdrop FrontEnd::glue_screen_backdrop(ScreenId id) {
    RetailGlue::Backdrop none;
    RetailGlue* rg = retail_.get();
    if (!rg) return none;
    const std::string tpl = screen_root_template(id);
    if (tpl.empty()) return none;
    auto it = backdrop_.screen_backdrops.find(tpl);
    if (it == backdrop_.screen_backdrops.end()) it = backdrop_.screen_backdrops.emplace(tpl, rg->backdrop(tpl)).first;
    return it->second;
}

}
