#include "omc/app/shell_screens.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <map>

#include "omc/app/front_end.hpp"
#include "omc/app/shell_emblem.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/ui_repaint.hpp"
#include "omc/core/client_identity.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/menu_layers.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;

constexpr std::uint8_t kOverMatchAlpha = 210;

ScreenFn screen_fn(ScreenId id) {
    static const bool load_game_old = std::getenv("OMC_LOADGAME_OLD") != nullptr;
    static const bool hotkeys_ui_old = std::getenv("OMC_HOTKEYS_UI_OLD") != nullptr || std::getenv("OMC_HOTKEYS_DIALOG_OLD") != nullptr;
    switch (id) {
        case ScreenId::LoadGame: return load_game_old ? nullptr : &screen_load_game;
        case ScreenId::GlueRoot: return &screen_home;
        case ScreenId::Lobby: return &screen_setup;
        case ScreenId::Loading: return &screen_loading;
        case ScreenId::GameResult: return &screen_result;
        case ScreenId::Score: return &screen_score;
        case ScreenId::Options: return &screen_settings;
        case ScreenId::DataSetup: return data_setup_old() ? nullptr : &screen_data_setup;
        case ScreenId::Profile: return &screen_profile;
        case ScreenId::Portraits: return &screen_portraits;
        case ScreenId::ReplayBrowse: return &screen_replays;
        case ScreenId::Credits: return &screen_about;
        case ScreenId::Widgets: return &screen_widgets;
        case ScreenId::Custom: return custom_pages_old() ? &screen_custom : &screen_custom_melee;
        case ScreenId::VersusAI: return versus_old() ? nullptr : &screen_versus_ai;
        case ScreenId::VersusTraining: return versus_old() ? nullptr : &screen_versus_training;
        case ScreenId::VersusTeams: return versus_old() ? nullptr : &screen_versus_teams;
        case ScreenId::VersusTournaments: return versus_old() ? nullptr : &screen_versus_tournaments;
        case ScreenId::Campaign: return &screen_campaign;
        case ScreenId::CampaignDifficulty: return campaign::mission_catalog_old() ? nullptr : &screen_campaign_difficulty;
        case ScreenId::Lan: return &screen_lan;
        case ScreenId::CustomLobbies: return &screen_custom_lobbies;
        case ScreenId::CustomArcade: return &screen_custom_arcade;
        case ScreenId::CustomCampaigns: return &screen_custom_campaigns;
        case ScreenId::MapInfo: return &screen_map_info;
        case ScreenId::Collection: return &screen_collection;
        case ScreenId::Coop: return &screen_coop;
        case ScreenId::CoopMissions: return &screen_coop_missions;
        case ScreenId::Help: return &screen_help;
        case ScreenId::Tutorial: return &screen_tutorial;
        case ScreenId::Hotkeys: return hotkeys_ui_old ? nullptr : &screen_hotkeys;
        case ScreenId::Friends: return &screen_friends;
        case ScreenId::Challenges: return &screen_challenges;
        case ScreenId::Archives: return &screen_archives;
        case ScreenId::Achievements: return &screen_achievements;
        case ScreenId::Ladders: return &screen_ladders;
        case ScreenId::MatchHistory: return &screen_match_history;
        default: return nullptr;
    }
}

bool vignette_old() {
    static const bool old = std::getenv("OMC_SHELL_VIGNETTE_OLD") != nullptr;
    return old;
}

bool nav_edges_old() {
    static const bool old = std::getenv("OMC_SHELL_NAV_EDGES_OLD") != nullptr;
    return old;
}

bool menu_chrome_old() {
    static const bool old = std::getenv("OMC_MENU_CHROME_OLD") != nullptr;
    return old;
}

unsigned menu_chrome_flags(bool with_back) {
    if (menu_chrome_old()) return unsigned(kChromeBack | kChromePlate);
    return unsigned(kChromeFrame | kChromePlate | kChromeEsc) | (with_back ? unsigned(kChromeBack) : 0u);
}

