#include "omc/app/shell_screens.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "omc/app/shell_retail.hpp"
#include "omc/campaign/flow.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;

namespace {

bool stub(Ui& ui, ShellCtx& ctx, const char* title) {
    chrome(ui, ctx, title, menu_chrome_flags(true));
    return true;
}

bool routes_old() {
    static const bool old = std::getenv("OMC_SCREEN_ROUTES_OLD") != nullptr;
    return old;
}

bool profile_route(Ui& ui, ShellCtx& ctx, int route, int group, int page, const char* title) {
    if (routes_old()) return stub(ui, ctx, title);
    UiState& st = ui.state();
    const int gen = int(ctx.router.changes());
    if (st.num["profile/route"] != route || st.num["profile/route_gen"] != gen) {
        st.num["profile/route"] = route;
        st.num["profile/route_gen"] = gen;
        st.num["profile/group"] = group;
        st.num["profile/page"] = page;
        st.str["profile/cat"].clear();
    }
    return screen_profile_window(ui, ctx);
}

bool challenges_old() {
    static const bool old = std::getenv("OMC_CHALLENGES_OLD") != nullptr;
    return old;
}

layout::R rp(float x, float y, float w, float h) {
    constexpr float k = 2136.0f / 1538.0f;
    return layout::R{x * k, (y - 31.0f) * k, w * k, h * k};
}

void retail_label(Ui& ui, ShellCtx& ctx, const Rect& r, const std::string& text, const char* style, float scale) {
    RetailGlue* rg = ctx.retail();
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!rg || !out) return;
    rg->draw_label(*out, ui.view_w(), ui.view_h(), r.x0, r.y0, r.x1, r.y1, text, style, scale * RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH, ui::FrameLook{}, 1.0f);
}

bool windows_old() {
    static const bool old = std::getenv("OMC_FRIENDS_ARCHIVES_OLD") != nullptr;
    return old;
}

std::string game_text(ShellCtx& ctx, const char* key, const char* fallback) {
    RetailGlue* rg = ctx.retail();
    std::string t = rg ? rg->text(key) : std::string();
    for (const char* tag : {"<h/>", "<n/>"}) {
        const std::size_t p = t.find(tag);
        if (p != std::string::npos) t.erase(p, 4);
    }
    return t.empty() ? std::string(fallback) : t;
}

void panel_box(Ui& ui, const Rect& r) {
    ui.fill(r, theme::Rgb{6, 16, 36}, 235);
    ui.edge(r, theme::Rgb{30, 80, 150}, 1.5f);
}

}

bool screen_coop_missions(Ui& ui, ShellCtx& ctx) {
    if (routes_old()) return stub(ui, ctx, "CO-OP MISSIONS");
    UiState& st = ui.state();
    const int gen = int(ctx.router.changes());
    if (st.num["coop/route"] != 1 || st.num["coop/route_gen"] != gen) {
        st.num["coop/route"] = 1;
        st.num["coop/route_gen"] = gen;
        st.num["coop/mode"] = 0;
    }
    return screen_coop(ui, ctx);
}