namespace {

struct SubnavItem {
    const char* key;
    const char* fallback;
    bool enabled;
    const char* trigger;
    bool enabled_old;
};

const SubnavItem kVersusSub[] = {{"@UI/ScreenMultiplayer/TrainingButton", "TRAINING", true, "sub/Training", false},
                                 {"@UI/ScreenMultiplayer/VersusAIButton", "A.I.", true, "sub/VersusAI", true},
                                 {"@UI/ScreenMultiplayer/TeamButton", "TEAMS", true, "sub/Teams", false},
                                 {"@UI/ScreenMultiplayer/SoloButton", "1V1", false, nullptr, false},
                                 {"@UI/ScreenMultiplayer/TournamentButton", "TOURNAMENTS", true, "sub/Tournaments", false},
                                 {"@UI/ScreenMultiplayer/TestingButton", "TESTING", false, nullptr, false}};

const SubnavItem kCustomSub[] = {{"@UI/ScreenCustomGames/LobbiesButton", "LOBBIES", true, "sub/Lobbies", false},
                                 {"@UI/ScreenCustomGames/MeleeButton", "MELEE", true, "sub/Melee", true},
                                 {"@UI/ScreenCustomGames/ArcadeButton", "ARCADE", true, "sub/Arcade", false},
                                 {"@UI/ScreenCustomGames/CustomCampaignButton", "CAMPAIGNS", true, "sub/Campaigns", false}};

const SubnavItem kCollectionSub[] = {{"@UI/ScreenCollection/FeaturedButton", "FEATURED", true, nullptr, false},
                                     {"@UI/ScreenCollection/SkinsButton", "SKINS", true, nullptr, false},
                                     {"@UI/ScreenCollection/VoicePacksButton", "ANNOUNCERS", true, nullptr, false},
                                     {"@UI/ScreenCollection/EmojisButton", "EMOTICONS", true, nullptr, false},
                                     {"@UI/ScreenCollection/ConsolesButton", "CONSOLES", true, nullptr, false},
                                     {"@UI/ScreenCollection/AugmentsButton", "AUGMENTS", true, nullptr, false}};

const SubnavItem kCoopSub[] = {{"@UI/ScreenCoopCampaign/MissionsButton", "MISSIONS", true, nullptr, false},
                               {"@UI/ScreenCoopCampaign/MutationButton", "MUTATION", true, nullptr, false},
                               {"@UI/ScreenCoopCampaign/CustomButton", "CUSTOM", true, nullptr, false}};

struct NavEntry {
    const char* frame;
    const char* trigger;
    const char* nav_trigger;
    const char* hint;
    ScreenId sel[5];
};

const NavEntry kNav[] = {
    {"HomeButton", "", "nav/HomeButton", "Home.", {ScreenId::GlueRoot, ScreenId::Home, ScreenId::Count, ScreenId::Count, ScreenId::Count}},
    {"CampaignButton", "CampaignSoonButton", "nav/CampaignButton", "The story campaigns come after version 1.0.", {ScreenId::Campaign, ScreenId::Campaign, ScreenId::Count, ScreenId::Count, ScreenId::Count}},
    {"CooperativeButton", "nav/CooperativeButton", "nav/CooperativeButton", "Co-op commanders, missions and mutators. Playing needs the online service.", {ScreenId::Coop, ScreenId::CoopMissions, ScreenId::Count, ScreenId::Count, ScreenId::Count}},
    {"MultiplayerButton", "PlayButton", "nav/MultiplayerButton", "Pick the map, the races, the A.I. tier and the speed.", {ScreenId::Lobby, ScreenId::VersusAI, ScreenId::VersusTraining, ScreenId::VersusTeams, ScreenId::VersusTournaments}},
    {"CustomButton", "CustomButton", "nav/CustomButton", "Any map, every start location, the match options.", {ScreenId::Custom, ScreenId::CustomLobbies, ScreenId::CustomArcade, ScreenId::CustomCampaigns, ScreenId::Count}},
    {"CollectionButton", "ProfileButton", "nav/CollectionButton", "Your portraits and collection.", {ScreenId::Collection, ScreenId::Profile, ScreenId::Portraits, ScreenId::Count, ScreenId::Count}},
    {"ReplayButton", "ReplayButton", "nav/ReplayButton", "Watch a recorded match or resume a saved one.", {ScreenId::ReplayBrowse, ScreenId::ReplayBrowse, ScreenId::Count, ScreenId::Count, ScreenId::Count}},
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
    OMC_PROF_SCOPE("ui.retail_top");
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
        if (std::string(e.frame) == "CooperativeButton" && std::getenv("OMC_COOP_UI_OLD")) trig = nullptr;
        Opts o;
        o.trigger = trig ? trig : "";
        o.hint = e.hint;
        o.enabled = trig != nullptr;
        if (!home_rows_old()) o.key = rg.text(nav->frames[std::size_t(i)].shortcut);
        Ui::BareLook bl;
        const std::string label = rg.text(std::string("@UI/ScreenNavigationSC2/") + e.frame);
        if (ui.bare_button(std::string("nav/") + e.frame, r, label.empty() ? e.frame : label, o, &bl)) {
            if (top == ScreenId::Options) ui.state().num["settings/glue_open"] = 0;
            go(ctx, trig);
        }
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        lk.disabled = !bl.enabled;
        bool on = false;
        for (ScreenId sid : e.sel) on = on || (sid != ScreenId::Count && top == sid);
        lk.toggled = on ? 1.0f : 0.0f;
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
    const RetailGlue::Scene* shown = nav;
    RetailGlue::Scene moving;
    if (!ui::loop_anim_old() && std::any_of(nav->props.begin(), nav->props.end(), [](const ui::PaintProps& p) { return !p.loops.empty(); })) {
        moving = *nav;
        const double exact = ctx.fe.glue_clock_ms();
        const double clock = render::menu_layers().on ? std::floor(exact / GlueBackdrop::kFrameStepMs) * GlueBackdrop::kFrameStepMs : exact;
        if (ui::animate_loops(moving.frames, moving.props, clock)) shown = &moving;
        const float k = nav->scale();
        for (std::size_t i = 0; i < nav->props.size() && i < nav->frames.size(); ++i) {
            if (nav->props[i].loops.empty()) continue;
            float reach = 0.0f;
            for (const ui::LoopTrack& tr : nav->props[i].loops)
                if (tr.kind == ui::LoopKind::X || tr.kind == ui::LoopKind::Y)
                    for (const ui::LoopKey& key : tr.keys) reach = std::max(reach, std::fabs(key.v) * 1.3f);
            const ui::Rect r = rg.px_rect(*nav, int(i));
            const int m = int(std::ceil(reach * k)) + 4;
            ui_repaint().note_anim(int(std::floor(r.x)) - m, int(std::floor(r.y)) - m, int(std::ceil(r.x + r.w)) + m, int(std::ceil(r.y + r.h)) + m);
        }
    }
    rg.paint(*shown, *out, ui.view_w(), ui.view_h(),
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

bool portrait_front_old() {
    static const bool old = std::getenv("OMC_PORTRAIT_FRONT_OLD") != nullptr;
    return old;
}

void paint_party_portrait(Ui& ui, ShellCtx& ctx, RetailGlue& rg, const RetailGlue::Scene& nav, int item, const Rect& pr, float hover, float pressed);

bool party_portrait(Ui& ui, ShellCtx& ctx, RetailGlue& rg, bool paint) {
    const RetailGlue::Scene* nav = rg.scene("ScreenNavigationSC2/ScreenNavigationSC2", ui.view_w(), ui.view_h());
    if (!nav) return false;
    const int item = rg.find(*nav, "Item0", "TileList");
    if (item < 0) return false;
    const float k = nav->scale();
    const Rect r = to_rect(rg.px_rect(*nav, item));
    const int inset_x = int(std::lround(17.0f * k)), inset_y = int(std::lround(16.0f * k)), side = int(std::lround(79.0f * k));
    const Rect pr{r.x0 + inset_x, r.y0 + inset_y, r.x0 + inset_x + side, r.y0 + inset_y + side};
    const std::string name = ctx.player_name();
    Opts o;
    o.trigger = "ProfileButton";
    o.hint = "Your name, race, portrait and record.";
    Ui::BareLook bl;
    if (ctx.router.edge_for("ProfileButton") != nullptr) {
        if (ui.bare_button("chrome/plate", pr, name, o, &bl)) ctx.router.follow("ProfileButton");
    } else {
        ui.publish_region("chrome/plate", pr, name);
    }
    ui.publish_region("chrome/plate_portrait", pr);
    const int cx = r.x0 - int(std::lround(23.0f * k)), cy = int(std::lround(36.0f * k)), half = int(std::lround(17.0f * k));
    ui.publish_region("chrome/add", Rect{cx - half, cy - half, cx + half, cy + half});
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out) return true;
    if (paint) paint_party_portrait(ui, ctx, rg, *nav, item, pr, bl.hover, bl.pressed);
    else {
        ui.state().num["chrome/portrait_front"] = 1;
        ui.state().num["chrome/portrait_hover"] = int(std::lround(bl.hover * 1000.0f));
        ui.state().num["chrome/portrait_pressed"] = int(std::lround(bl.pressed * 1000.0f));
    }
    const ui::PaintImage plus = rg.image("@UI/Glues_Icons_AddToParty");
    if (plus.ok()) {
        ui::PaintTarget t;
        t.rgba = out;
        t.w = ui.view_w();
        t.h = ui.view_h();
        ui::blit_frame(t, cx - half, cy - half, cx + half, cy + half, plus, ui::SliceKind::Stretch, false, k, 255, 255, 255, 1.0f, false);
    }
    return true;
}

void paint_party_portrait(Ui& ui, ShellCtx& ctx, RetailGlue& rg, const RetailGlue::Scene& nav, int item, const Rect& pr, float hover, float pressed) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out) return;
    const IconAtlas::Icon* face = ctx.player_portrait_framed();
    if (face && face->ok()) draw::blit_fit(*out, ui.view_w(), ui.view_h(), pr.x0, pr.y0, pr.x1, pr.y1, face->rgba.data(), face->w, face->h, draw::Fit::Cover, 1.0f);
    ui::FrameLook lk;
    lk.hover = hover;
    lk.pressed = pressed;
    rg.paint(nav, *out, ui.view_w(), ui.view_h(), [lk](const std::string&) { return lk; },
             [](const ui::SolvedFrame& f) {
                 return f.name == "UnlockableImage" || f.name == "AvatarDarken" || f.name == "LeaderIcon" || f.name == "TalkerIcon" || f.name == "ReadyIcon" ||
                        f.name == "OfflineIcon" || f.name == "InGameIcon" || f.name == "PendingIcon";
             }, item);
}

void portrait_on_top(Ui& ui, ShellCtx& ctx) {
    std::map<std::string, int>& num = ui.state().num;
    const auto it = num.find("chrome/portrait_front");
    if (it == num.end() || it->second == 0) return;
    it->second = 0;
    RetailGlue* rg = ctx.retail();
    if (!rg) return;
    const RetailGlue::Scene* nav = rg->scene("ScreenNavigationSC2/ScreenNavigationSC2", ui.view_w(), ui.view_h());
    if (!nav) return;
    const int item = rg->find(*nav, "Item0", "TileList");
    if (item < 0) return;
    const float k = nav->scale();
    const Rect r = to_rect(rg->px_rect(*nav, item));
    const int inset_x = int(std::lround(17.0f * k)), inset_y = int(std::lround(16.0f * k)), side = int(std::lround(79.0f * k));
    const Rect pr{r.x0 + inset_x, r.y0 + inset_y, r.x0 + inset_x + side, r.y0 + inset_y + side};
    paint_party_portrait(ui, ctx, *rg, *nav, item, pr, float(num["chrome/portrait_hover"]) / 1000.0f, float(num["chrome/portrait_pressed"]) / 1000.0f);
}

void menu_subnav(Ui& ui, ShellCtx& ctx, RetailGlue& rg) {
    const ScreenId top = ctx.router.top();
    const SubnavItem* items = nullptr;
    int count = 0, selected = 1;
    const char* state_key = nullptr;
    const bool old_versus = versus_old(), old_custom = custom_pages_old();
    if (top == ScreenId::VersusAI || top == ScreenId::Lobby || top == ScreenId::VersusTraining || top == ScreenId::VersusTeams ||
        top == ScreenId::VersusTournaments) {
        items = kVersusSub;
        count = int(sizeof kVersusSub / sizeof kVersusSub[0]);
        selected = old_versus ? 1 : (top == ScreenId::VersusTraining ? 0 : top == ScreenId::VersusTeams ? 2 : top == ScreenId::VersusTournaments ? 4 : 1);
    } else if (top == ScreenId::Custom || top == ScreenId::CustomLobbies || top == ScreenId::CustomArcade || top == ScreenId::CustomCampaigns) {
        items = kCustomSub;
        count = int(sizeof kCustomSub / sizeof kCustomSub[0]);
        selected = old_custom ? 1 : (top == ScreenId::CustomLobbies ? 0 : top == ScreenId::CustomArcade ? 2 : top == ScreenId::CustomCampaigns ? 3 : 1);
    } else if (top == ScreenId::Collection && !collection_pages_old()) {
        items = kCollectionSub;
        count = int(sizeof kCollectionSub / sizeof kCollectionSub[0]);
        state_key = "collection/tab";
        if (!ui.state().num.count(state_key)) ui.state().num[state_key] = 5;
        selected = std::max(0, std::min(count - 1, ui.state().num[state_key]));
    } else if ((top == ScreenId::Coop || top == ScreenId::CoopMissions) && !coop_pages_old()) {
        items = kCoopSub;
        count = int(sizeof kCoopSub / sizeof kCoopSub[0]);
        state_key = "coop/mode";
        if (!ui.state().num.count(state_key)) ui.state().num[state_key] = 1;
        selected = std::max(0, std::min(count - 1, ui.state().num[state_key]));
    }
    if (!items) return;
    const bool old_arm = items == kVersusSub ? old_versus : (items == kCustomSub ? old_custom : false);
    const float k = RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH;
    const float px = RetailGlue::tall(ui.view_w(), ui.view_h()) / 864.0f;
    const int y0 = int(std::lround(72.0f * k)), y1 = int(std::lround(124.0f * k));
    ui.publish_region("chrome/subnav", Rect{0, y0, int(ui.view_w()), y1});
    std::vector<std::uint8_t>* out = ui.canvas();
    if (out) {
        ui::PaintTarget t;
        t.rgba = out;
        t.w = ui.view_w();
        t.h = ui.view_h();
        const ui::PaintImage bg = rg.image("@UI/Glues_Battlenet_SubNav_Bg");
        if (bg.ok()) ui::blit_frame(t, 0, y0, int(ui.view_w()), y1, bg, ui::SliceKind::NineSlice, true, k, 255, 255, 255, 1.0f, false);
    }
    const float scale = k * 0.8f;
    const int cy = (y0 + y1) / 2 - int(std::lround(1.0f * k));
    const int hh = int(std::lround(14.0f * k));
    const int gap = int(std::lround(30.0f * px));
    int x = int(std::lround(82.0f * px));
    for (int i = 0; i < count; ++i) {
        std::string label = rg.text(items[i].key);
        if (label.empty() || label[0] == '@') label = items[i].fallback;
        std::string shown = label;
        if (rg.style("BattlenetTopNav").uppercase)
            for (char& c : shown) c = char(std::toupper(static_cast<unsigned char>(c)));
        // text_width answers in layout units; the old code used them as pixels, which spread the tabs far apart.
        static const bool width_old = std::getenv("OMC_SUBNAV_WIDTH_OLD") != nullptr;
        const int w = int(std::lround(rg.text_width(shown, "BattlenetTopNav", scale) * (width_old ? 1.0f : scale)));
        const Rect r{x - int(std::lround(6.0f * px)), y0, x + w + int(std::lround(6.0f * px)), y1};
        const bool enabled = old_arm ? items[i].enabled_old : items[i].enabled;
        Opts o;
        o.enabled = enabled;
        o.hint = enabled ? "This page." : "Needs the online service.";
        o.why_disabled = "Needs the online service.";
        if (!old_arm && items[i].trigger) o.trigger = items[i].trigger;
        Ui::BareLook bl;
        if (ui.bare_button(std::string("subnav/") + items[i].fallback, r, label, o, &bl)) {
            if (state_key) ui.state().num[state_key] = i;
            else if (!old_arm && items[i].trigger && i != selected) ctx.router.follow(items[i].trigger);
        }
        if (out) {
            ui::FrameLook lk;
            lk.hover = bl.hover;
            lk.pressed = bl.pressed;
            lk.disabled = !enabled;
            lk.toggled = i == selected ? 1.0f : 0.0f;
            rg.draw_label(*out, ui.view_w(), ui.view_h(), x, cy - hh, x + w + 4, cy + hh, label, "BattlenetTopNav", scale, lk, 1.0f);
            if (i == selected) ui.fill(Rect{x, y1 - std::max(1, int(std::lround(2.0f * k))), x + w, y1}, theme::Rgb{0, 160, 255});
            if (i + 1 < count) ui.fill(Rect{x + w + gap / 2, cy - hh / 2, x + w + gap / 2 + 1, cy + hh / 2}, theme::Rgb{40, 70, 100});
        }
        ui.focus_outline(r, bl.focused);
        x += w + gap;
    }
}