bool screen_friends(Ui& ui, ShellCtx& ctx) {
    if (windows_old()) return stub(ui, ctx, "FRIENDS");
    ui.state().num["social/panel"] = 1;
    ctx.router.replace(ScreenId::Home);
    return screen_home(ui, ctx);
}
bool screen_challenges(Ui& ui, ShellCtx& ctx) {
    if (challenges_old()) return stub(ui, ctx, "CHALLENGES");
    chrome(ui, ctx, "CHALLENGES", menu_chrome_flags(true));
    UiState& st = ui.state();
    int& sel = st.num["challenges/sel"];
    const std::vector<ShellCtx::ChallengeEntry>& list = ctx.challenges();
    RetailGlue* rg = ctx.retail();
    const auto text = [&](const char* key, const char* fallback) {
        std::string t = rg ? rg->text(key) : std::string();
        return t.empty() ? std::string(fallback) : t;
    };
    retail_label(ui, ctx, ui.at(rp(85, 146, 900, 32)), text("@UI/ScreenSingleChallenge", "CHALLENGES"), "BattlenetTitle", 1.0f);
    retail_label(ui, ctx, ui.at(rp(85, 185, 1000, 18)), text("@UI/ScreenSingleChallengeDescription", ""), "BattlenetSubtitle", 1.0f);
    static const char* const kCategory[3] = {"BASIC", "ADVANCED", "EXPERT"};
    int col[3] = {0, 0, 0};
    sel = std::max(0, std::min(sel, std::max(0, int(list.size()) - 1)));
    for (int c = 0; c < 3; ++c)
        ui.text(ui.at(rp(85, 231.0f + 79.5f * float(c), 300, 18)), kCategory[c], v2::kLabel, v2::kTextHi);
    for (std::size_t i = 0; i < list.size(); ++i) {
        const int c = list[i].category;
        const Rect r = ui.at(rp(87.0f + 230.5f * float(col[c]++), 259.0f + 79.5f * float(c), 224, 32));
        Opts o;
        o.hint = "Show this challenge.";
        if (ui.button("challenges/pick/" + std::to_string(i), r, list[i].name, int(i) == sel ? ButtonKind::Primary : ButtonKind::Normal, o)) sel = int(i);
    }
    if (!list.empty()) {
        const ShellCtx::ChallengeEntry& e = list[std::size_t(sel)];
        std::string up = e.name;
        for (char& ch : up) ch = char(std::toupper(static_cast<unsigned char>(ch)));
        retail_label(ui, ctx, ui.at(rp(85, 484, 700, 30)), up, "BattlenetTitle", 0.75f);
        ui.text(ui.at(rp(85, 525, 640, 34)), e.tip, v2::kSmall, theme::Rgb{92, 118, 150});
    }
    ui.text(ui.at(rp(85, 589, 400, 16)), "BEST SCORE:", v2::kLabel, theme::Rgb{70, 170, 240});
    ui.text(ui.at(rp(85, 603, 400, 16)), "NOT YET COMPLETED", v2::kSmall, v2::kTextHi);
    Opts play;
    play.enabled = false;
    play.why_disabled = "Challenge missions are not part of this client yet.";
    ui.button("challenges/play", ui.at(rp(82, 728, 197, 40)), game_text(ctx, "@UI/ChallengePanelPlay_Control", "PLAY"), ButtonKind::Primary, play);
    Opts load;
    load.enabled = false;
    load.why_disabled = "Challenge missions are not part of this client yet.";
    ui.button("challenges/load", ui.at(rp(292, 728, 197, 40)), game_text(ctx, "@UI/CampaignPanelLoad_Control", "LOAD SAVED GAME"), ButtonKind::Normal, load);
    Opts back;
    back.hint = "Back to the campaigns.";
    back.trigger = "BackButton";
    if (ui.button("challenges/back", ui.at(rp(503, 728, 197, 40)), game_text(ctx, "@UI/ChallengePanelBack_Control", "BACK"), ButtonKind::Normal, back)) ctx.router.follow("BackButton");
    return true;
}
bool screen_archives(Ui& ui, ShellCtx& ctx) {
    if (windows_old()) return stub(ui, ctx, "ARCHIVES");
    ui.fill(ui.view(), theme::Rgb{2, 8, 14}, 255);
    UiState& st = ui.state();
    int& sel = st.num["archives/sel"];
    const std::vector<campaign::CampaignFlow>& flows = ctx.campaign_flows();
    const int ci = std::max(0, std::min(ctx.selected_campaign(), int(flows.size()) - 1));
    const std::vector<campaign::MissionInfo> none;
    const std::vector<campaign::MissionInfo>& ms = flows.empty() ? none : flows[std::size_t(ci)].missions;
    sel = std::max(0, std::min(sel, std::max(0, int(ms.size()) - 1)));
    panel_box(ui, ui.at(rp(200, 130, 1140, 740)));
    retail_label(ui, ctx, ui.at(rp(520, 85, 500, 50)), game_text(ctx, "@UI/BattleReportPanelTitle", "MISSION ARCHIVES"), "BattlenetTitle", 0.9f);
    panel_box(ui, ui.at(rp(235, 170, 345, 650)));
    ui.text(ui.at(rp(245, 200, 325, 30)), game_text(ctx, "@UI/BattleReportPanelSelectHeading", "SELECT A MISSION:"), v2::kLabel, theme::Rgb{92, 118, 150}, Align::Centre);
    const Rect lvp = ui.at(rp(250, 258, 300, 470));
    const int rowh = ui.px(rp(0, 0, 0, 46.5f).h);
    const Ui::Range rg = ui.list("archives/list", lvp, int(ms.size()), rowh, rowh, 1, sel);
    for (int i = rg.first; i < rg.first + rg.count; ++i) {
        const Rect r = ui.list_item_rect(i);
        Opts o;
        o.hint = "Show this mission.";
        if (ui.button("archives/m/" + std::to_string(i), r, ms[std::size_t(i)].title, i == sel ? ButtonKind::Primary : ButtonKind::Normal, o)) sel = i;
    }
    ui.list_end();
    ui.text(ui.at(rp(245, 745, 325, 22)), "MISSIONS:", v2::kLabel, theme::Rgb{92, 118, 150}, Align::Centre);
    ui.text(ui.at(rp(245, 768, 325, 40)), std::to_string(ms.size()), v2::kH3, v2::kTextHi, Align::Centre);
    panel_box(ui, ui.at(rp(598, 170, 700, 340)));
    if (!ms.empty()) {
        std::string up = ms[std::size_t(sel)].title;
        for (char& ch : up) ch = char(std::toupper(static_cast<unsigned char>(ch)));
        ui.text(ui.at(rp(620, 455, 100, 16)), "MISSION", v2::kSmall, theme::Rgb{92, 118, 150});
        retail_label(ui, ctx, ui.at(rp(620, 468, 660, 30)), up, "BattlenetTitle", 0.6f);
        ui.text(ui.at(rp(620, 190, 660, 60)), ms[std::size_t(sel)].summary, v2::kSmall, theme::Rgb{140, 200, 255});
    }
    Opts close;
    close.hint = "Close the archives.";
    close.trigger = "BackButton";
    if (ui.button("archives/close", ui.at(rp(1150, 820, 170, 34)), game_text(ctx, "@UI/Close_Control", "CLOSE"), ButtonKind::Primary, close)) ctx.router.follow("BackButton");
    return true;
}
bool screen_achievements(Ui& ui, ShellCtx& ctx) { return profile_route(ui, ctx, 1, 1, 1, "ACHIEVEMENTS"); }
bool screen_ladders(Ui& ui, ShellCtx& ctx) { return profile_route(ui, ctx, 2, 2, 4, "LADDERS"); }
bool screen_match_history(Ui& ui, ShellCtx& ctx) { return profile_route(ui, ctx, 3, 0, 3, "MATCH HISTORY"); }

}