constexpr const char* kMenuPanelTpl = "MenuPanel/MenuPanelTemplate";
constexpr const char* kMenuModal = "menu_panel";
constexpr const char* kMenuQuit = "quit";

void set_attr(core::XmlNode& n, const std::string& key, const std::string& value) {
    for (auto& kv : n.attrs)
        if (kv.first == key) {
            kv.second = value;
            return;
        }
    n.attrs.emplace_back(key, value);
}

void anchor_top_to(ui::Frame& f, const std::string& relative) {
    for (core::XmlNode& p : f.props)
        if (p.name == "Anchor" && p.attr_or("side", "") == "Top") set_attr(p, "relative", relative);
}

bool menu_globe_old() {
    static const bool old = std::getenv("OMC_MENU_GLOBE_OLD") != nullptr;
    return old;
}

void menu_panel_edit(ui::Frame& root) {
    std::vector<ui::Frame>& ch = root.children;
    if (!menu_globe_old())
        for (ui::Frame& f : ch)
            if (f.name == "RegionPulldown") {
                bool has = false;
                for (core::XmlNode& p : f.props)
                    if (p.name == "Visible") {
                        set_attr(p, "val", "true");
                        has = true;
                    }
                if (!has) f.props.push_back(core::XmlNode{"Visible", {{"val", "true"}}, {}, {}});
            }
    const auto at = [&ch](const std::string& n) {
        for (std::size_t i = 0; i < ch.size(); ++i)
            if (ch[i].name == n) return int(i);
        return -1;
    };
    const int credits = at("CreditsButton");
    if (credits < 0 || at("QuitButton") < 0) return;
    ui::Frame lan = ch[std::size_t(credits)];
    lan.name = "LanButton";
    anchor_top_to(lan, "$parent/CreditsButton");
    for (core::XmlNode& p : lan.props)
        if (p.name == "Text") set_attr(p, "val", "LAN Game");
    ch.insert(ch.begin() + credits + 1, std::move(lan));
    ch.erase(std::remove_if(ch.begin(), ch.end(), [](const ui::Frame& f) { return f.name == "LogoutButton" || f.name == "LoginButton"; }), ch.end());
    const int quit = at("QuitButton");
    if (quit >= 0) anchor_top_to(ch[std::size_t(quit)], "$parent/LanButton");
}

const RetailGlue::Scene* menu_scene(Ui& ui, RetailGlue& rg) {
    return rg.scene(kMenuPanelTpl, ui.view_w(), ui.view_h(), "offline_lan", &menu_panel_edit);
}

struct MenuRow {
    const char* frame;
    const char* trigger;
    const char* hint;
};

const MenuRow kMenuRows[] = {
    {"OptionsButton", "menu/Options", "Settings: gameplay, video, audio and controls."},
    {"RegionPulldown", nullptr, "Switching the region needs the online service."},
    {"HelpButton", "menu/Help", "The help pages."},
    {"TutorialButton", "menu/Tutorial", "The tutorial entry page."},
    {"CreditsButton", "menu/Credits", "What this is, which build, licences."},
    {"LanButton", "menu/Lan", "Host or join a game on the local network."},
    {"QuitButton", "", "Leave the client (asks first)."},
    {"CloseButton", "", "Close the menu (Esc)."},
};

void chat_bar(Ui& ui, RetailGlue& rg, const RetailGlue::Scene& fg, bool publish = true) {
    std::vector<std::uint8_t>* out = ui.canvas();
    const int box = rg.find(fg, "ChatEditBoxFrame");
    if (box >= 0 && publish) ui.publish_region("chrome/chat", to_rect(rg.px_rect(fg, box)));
    const int social = rg.find(fg, "SocialButton");
    if (social >= 0 && publish) ui.publish_region("chrome/social", to_rect(rg.px_rect(fg, social)));
    const int clubs = rg.find(fg, "ClubListButton");
    if (clubs >= 0 && publish) ui.publish_region("chrome/clubs", to_rect(rg.px_rect(fg, clubs)));
    if (!out) return;
    const auto none = [](const std::string&) { return ui::FrameLook{}; };
    const auto skip = [](const ui::SolvedFrame& f) {
        return f.name == "ChatEditBox" || f.name == "ActiveChatLabel" || f.name == "EventCountBackground" || f.name == "EventCountLabel";
    };
    static const bool copy_old = std::getenv("OMC_CHAT_BAR_COPY_OLD") != nullptr;
    struct Cached {
        const RetailGlue::Scene* src = nullptr;
        std::uint32_t w = 0, h = 0;
        std::size_t frames = 0;
        float scale = 0.0f;
        std::string inactive;
        RetailGlue::Scene s;
    };
    static Cached cache;
    RetailGlue::Scene local;
    const std::string inactive = rg.text("@UI/ChatPanel/InactiveChat");
    const bool reuse = !copy_old && cache.src == &fg && cache.w == std::uint32_t(ui.view_w()) && cache.h == std::uint32_t(ui.view_h()) && cache.frames == fg.frames.size() &&
                       cache.scale == fg.scale() && cache.inactive == inactive;
    RetailGlue::Scene& s = copy_old ? local : cache.s;
    if (!reuse) {
        OMC_PROF_SCOPE("ui.chat_copy");
        s = fg;
        for (std::size_t j = 0; j < s.frames.size(); ++j) {
            ui::SolvedFrame& f = s.frames[j];
            if (f.name == "InactiveChatLabel") f.text = inactive;
            else if (f.name == "Label" && f.parent == "SocialButton") f.text = "0";
            else continue;
            s.props[j].has_text = !f.text.empty();
        }
        if (!copy_old) {
            cache.src = &fg;
            cache.w = std::uint32_t(ui.view_w());
            cache.h = std::uint32_t(ui.view_h());
            cache.frames = fg.frames.size();
            cache.scale = fg.scale();
            cache.inactive = inactive;
        }
    }
    OMC_PROF_SCOPE("ui.chat_paint");
    for (const char* n : {"ChatEntryBlur", "SocialButtonBlur", "ClubListButtonBlur", "ChatEditBoxFrame", "EmoticonButton", "SocialButton", "ClubListButton"}) {
        const int i = rg.find(s, n);
        if (i >= 0) rg.paint(s, *out, ui.view_w(), ui.view_h(), none, skip, i);
    }
}

void clock_label(Ui& ui, ShellCtx& ctx, RetailGlue& rg, const RetailGlue::Scene& fg) {
    std::vector<std::uint8_t>* out = ui.canvas();
    const int label = rg.find(fg, "Label", "GlueClock");
    if (!out || label < 0) return;
    const std::time_t now = ctx.fe.wall_time();
    char buf[16] = {0};
    if (const std::tm* lt = std::localtime(&now)) std::strftime(buf, sizeof buf, "%H:%M", lt);
    const Rect lr = to_rect(rg.px_rect(fg, label));
    rg.draw_label(*out, ui.view_w(), ui.view_h(), lr.x0, lr.y0, lr.x1, lr.y1, buf, "BattlenetGlueClock", fg.scale(), ui::FrameLook{}, 1.0f);
}

int retail_bottom(Ui& ui, ShellCtx& ctx, RetailGlue& rg, int right_edge, bool chat = false) {
    const RetailGlue::Scene* fg = rg.scene("ScreenForegroundSC2/ScreenForegroundSC2", ui.view_w(), ui.view_h());
    if (!fg) return right_edge;
    const int menu = rg.find(*fg, "MenuButton");
    const int clock = rg.find(*fg, "GlueClock");
    if (menu < 0 || clock < 0) return right_edge;
    const Rect mr = to_rect(rg.hit_rect(*fg, menu));
    const bool panel = glue_menu_panel(ui, ctx);
    Opts o;
    o.trigger = panel ? "menu/Panel" : "menu/Options";
    o.hint = panel ? "Menu: options, credits, LAN game, exit (Esc on Home)." : "Settings: gameplay, video, audio and controls.";
    if (panel) o.key = rg.text("@UI/ScreenForegroundToggleMenuAlternate_Hotkey");
    Ui::BareLook bl;
    if (ui.bare_button("chrome/menu", mr, "Menu", o, &bl)) {
        if (panel) open_menu_panel(ui);
        else go(ctx, "menu/Options");
    }
    ui.focus_outline(mr, bl.focused);
    std::vector<std::uint8_t>* out = ui.canvas();
    if (chat) {
        OMC_PROF_SCOPE("ui.chat_bar");
        chat_bar(ui, rg, *fg);
        ui.chat_bar_drawn = true;
    }
    if (out) {
        OMC_PROF_SCOPE("ui.bottom_frames");
        ui::FrameLook mlk;
        mlk.hover = bl.hover;
        mlk.pressed = bl.pressed;
        auto look = [mlk](const std::string& owner) { return owner == "MenuButton" ? mlk : ui::FrameLook{}; };
        for (const char* n : {"MenuButtonBlur", "GlueClockBlur", "MenuButton", "GlueClock"}) {
            const int i = rg.find(*fg, n);
            if (i >= 0) rg.paint(*fg, *out, ui.view_w(), ui.view_h(), look, nullptr, i);
        }
        clock_label(ui, ctx, rg, *fg);
    }
    ui.publish_region("chrome/clock", to_rect(rg.px_rect(*fg, clock)));
    return std::min(right_edge, to_rect(rg.px_rect(*fg, menu)).x0);
}

}

void chrome_front(Ui& ui, ShellCtx& ctx) { portrait_on_top(ui, ctx); }

void chrome_chat_front(Ui& ui, ShellCtx& ctx) {
    RetailGlue* rg = ctx.retail();
    if (!rg || !ui.canvas()) return;
    const RetailGlue::Scene* fg = rg->scene("ScreenForegroundSC2/ScreenForegroundSC2", ui.view_w(), ui.view_h());
    if (fg) chat_bar(ui, *rg, *fg, false);
}

void chrome_clock_on_top(Ui& ui, ShellCtx& ctx) {
    RetailGlue* rg = ctx.retail();
    if (!rg) return;
    const RetailGlue::Scene* fg = rg->scene("ScreenForegroundSC2/ScreenForegroundSC2", ui.view_w(), ui.view_h());
    if (fg) clock_label(ui, ctx, *rg, *fg);
}

static bool page_bar_over_match_old() {
    static const bool old = std::getenv("OMC_PAGE_BAR_OVER_MATCH_OLD") != nullptr;
    return old;
}

static bool bars_over_match_old() {
    static const bool old = std::getenv("OMC_MENU_BAR_OVER_MATCH_OLD") != nullptr;
    return old;
}

bool chrome(Ui& ui, ShellCtx& ctx, const std::string& title, unsigned flags, const std::string& legend) {
    OMC_PROF_SCOPE("ui.chrome_top");
    namespace L = layout::s10_home;
    bool back = false;
    if ((flags & kChromeFrame) && !title.empty() && !ctx.retail()) flags = (flags & ~unsigned(kChromeFrame)) | kChromeBack;
    const std::vector<FluidSpan> body_spans = ui.fluid_spans();
    ui.fluid({FluidSpan{720.0f, 1700.0f, 1.0f}});
    ui.show_badges = ctx.settings.hotkey_badges();
    if (ctx.in_match()) ui.fill(Rect{0, 0, int(ui.view_w()), int(ui.view_h())}, v2::kBgBase, kOverMatchAlpha);
    else ui.background(ctx.settings.bg_motion());
    const int line = std::max(1, ui.px(v2::kLineW));
    RetailGlue* rg = (flags & kChromeBare) ? nullptr : ctx.retail();
    if (rg && ui.painting() && !ctx.in_match()) {
        OMC_PROF_SCOPE("ui.vignette");
        const std::string tpl = vignette_old() ? std::string("ScreenHome/ScreenHome") : screen_root_template(ctx.router.top());
        if (const RetailGlue::Scene* own = tpl.empty() ? nullptr : rg->scene(tpl, ui.view_w(), ui.view_h())) {
            const int v = rg->find(*own, "Vignette");
            if (v >= 0) rg->paint(*own, *ui.canvas(), ui.view_w(), ui.view_h(), nullptr, nullptr, v);
        }
    }
    if (ctx.in_match() && !(flags & (kChromeFrame | kChromeHome | kChromeBare)) && !page_bar_over_match_old()) rg = nullptr;
    const bool bars = !rg || !(flags & kChromeFrame) || !ctx.in_match() || bars_over_match_old();
    if (!bars) flags = (flags & ~unsigned(kChromePlate)) | kChromeNoHint;
    if (rg && (!bars || retail_top(ui, ctx, *rg, flags, back))) {
        if (!(flags & (kChromeHome | kChromeFrame)) && !title.empty()) ui.text(ui.at(64.0f, 80.0f, 1200.0f, 40.0f), title, v2::kH3, v2::kTextHi);
        if ((flags & kChromePlate) && (flags & (kChromeHome | kChromeFrame)) && !home_party_old() && party_portrait(ui, ctx, *rg, portrait_front_old() || !ui.state().modal.empty())) {
        } else if (flags & kChromePlate) {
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
        if (bars && (flags & kChromeFrame) && !menu_chrome_old()) menu_subnav(ui, ctx, *rg);
        if ((flags & kChromeEsc) && ui.escape_pending() && ui.state().modal.empty()) {
            ui.use_escape();
            ctx.router.cancel();
            back = true;
        }
    } else {
        rg = nullptr;
        if (flags & kChromeFrame) flags = (flags & ~unsigned(kChromeFrame)) | kChromeBack;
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
    if (bars && rg && (flags & (kChromeHome | kChromeFrame)) && !home_chat_old()) {
        OMC_PROF_SCOPE("ui.retail_bottom");
        retail_bottom(ui, ctx, *rg, ui.at(L::kHintBar).x1, true);
        ui.fluid(body_spans);
        return back;
    }
    if (flags & kChromeNoHint) {
        ui.fluid(body_spans);
        return back;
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

bool glue_menu_panel(Ui& ui, ShellCtx& ctx) {
    if (home_rows_old() || ctx.in_match()) return false;
    OMC_PROF_SCOPE("ui.menu_panel");
    RetailGlue* rg = ctx.retail();
    if (!rg || !rg->scene("ScreenNavigationSC2/ScreenNavigationSC2", ui.view_w(), ui.view_h())) return false;
    const RetailGlue::Scene* s = menu_scene(ui, *rg);
    return s && rg->find(*s, "LanButton") >= 0 && rg->find(*s, "BorderImage") >= 0;
}

void open_menu_panel(Ui& ui) { ui.open_modal(kMenuModal); }

void menu_panel(Ui& ui, ShellCtx& ctx) {
    const std::string& open = ui.state().modal;
    if (open != kMenuModal && open != kMenuQuit) return;
    if (!glue_menu_panel(ui, ctx)) return;
    if (open == kMenuModal) {
        RetailGlue* rg = ctx.retail();
        const RetailGlue::Scene* s = rg ? menu_scene(ui, *rg) : nullptr;
        const int border = s ? rg->find(*s, "BorderImage") : -1;
        if (border < 0) {
            ui.close_modal();
            return;
        }
        if (!ui.modal_begin_bare(kMenuModal, to_rect(rg->px_rect(*s, border)), rg->text("@UI/Menu"))) return;
        std::map<std::string, ui::FrameLook> looks;
        std::vector<std::pair<Rect, bool>> rings;
        const MenuRow* chosen = nullptr;
        for (const MenuRow& m : kMenuRows) {
            const int i = rg->find(*s, m.frame);
            if (i < 0 || s->props[std::size_t(i)].hidden) continue;
            const Rect r = to_rect(rg->hit_rect(*s, i));
            static const bool help_old = std::getenv("OMC_MENU_HELP_OLD") != nullptr;
            const bool dormant = help_old && (std::string(m.frame) == "HelpButton" || std::string(m.frame) == "TutorialButton");
            Opts o;
            o.trigger = m.trigger && !dormant ? m.trigger : "";
            o.hint = dormant ? "Not part of this client yet." : m.hint;
            o.enabled = m.trigger != nullptr && !dormant;
            Ui::BareLook bl;
            std::string label = s->frames[std::size_t(i)].text;
            if (label.empty()) {
                const int li = rg->find(*s, "Label", m.frame);
                if (li >= 0) label = s->frames[std::size_t(li)].text;
            }
            if (ui.bare_button(std::string("menu/") + m.frame, r, label.empty() ? std::string(m.frame) : label, o, &bl)) chosen = &m;
            ui::FrameLook lk;
            lk.hover = bl.hover;
            lk.pressed = bl.pressed;
            lk.disabled = !bl.enabled;
            looks[m.frame] = lk;
            rings.emplace_back(r, bl.focused);
        }
        ui.modal_end();
        if (std::vector<std::uint8_t>* out = ui.canvas()) {
            rg->paint(*s, *out, ui.view_w(), ui.view_h(),
                      [&looks](const std::string& owner) {
                          auto it = looks.find(owner);
                          return it != looks.end() ? it->second : ui::FrameLook{};
                      },
                      [](const ui::SolvedFrame& f) {
                          return f.type == "ListBox" || f.type == "ScrollBar" || f.name.rfind("PulldownMenu", 0) == 0 || f.name == "PulldownBackgroundHover" ||
                                 f.name == "PulldownArrowHover";
                      });
            for (const auto& ring : rings) ui.focus_outline(ring.first, ring.second);
        }
        if (chosen) {
            const std::string frame = chosen->frame;
            if (frame == "QuitButton") {
                ui.open_modal(kMenuQuit);
            } else if (frame == "CloseButton") {
                ui.close_modal();
            } else {
                ui.close_modal();
                go(ctx, chosen->trigger);
            }
        }
        return;
    }
    if (confirm(ui, kMenuQuit, std::string("Quit ") + identity::kName + "?", "The client closes. Settings are already saved.", "Stay", "Quit") ==
        Confirm::Yes) {
        ctx.router.unwind_to(ScreenId::GlueRoot);
        ctx.quit();
    }
}

bool undrawn_answers_old() {
    static const bool old = std::getenv("OMC_UNDRAWN_ANSWERS_OLD") != nullptr;
    return old;
}

void toasts(Ui& ui, ShellCtx& ctx) {
    social_overlay(ui, ctx);
    if (!ui.painting()) return;
    const std::vector<ShellFx::Toast>& ts = ctx.fx.toasts();
    const Rect win = ui.window();
    int y = win.y0 + ui.at(0, 112, 0, 0).y0;
    const int h = ui.px(64.0f), pad = ui.px(32.0f), gap = ui.px(8.0f);
    const ui::PaintSpan span = ui::paint_span();
    ui::paint_span().on = false;
    for (const ShellFx::Toast& t : ts) {
        const int tw = std::min(win.w() - pad * 2, ui.text_width(t.text, v2::kBody) + pad * 2);
        const int x0 = win.x0 + (win.w() - tw) / 2;
        const Rect r{x0, y, x0 + tw, y + h};
        const float fade = t.ttl_ms < 400.0f ? t.ttl_ms / 400.0f : 1.0f;
        ui.fill(r, v2::kSurface2, std::uint8_t(255.0f * fade));
        ui.edge(r, t.error ? v2::kErr : t.warning ? v2::kWarn : v2::kLine3, v2::kLineW, std::uint8_t(255.0f * fade));
        if (fade > 0.5f) ui.text(r.inset(ui.px(12.0f)), t.text, v2::kBody, t.error ? v2::kErr : t.warning ? v2::kWarn : v2::kTextBody, Align::Centre);
        y += h + gap;
    }
    ui::paint_span() = span;
}

Confirm confirm(Ui& ui, const std::string& id, const std::string& title, const std::string& body, const std::string& no_label,
                const std::string& yes_label, bool danger) {
    namespace M = layout::m01_confirm;
    const bool was_open = ui.state().modal == id;
    const std::vector<FluidSpan> body_spans = ui.fluid_spans();
    const std::vector<Ui::Remap> body_boxes = ui.remaps();
    ui.remap({});
    ui.fluid_centred(M::kDialog640x320.x, M::kDialog640x320.x + M::kDialog640x320.w);
    if (!ui.modal_begin(id, ui.at(M::kDialog640x320), title)) {
        ui.fluid(body_spans);
        ui.remap(body_boxes);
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
    ui.remap(body_boxes);
    if (out != Confirm::None) ui.close_modal();
    return out;
}

}
