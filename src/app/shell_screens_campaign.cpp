#include "omc/app/campaign_shelf.hpp"
#include "omc/app/shell_screens.hpp"

#include <cctype>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <tuple>

#include "omc/app/shell_mission_archive.hpp"
#include "omc/app/shell_mission_panel.hpp"
#include "omc/app/shell_page.hpp"
#include "omc/app/shell_retail.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;

namespace {

constexpr layout::R kCard{64, 160, 1349, 640};
constexpr layout::R kHeadline{112, 240, 1253, 48};
constexpr layout::R kLine1{112, 304, 1253, 32};
constexpr layout::R kLine2{112, 340, 1253, 32};
constexpr layout::R kListLabel{112, 412, 1253, 24};
constexpr float kListTop = 448.0f, kListPitch = 56.0f;
constexpr layout::R kSide{1445, 160, 624, 640};

constexpr layout::R kCampaigns{64, 160, 560, 940};
constexpr layout::R kMissions{656, 160, 720, 940};
constexpr layout::R kMissionPanel{1408, 160, 661, 940};
constexpr layout::R kBriefing{64, 160, 1349, 940};
constexpr layout::R kLevelPanel{1445, 160, 624, 940};
constexpr const char* kLevels[] = {"Casual", "Normal", "Hard", "Brutal"};

bool screen_campaign_card(Ui& ui, ShellCtx& ctx) {
    chrome(ui, ctx, "CAMPAIGN", kChromeBack | kChromePlate, "ESC Back");
    ui.panel(ui.at(kCard), "Coming soon");
    ui.text(ui.at(kHeadline), "The story campaigns come after version 1.0", v2::kH2, v2::kTextHi);
    ui.text(ui.at(kLine1), "This client plays melee today: skirmish and custom games against the A.I.", v2::kBody, v2::kTextBody);
    ui.text(ui.at(kLine2), "Your progress will be kept here once the campaigns open.", v2::kBody, v2::kTextBody);
    const std::vector<std::string>& titles = ctx.campaign_titles();
    ui.text(ui.at(kListLabel), titles.empty() ? "NO CAMPAIGN FOUND IN THE GAME DATA" : "IN YOUR GAME DATA", v2::kLabel, v2::kTextMuted);
    for (std::size_t i = 0; i < titles.size() && i < 5; ++i) {
        const Rect r = ui.at(112.0f, kListTop + kListPitch * float(i), 1253.0f, 48.0f);
        ui.fill(Rect{r.x0, r.y0 + ui.px(12.0f), r.x0 + ui.px(6.0f), r.y1 - ui.px(12.0f)}, v2::kLine3);
        ui.text(Rect{r.x0 + ui.px(24.0f), r.y0, r.x1 - ui.px(200.0f), r.y1}, titles[i], v2::kH3, v2::kTextHi);
        ui.text(Rect{r.x1 - ui.px(200.0f), r.y0, r.x1, r.y1}, "SOON", v2::kLabel, v2::kTextMuted, Align::Right);
        ui.publish_region("campaign/title" + std::to_string(i), r, titles[i]);
    }
    const Rect side = ui.at(kSide);
    ui.panel(side, "Meanwhile");
    ui.text(Rect{side.x0 + ui.px(24.0f), side.y0 + ui.px(80.0f), side.x1 - ui.px(24.0f), side.y0 + ui.px(112.0f)}, "Every melee map in your game folder is playable.",
            v2::kBody, v2::kTextBody);
    ui.text(Rect{side.x0 + ui.px(24.0f), side.y0 + ui.px(116.0f), side.x1 - ui.px(24.0f), side.y0 + ui.px(148.0f)}, "Back (Esc) leads to Home.", v2::kSmall,
            v2::kTextMuted);
    toasts(ui, ctx);
    return true;
}

std::vector<campaign::MissionInfo> playable(const campaign::CampaignFlow& f) {
    std::vector<campaign::MissionInfo> out;
    for (const campaign::MissionInfo& m : f.missions)
        if (m.mission && !m.map_path.empty()) out.push_back(m);
    return out;
}

Rect mission_header(Ui& ui, ShellCtx& ctx, Rect r, const campaign::MissionInfo& m, const char* image_id, int img_w) {
    const int pad = ui.px(24.0f);
    const int w = std::min(img_w, r.w() - 2 * pad);
    const int img_h = w * 9 / 16;
    const Rect img{r.x0 + pad, r.y0 + pad, r.x0 + pad + w, r.y0 + pad + img_h};
    ui.image(img, ctx.data_image(m.loading_image), draw::Fit::Cover, "No image");
    ui.publish_region(image_id, img, m.loading_image);
    const Rect title{r.x0 + pad, img.y1 + ui.px(20.0f), r.x1 - pad, img.y1 + ui.px(68.0f)};
    ui.text(title, m.title, v2::kH2, v2::kTextHi);
    ui.publish_region("mission/title", title, m.title);
    const Rect sub{title.x0, title.y1 + ui.px(4.0f), title.x1, title.y1 + ui.px(32.0f)};
    ui.text(sub, plain_text(m.subtitle), v2::kLabel, v2::kTextMuted);
    return Rect{title.x0, sub.y1 + ui.px(16.0f), title.x1, r.y1 - pad};
}

}

std::string plain_text(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '<') {
            const std::size_t e = s.find('>', i);
            if (e == std::string::npos) break;
            const std::string tag = s.substr(i, e - i + 1);
            if (tag == "<n/>" || tag == "<n />") out += '\n';
            i = e;
            continue;
        }
        if (s[i] != '\r') out += s[i];
    }
    return out;
}

int text_block(Ui& ui, Rect r, const std::string& s, theme::Type role, theme::Rgb c, int line_h) {
    int y = r.y0;
    std::size_t p = 0;
    const std::string body = plain_text(s);
    while (p <= body.size() && y + line_h <= r.y1) {
        std::size_t nl = body.find('\n', p);
        if (nl == std::string::npos) nl = body.size();
        const std::string para = body.substr(p, nl - p);
        std::string line;
        std::size_t w = 0;
        while (w < para.size() && y + line_h <= r.y1) {
            while (w < para.size() && para[w] == ' ') ++w;
            std::size_t e = para.find(' ', w);
            if (e == std::string::npos) e = para.size();
            const std::string word = para.substr(w, e - w);
            w = e;
            if (word.empty()) continue;
            const std::string next = line.empty() ? word : line + " " + word;
            if (!line.empty() && ui.text_width(next, role) > r.w()) {
                ui.text(Rect{r.x0, y, r.x1, y + line_h}, line, role, c);
                y += line_h;
                line = word;
            } else {
                line = next;
            }
        }
        if (!line.empty() && y + line_h <= r.y1) {
            ui.text(Rect{r.x0, y, r.x1, y + line_h}, line, role, c);
            y += line_h;
        }
        if (para.empty()) y += line_h / 2;
        p = nl + 1;
    }
    return y - r.y0;
}

bool screen_campaign_list(Ui& ui, ShellCtx& ctx, bool framed);
bool screen_campaign_hub(Ui& ui, ShellCtx& ctx);
bool screen_campaign_page(Ui& ui, ShellCtx& ctx);

bool campaign_hub_old() {
    static const bool old = std::getenv("OMC_CAMPAIGN_HUB_OLD") != nullptr;
    return old;
}

bool screen_campaign(Ui& ui, ShellCtx& ctx) {
    if (campaign::mission_catalog_old()) return screen_campaign_card(ui, ctx);
    if (campaign_hub_old() || !ctx.retail()) return screen_campaign_list(ui, ctx, false);
    if (ctx.campaign_view() == 1) return screen_campaign_page(ui, ctx);
    if (ctx.campaign_view() == 2) return screen_campaign_list(ui, ctx, true);
    return screen_campaign_hub(ui, ctx);
}

bool screen_campaign_list(Ui& ui, ShellCtx& ctx, bool framed) {
    if (framed) {
        chrome(ui, ctx, "", kChromeFrame | kChromePlate);
        if (ui.escape_pending() && ui.state().modal.empty()) {
            ui.use_escape();
            ctx.set_campaign_view(1);
        }
        Opts b;
        b.hint = "Back to the campaign page.";
        if (ui.button("campaign/list_back", ui.at(1700.0f, 96.0f, 360.0f, 56.0f), "Back", ButtonKind::Normal, b)) ctx.set_campaign_view(1);
    } else {
        chrome(ui, ctx, "CAMPAIGN", kChromeBack | kChromePlate, "ESC Back");
    }
    const std::vector<campaign::CampaignFlow>& flows = ctx.campaign_flows();
    const std::vector<std::string>& titles = ctx.campaign_titles();

    const Rect left = ui.at(kCampaigns);
    ui.panel(left, "Campaigns");
    if (titles.empty())
        ui.text(Rect{left.x0 + ui.px(24.0f), left.y0 + ui.px(72.0f), left.x1 - ui.px(24.0f), left.y0 + ui.px(104.0f)}, "No campaign found in the game data.",
                v2::kBody, v2::kTextMuted);
    for (std::size_t i = 0; i < titles.size() && i < 8; ++i) {
        const Rect r{left.x0 + ui.px(16.0f), left.y0 + ui.px(64.0f + 64.0f * float(i)), left.x1 - ui.px(16.0f), left.y0 + ui.px(120.0f + 64.0f * float(i))};
        static const bool installed_old = std::getenv("OMC_CAMPAIGN_INSTALLED_OLD") != nullptr;
        const bool present = installed_old || (i < flows.size() && flows[i].installed);
        const bool has = present && i < flows.size() && !playable(flows[i]).empty();
        Opts o;
        if (!present) {
            o.tag = "NOT AVAILABLE";
            o.enabled = false;
        } else if (!has)
            o.tag = "SOON";
        if (ui.item("campaign/pick" + std::to_string(i), r, int(i) == ctx.selected_campaign(), titles[i], o) && present) ctx.select_campaign(int(i));
        ui.publish_region("campaign/title" + std::to_string(i), r, titles[i]);
    }

    const int sel = ctx.selected_campaign();
    const std::vector<campaign::MissionInfo> missions =
        sel >= 0 && std::size_t(sel) < flows.size() ? playable(flows[std::size_t(sel)]) : std::vector<campaign::MissionInfo>{};
    if (!ctx.picked_mission())
        for (const campaign::MissionInfo& m : missions)
            if (ctx.mission_open(m.id) && !ctx.mission_done(m.id)) {
                ctx.pick_mission(m.id);
                break;
            }
    if (!ctx.picked_mission() && !missions.empty()) ctx.pick_mission(missions.front().id);

    const Rect mid = ui.at(kMissions);
    ui.panel(mid, "Missions");
    if (missions.empty()) {
        ui.text(Rect{mid.x0 + ui.px(24.0f), mid.y0 + ui.px(72.0f), mid.x1 - ui.px(24.0f), mid.y0 + ui.px(104.0f)},
                "This campaign has no mission this client can play yet.", v2::kBody, v2::kTextMuted);
    } else {
        const Rect vp{mid.x0 + ui.px(16.0f), mid.y0 + ui.px(64.0f), mid.x1 - ui.px(16.0f), mid.y1 - ui.px(16.0f)};
        int cur = 0;
        for (std::size_t i = 0; i < missions.size(); ++i)
            if (ctx.picked_mission() && missions[i].id == ctx.picked_mission()->id) cur = int(i);
        int moved = cur;
        const int row_h = ui.touch_row(ui.px(48.0f)), pitch = ui.px(52.0f) + row_h - ui.px(48.0f);
        const Ui::Range rg = ui.list("campaign/missions", vp, int(missions.size()), pitch, row_h, 1, moved);
        if (moved != cur && moved >= 0 && moved < int(missions.size())) ctx.pick_mission(missions[std::size_t(moved)].id);
        for (int i = rg.first; i < rg.first + rg.count; ++i) {
            const campaign::MissionInfo& m = missions[std::size_t(i)];
            Opts o;
            o.hint = plain_text(m.subtitle);
            if (ctx.mission_done(m.id)) o.tag = "DONE";
            else if (!ctx.mission_open(m.id)) o.tag = "LOCKED";
            const bool picked = ctx.picked_mission() && ctx.picked_mission()->id == m.id;
            if (ui.item("campaign/mission/" + m.id, ui.list_item_rect(i), picked, m.title, o)) ctx.pick_mission(m.id);
        }
        ui.list_end();
    }

    const Rect side = ui.at(kMissionPanel);
    ui.panel(side);
    if (const campaign::MissionInfo* m = ctx.picked_mission()) {
        const Rect body = mission_header(ui, ctx, side, *m, "campaign/mission_image", side.w());
        const Rect play{body.x0, body.y1 - ui.px(64.0f), body.x1, body.y1};
        text_block(ui, Rect{body.x0, body.y0, body.x1, play.y0 - ui.px(16.0f)}, m->summary, v2::kBody, v2::kTextBody, ui.px(30.0f));
        Opts o;
        o.trigger = "select mission";
        o.enabled = ctx.mission_open(m->id);
        o.why_disabled = "Finish the missions before this one first.";
        o.hint = "Choose the difficulty and start this mission.";
        if (ui.button("campaign/play", play, "Play mission", ButtonKind::Primary, o) && o.enabled) ctx.router.follow("select mission");
    }
    toasts(ui, ctx);
    return true;
}

namespace {

Rect px_of(const ui::Rect& r) {
    return Rect{int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h))};
}

std::string upper_text(std::string s) {
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string text_key_of(const std::string& title) {
    std::string out;
    bool up = true;
    for (char c : title) {
        if (c == ' ') {
            up = true;
            continue;
        }
        out += up ? char(std::toupper(static_cast<unsigned char>(c))) : c;
        up = false;
    }
    return out;
}

bool page_art_old() {
    static const bool old = std::getenv("OMC_CAMPAIGN_PAGE_ART_OLD") != nullptr;
    return old;
}

void blit_art(Ui& ui, RetailGlue& rg, Rect r, const std::string& texture, ui::SliceKind kind, float k, theme::Rgb tint, float alpha, bool additive) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || r.empty()) return;
    const ui::PaintImage img = rg.image(texture);
    if (!img.ok()) return;
    ui::PaintTarget t;
    t.rgba = out;
    t.w = ui.view_w();
    t.h = ui.view_h();
    ui::blit_frame(t, r.x0, r.y0, r.x1, r.y1, img, kind, true, k, tint.r, tint.g, tint.b, alpha, additive);
}

bool details_old() {
    static const bool old = std::getenv("OMC_CAMPAIGN_DETAILS_OLD") != nullptr;
    return old;
}

constexpr float kPatternAlpha = 0.4f, kPulldownTextInset = 16.0f;

void more_face(Ui& ui, RetailGlue& rg, Rect r, float hk, const std::string& label, float hover) {
    const bool fit = !details_old();
    const float k = RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH;
    const int x0 = r.x0 + int(std::lround(kPulldownTextInset * hk));
    const int x1 = x0 + int(std::lround(rg.text_width(label, "BattlenetStandardButton", k) * k)) + 2;
    if (fit) ui.publish_region("campaign/more_label", Rect{x0, r.y0, x1, r.y1}, label);
    if (!ui.skin() || !ui.skin()->pulldown(ui, r, fit ? std::string() : label, hover, true))
        return void(retail_text(ui, rg, r, label, "CampaignPanelItemTitle", false));
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!fit || !out) return;
    ui::FrameLook look;
    look.hover = hover;
    rg.draw_label(*out, ui.view_w(), ui.view_h(), x0, r.y0, x1, r.y1, label, "BattlenetStandardButton", k, look, 1.0f);
}

std::string hub_progress(ShellCtx& ctx, const campaign::CampaignFlow& flow) {
    static const bool told_old = std::getenv("OMC_HUB_TOLD_TEXT_OLD") != nullptr;
    if (const campaign::CampaignShown* told = told_old ? ctx.campaign_shown(flow.name) : nullptr; told && !plain_text(told->text).empty())
        return plain_text(told->text);
    campaign::CompletedSet done;
    int total = 0, won = 0;
    for (const campaign::MissionInfo& m : flow.missions) {
        if (!m.mission) continue;
        if (ctx.mission_done(m.id)) done.insert(m.id);
        if (m.map_path.empty()) continue;
        ++total;
        won += ctx.mission_done(m.id) ? 1 : 0;
    }
    if (total <= 0) return "No playable mission yet";
    if (!details_old() && !mission_archive_old()) std::tie(won, total) = mission_archive_count(flow, done);
    return "Missions: " + std::to_string(won) + " / " + std::to_string(total);
}

Rect pattern_rect(RetailGlue& rg, const RetailGlue::Scene& page, Rect panel, float hk) {
    int width = int(std::lround(980.0f * hk));
    if (const int i = rg.find(page, "ContentBGShimmer"); i >= 0 && !details_old()) width = int(std::lround(rg.px_rect(page, i).w));
    return panel.empty() ? Rect{} : Rect{panel.x0, panel.y0, panel.x0 + width, panel.y1};
}
void custom_outline(Ui& ui, RetailGlue& rg, float k) {
    const auto u = [k](float v) { return int(std::lround(v * k)); };
    const Rect box{u(244.0f), u(83.0f), u(382.0f), u(111.0f)};
    ui.fill(box, theme::Rgb{12, 33, 53}, 153);
    const theme::Rgb line{34, 110, 145};
    const int t = std::max(1, u(1.5f));
    ui.fill(Rect{box.x0, box.y0, box.x1, box.y0 + t}, line);
    ui.fill(Rect{box.x0, box.y1 - t, box.x1, box.y1}, line);
    ui.fill(Rect{box.x0, box.y0, box.x0 + t, box.y1}, line);
    ui.fill(Rect{box.x1 - t, box.y0, box.x1, box.y1}, line);
    blit_art(ui, rg, Rect{box.x1 - u(32.0f), box.y0 + u(5.0f), box.x1 - u(8.0f), box.y1 - u(5.0f)},
             "Assets/Textures/UI_Battlenet_Glues_SubnavExtendedButtons_Arrows.dds", ui::SliceKind::Stretch, k, line, 1.0f, false);
}

void subnav_row(Ui& ui, RetailGlue& rg) {
    std::vector<std::uint8_t>* out = ui.canvas();
    const float k = RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH;
    const int y0 = int(std::lround(72.0f * k)), y1 = int(std::lround(124.0f * k));
    ui.publish_region("campaign/subnav", Rect{0, y0, int(ui.view_w()), y1});
    if (!out) return;
    ui::PaintTarget t;
    t.rgba = out;
    t.w = ui.view_w();
    t.h = ui.view_h();
    const ui::PaintImage bg = rg.image("@UI/Glues_Battlenet_SubNav_Bg");
    if (bg.ok()) ui::blit_frame(t, 0, y0, int(ui.view_w() * 0.93f), y1, bg, ui::SliceKind::NineSlice, true, k, 255, 255, 255, 1.0f, false);
    const std::string official = rg.text("@UI/ScreenCampaign/OfficialCampaignsButton");
    const std::string custom = rg.text("@UI/ScreenCampaign/CustomCampaignNavButton");
    const int cy = (y0 + y1) / 2 - int(std::lround(1.0f * k));
    const int ox0 = int(std::lround(112.0f * k)), ox1 = int(std::lround(208.0f * k));
    rg.draw_label(*out, ui.view_w(), ui.view_h(), ox0, cy - int(std::lround(14.0f * k)), ox1, cy + int(std::lround(14.0f * k)), official.empty() ? "OFFICIAL" : official,
                  "BattlenetTopNav", k * 0.8f, ui::FrameLook{}, 1.0f);
    const ui::PaintImage slab = rg.image("@UI/Glues_Battlenet_TopNav_BottomHighlightAnim");
    ui.fill(Rect{ox0, y1 - std::max(1, int(std::lround(2.0f * k))), ox1, y1}, theme::Rgb{0, 160, 255});
    (void)slab;
    int cx0 = int(std::lround(244.0f * k)), cx1 = int(std::lround(380.0f * k));
    if (!page_art_old()) {
        custom_outline(ui, rg, k);
        cx0 = int(std::lround(250.0f * k));
        cx1 = int(std::lround(348.0f * k));
    }
    rg.draw_label(*out, ui.view_w(), ui.view_h(), cx0, cy - int(std::lround(14.0f * k)), cx1, cy + int(std::lround(14.0f * k)), custom.empty() ? "CUSTOM" : custom,
                  "BattlenetTopNav", k * 0.8f, ui::FrameLook{}, 1.0f);
}

bool back_to_hub(Ui& ui, ShellCtx& ctx, RetailGlue& rg, const RetailGlue::Scene& page) {
    const int back = rg.find(page, "BackButton");
    if (back < 0) return false;
    const ui::Rect r = rg.px_rect(page, back);
    const float k = page.scale();
    Rect hit{int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + 360.0f * k)), int(std::lround(r.y + r.h))};
    Opts o;
    o.hint = "Back to the campaign selection (Esc).";
    Ui::BareLook bl;
    const bool clicked = ui.bare_button("campaign/back", hit, "Back", o, &bl);
    ui.focus_outline(hit, bl.focused);
    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        rg.paint(page, *out, ui.view_w(), ui.view_h(), [lk](const std::string&) { return lk; }, [](const ui::SolvedFrame& f) { return f.name == "Label"; }, back);
        std::string label = rg.text("@UI/CampaignPanel/BacktoCampaignSelection");
        if (label.empty() || label[0] == '@') label = "BACK TO CAMPAIGN SELECTION";
        const float text_x = page_art_old() ? 42.0f : 53.0f;
        if (const int n = rg.find(page, "NormalImage", "BackButton"); n >= 0 && !page_art_old()) {
            const ui::PaintImage arrow = rg.image("Assets/Textures/UI_Glues_BlueButtons_PageArrow.dds");
            const ui::Rect b = rg.px_rect(page, n);
            if (arrow.ok()) {
                const float cx = b.x + b.w * 0.5f, cy = b.y + b.h * 0.5f, hw = float(arrow.w) * k * 0.5f, hh = float(arrow.h) * k * 0.5f;
                blit_art(ui, rg, Rect{int(std::lround(cx - hw)), int(std::lround(cy - hh)), int(std::lround(cx + hw)), int(std::lround(cy + hh))},
                         "Assets/Textures/UI_Glues_BlueButtons_PageArrow.dds", ui::SliceKind::Stretch, k, theme::Rgb{255, 255, 255}, 1.0f, false);
            }
        }
        rg.draw_label(*out, ui.view_w(), ui.view_h(), int(std::lround(r.x + text_x * k)), int(std::lround(r.y + 4.0f * k)), int(std::lround(r.x + 470.0f * k)),
                      int(std::lround(r.y + r.h - 4.0f * k)), label, "Campaign_BackButton", k, lk, 1.0f);
    }
    (void)ctx;
    return clicked;
}

bool new_campaign_old() {
    static const bool old = std::getenv("OMC_NEW_CAMPAIGN_OLD") != nullptr;
    return old;
}

bool new_campaign_asks_old() {
    static const bool old = std::getenv("OMC_NEW_CAMPAIGN_ASK_OLD") != nullptr;
    return old;
}

constexpr const char* kNewCampaign = "campaign/new";
constexpr const char* kNewCampaignAsk = "campaign/new/ask";

int missions_won(ShellCtx& ctx) {
    int won = 0;
    const std::vector<campaign::CampaignFlow>& flows = ctx.campaign_flows();
    if (const int sel = ctx.selected_campaign(); sel >= 0 && std::size_t(sel) < flows.size())
        for (const campaign::MissionInfo& m : flows[std::size_t(sel)].missions) won += m.mission && !m.map_path.empty() && ctx.mission_done(m.id) ? 1 : 0;
    return won;
}

void start_new_campaign(ShellCtx& ctx, int level) {
    if (!ctx.begin_campaign(level)) ctx.fx.toast(campaign_trouble("The campaign could not be started."), true);
}

void new_campaign_question(Ui& ui, ShellCtx& ctx) {
    if (ui.state().modal != kNewCampaignAsk) return;
    const int won = missions_won(ctx);
    const std::string lost = won == 0 ? "ends it: the place where it was left," : "ends it: " + std::to_string(won) + (won == 1 ? " mission won, credits" : " missions won, credits");
    const std::string aside = "puts it aside" + (won == 0 ? std::string(".") : " with " + std::to_string(won) + (won == 1 ? " mission won." : " missions won."));
    const std::string words = campaign_shelf_old() ? lost + "\nand purchases are lost. Saved games stay." : aside + "\nLoading one of its saved games brings it back.";
    if (confirm(ui, kNewCampaignAsk, "NEW CAMPAIGN", "A campaign is under way. A new one\n" + words,
                "Keep", "Begin anew", true) == Confirm::Yes)
        start_new_campaign(ctx, ui.state().num["campaign/new_level"]);
}

void hexagon(Ui& ui, int cx, int cy, float radius, theme::Rgb c, std::uint8_t alpha) {
    for (int y = -int(radius); y <= int(radius); ++y) {
        const int half = int(std::lround(std::min(radius * 0.866f, (radius - std::fabs(float(y))) * 1.732f)));
        if (half > 0) ui.fill(Rect{cx - half, cy + y, cx + half, cy + y + 1}, c, alpha);
    }
}

void new_campaign_dialog(Ui& ui, ShellCtx& ctx, RetailGlue& rg, float hk) {
    static int chosen = -1;
    if (ui.state().modal != kNewCampaign) {
        chosen = -1;
        return;
    }
    const float mid = float(ui.view_w()) * 0.5f;
    const auto at = [hk](float v) { return int(std::lround(v * hk)); };
    const auto box = [&](float x0, float y0, float x1, float y1) {
        return Rect{int(std::lround(mid + (x0 - 768.0f) * hk)), at(y0), int(std::lround(mid + (x1 - 768.0f) * hk)), at(y1)};
    };
    const auto words = [&](const std::string& key, const char* fallback) {
        std::string t = rg.text(key);
        return t.empty() || t[0] == '@' ? std::string(fallback) : t;
    };
    const Rect frame = box(467.0f, 166.0f, 1069.0f, 698.0f);
    if (!ui.modal_begin_bare(kNewCampaign, frame, "SELECT DIFFICULTY")) return;
    ui.fill(Rect{0, 0, int(ui.view_w()), int(ui.view_h())}, theme::Rgb{0, 0, 0}, 170);
    ui.fill(frame, theme::Rgb{2, 12, 34}, 245);
    const theme::Rgb line{38, 122, 230};
    const int t = std::max(2, at(3.0f));
    ui.fill(Rect{frame.x0, frame.y0, frame.x1, frame.y0 + t}, line);
    ui.fill(Rect{frame.x0, frame.y1 - t, frame.x1, frame.y1}, line);
    ui.fill(Rect{frame.x0, frame.y0, frame.x0 + t, frame.y1}, line);
    ui.fill(Rect{frame.x1 - t, frame.y0, frame.x1, frame.y1}, line);
    retail_text(ui, rg, box(483.0f, 186.0f, 1052.0f, 214.0f), words("@UI/DifficultySelectionDialogTitle", "SELECT DIFFICULTY"), "BattlenetTopNav", false);
    static const char* const kNames[] = {"CASUAL", "NORMAL", "HARD", "BRUTAL"};
    const Align left = Align::Left;
    for (int i = 0; i < 4; ++i) {
        const float y = 231.0f + 97.0f * float(i);
        const Rect row = box(483.0f, y, 1052.0f, y + 86.0f);
        Ui::BareLook look;
        if (ui.bare_button(std::string(kNewCampaign) + "/level" + std::to_string(i + 1), row, kNames[i], Opts{}, &look)) chosen = i;
        const bool lit = chosen == i;
        ui.fill(row, theme::Rgb{14, 32, 66});
        ui.fill(Rect{row.x0 + 1, row.y0 + 1, row.x1 - 1, row.y1 - 1}, lit ? theme::Rgb{6, 34, 84} : look.hover > 0.5f ? theme::Rgb{3, 16, 40} : theme::Rgb{0, 1, 6});
        const Rect hex = box(512.0f, y + 19.0f, 554.0f, y + 67.0f);
        const int cx = (hex.x0 + hex.x1) / 2, cy = (hex.y0 + hex.y1) / 2;
        hexagon(ui, cx, cy, 24.0f * hk, lit ? theme::Rgb{90, 180, 255} : theme::Rgb{38, 62, 142}, 255);
        hexagon(ui, cx, cy, 21.0f * hk, lit ? theme::Rgb{30, 110, 220} : theme::Rgb{4, 8, 40}, 255);
        const theme::Rgb name = lit ? theme::Rgb{235, 250, 255} : theme::Rgb{150, 190, 225};
        const theme::Rgb note{62, 118, 158};
        retail_text(ui, rg, box(577.0f, y + 19.0f, 1040.0f, y + 43.0f), kNames[i], "CampaignPanelItemTitle", false, &name, &left);
        retail_text(ui, rg, box(578.0f, y + 41.0f, 1044.0f, y + 60.0f),
                    words("@UI/Difficulty0" + std::to_string(i + 1) + "CampaignDescription", ""), "CampaignPanelLastMissionDescription", false, &note, &left);
        ui.focus_outline(row, look.focused);
    }
    Opts ok;
    ok.enabled = chosen >= 0;
    ok.why_disabled = "Choose a difficulty first.";
    const bool go = ui.button(std::string(kNewCampaign) + "/ok", box(564.0f, 630.0f, 762.0f, 671.0f), "OK", ButtonKind::Primary, ok) && chosen >= 0;
    const bool cancel = ui.button(std::string(kNewCampaign) + "/cancel", box(774.0f, 630.0f, 972.0f, 671.0f), "CANCEL", ButtonKind::Normal, Opts{});
    ui.modal_end();
    if (!go && !cancel) return;
    ui.close_modal();
    if (!go) return;
    ui.state().num["campaign/new_level"] = chosen + 1;
    if (!new_campaign_asks_old() && (missions_won(ctx) > 0 || !ctx.left_game().empty() || !ctx.campaign_room().empty())) ui.open_modal(kNewCampaignAsk);
    else start_new_campaign(ctx, chosen + 1);
}

void more_menu(Ui& ui, ShellCtx& ctx, RetailGlue& rg, Rect r, float hk, const campaign::MissionInfo* first) {
    const auto at = [hk](float v) { return int(std::lround(v * hk)); };
    struct Entry {
        const char* id;
        const char* key;
        bool enabled;
    };
    static constexpr Entry kEntries[] = {{"NEW CAMPAIGN", "@UI/CampaignPanelNewCampaign_Control", true},
                                         {"LOAD SAVED GAME", "@UI/CampaignPanelLoad_Control", true},
                                         {"WATCH CINEMATIC", "@UI/CampaignPanelWatchMovie_Control", false},
                                         {"STORY SO FAR", "@UI/CampaignPanelWatchStorySoFar_Control", false},
                                         {"MISSION ARCHIVES", "@UI/BattleReportPanelTitle", true}};
    const std::string menu = "campaign/more";
    const bool open = ui.state().modal == menu;
    const int row_h = ui.touch_row(at(21.0f));
    const Rect box{r.x0 - at(4.0f), r.y1 + at(5.0f), r.x1 + at(2.0f), r.y1 + at(15.0f) + row_h * int(std::size(kEntries))};
    const bool in_menu = open && ui.modal_begin_bare(menu, box, "MORE");
    std::string label = rg.text("@UI/CampaignPanel/More");
    if (label.empty() || label[0] == '@') label = "MORE";
    Ui::BareLook face;
    Opts o;
    o.hint = "New campaign, saved games, mission archives.";
    if (ui.bare_button("campaign/missions", r, label, o, &face)) {
        if (open) ui.close_modal();
        else ui.open_modal(menu);
    }
    more_face(ui, rg, r, hk, upper_text(label), face.hover);
    ui.focus_outline(r, face.focused);
    if (!in_menu) return;
    ui.fill(box, theme::Rgb{4, 14, 30}, 240);
    const theme::Rgb line{40, 110, 180};
    const int t = std::max(1, at(1.5f));
    ui.fill(Rect{box.x0, box.y0, box.x1, box.y0 + t}, line);
    ui.fill(Rect{box.x0, box.y1 - t, box.x1, box.y1}, line);
    ui.fill(Rect{box.x0, box.y0, box.x0 + t, box.y1}, line);
    ui.fill(Rect{box.x1 - t, box.y0, box.x1, box.y1}, line);
    int picked = -1;
    int y = box.y0 + at(5.0f);
    for (int i = 0; i < int(std::size(kEntries)); ++i, y += row_h) {
        const Entry& e = kEntries[i];
        const Rect row{box.x0 + at(3.0f), y, box.x1 - at(3.0f), y + row_h};
        Opts item;
        item.enabled = e.enabled;
        item.why_disabled = "The cinematics are not part of this client yet.";
        Ui::BareLook bl;
        const std::string id = std::string("campaign/missions/") + e.id;
        if (ui.bare_button(id, row, e.id, item, &bl) && e.enabled) picked = i;
        if (bl.hover > 0.5f || bl.focused) ui.fill(row, theme::Rgb{20, 70, 130}, 140);
        std::string text = rg.text(e.key);
        if (text.empty() || text[0] == '@') text = e.id;
        const theme::Rgb ink = !e.enabled ? theme::Rgb{60, 90, 120} : bl.hover > 0.5f ? theme::Rgb{235, 250, 255} : theme::Rgb{82, 168, 220};
        retail_text(ui, rg, Rect{row.x0 + at(7.0f), row.y0, row.x1, row.y1}, upper_text(text), "CampaignPanelItemTitle", false, &ink);
    }
    ui.modal_end();
    if (picked < 0) return;
    ui.close_modal();
    if (picked == 1) {
        ctx.router.follow("Load Game");
        return;
    }
    if (picked == 0 && !new_campaign_old()) {
        ui.open_modal(kNewCampaign);
        return;
    }
    if (picked == 0 && first) ctx.pick_mission(first->id);
    ctx.router.follow("select mission");
}

}

bool screen_campaign_hub(Ui& ui, ShellCtx& ctx) {
    chrome(ui, ctx, "", kChromeFrame | kChromePlate);
    RetailGlue* rg = ctx.retail();
    const RetailGlue::Scene* s = rg ? rg->scene("ScreenSingle/ScreenSingle", ui.view_w(), ui.view_h()) : nullptr;
    if (!s) return false;
    subnav_row(ui, *rg);
    const std::vector<std::string>& titles = ctx.campaign_titles();
    const std::vector<campaign::CampaignFlow>& flows = ctx.campaign_flows();
    static const char* const kSlots[4] = {"FloatingContainer_Liberty", "FloatingContainer_Swarm", "FloatingContainer_Void", "FloatingContainer_Nova"};
    static const char* const kEpisode[4] = {"@UI/EpisodeNumberLiberty", "@UI/EpisodeNumberSwarm", "@UI/EpisodeNumberVoid", "@UI/MissionPackNova"};
    const float k = s->scale();
    int hovered = -1;
    for (int i = 0; i < 4; ++i) {
        const int box = rg->find(*s, kSlots[i]);
        if (box < 0) continue;
        const Rect br = px_of(rg->px_rect(*s, box));
        const int cx = (br.x0 + br.x1) / 2;
        // A column opens only when its campaign's data is in the install: the flow whose package matches the
        // column's layout frame suffix, with the campaign and story packages and its mission maps.
        static const bool installed_old = std::getenv("OMC_CAMPAIGN_INSTALLED_OLD") != nullptr;
        int fi = i;
        if (!installed_old) {
            std::string want = kSlots[i];
            want = want.substr(want.rfind('_') + 1);
            for (char& c : want) c = char(std::tolower(static_cast<unsigned char>(c)));
            fi = -1;
            for (std::size_t j = 0; j < flows.size(); ++j)
                if (flows[j].title_stem == want) fi = int(j);
        }
        const bool has = fi >= 0 && std::size_t(fi) < flows.size() && std::size_t(fi) < titles.size() && (installed_old || flows[std::size_t(fi)].installed);
        static const bool pack_old = std::getenv("OMC_NOVA_PACK_OLD") != nullptr;
        std::string pack_name, pack_status;
        if (!has && i == 3 && !pack_old) pack_name = rg->text("@Bundle/ShortName/NovaCovertOpsBundle");
        if (!has && (i == 3 ? !pack_old : !installed_old)) pack_status = "NOT AVAILABLE";
        const Rect hit{cx - int(std::lround(175.0f * k)), int(std::lround(100.0f * k)), cx + int(std::lround(175.0f * k)), int(std::lround(1100.0f * k))};
        if (!pack_status.empty())
            ui.publish_region("campaign/hub/" + std::to_string(i) + "/status", Rect{cx - int(std::lround(175.0f * k)), int(std::lround(223.5f * k)), cx + int(std::lround(175.0f * k)), int(std::lround(251.5f * k))}, pack_status);
        const std::string counted = has ? hub_progress(ctx, flows[std::size_t(fi)]) : std::string();
        if (has)
            ui.publish_region("campaign/hub/" + std::to_string(i) + "/progress", Rect{cx - int(std::lround(175.0f * k)), int(std::lround(223.5f * k)), cx + int(std::lround(175.0f * k)), int(std::lround(251.5f * k))}, counted);
        Opts o;
        o.enabled = has;
        o.hint = has ? "Open this campaign." : "This campaign is not in the game data.";
        Ui::BareLook bl;
        if (ui.bare_button("campaign/hub/" + std::to_string(i), hit, has ? titles[std::size_t(fi)] : (pack_name.empty() ? std::string("Not available") : pack_name), o, &bl) && has) {
            ctx.select_campaign(fi);
            ctx.set_campaign_view(1);
        }
        ui.focus_outline(hit, bl.focused);
        if (bl.hover > 0.5f) hovered = i;
        if (std::vector<std::uint8_t>* out = ui.canvas()) {
            std::string title = has ? upper_text(titles[std::size_t(fi)]) : std::string();
            const std::string keyed = rg->text(std::string("@UI/") + (i == 0 ? "WingsOfLiberty" : i == 1 ? "HeartOfTheSwarm" : i == 2 ? "LegacyOfTheVoid" : "NovaCovertOps"));
            if (!keyed.empty() && keyed[0] != '@') title = keyed;
            if (!has && title.empty()) title = i == 3 ? upper_text(rg->text("@UI/NovaCovertOps")) : std::string();
            if (!has && i == 3 && !pack_name.empty() && (title.empty() || title[0] == '@')) title = upper_text(pack_name);
            if (title.empty() || title[0] == '@') title = i == 3 ? "NOT AVAILABLE" : "CAMPAIGN";
            std::string episode = rg->text(kEpisode[i]);
            if (episode.empty() || episode[0] == '@') episode = i == 0 ? "EPISODE I" : i == 1 ? "EPISODE II" : i == 2 ? "EPISODE III" : "MISSION PACKS";
            std::string progress;
            if (has) {
                progress = counted;
            } else {
                progress = "Not in the game data";
                if (!pack_status.empty()) progress = pack_status;
            }
            ui::FrameLook look;
            look.hover = bl.hover;
            rg->paint_template_at("CampaignSelectionPanel/CampaignFloatingContainerTemplate", ui::Rect{float(br.x0), float(br.y0), float(br.w()), float(br.h())}, *out,
                                  ui.view_w(), ui.view_h(), {}, look,
                                  [](const ui::SolvedFrame& f) {
                                      return f.name == "PurchaseText" || f.name == "Title" || f.name == "ProgressText" || f.name == "EpisodeNumber";
                                  });
            const int half = int(std::lround(190.0f * k));
            const auto line = [&](float centre_u, const std::string& text, const char* style) {
                const int cy = int(std::lround(centre_u * k)), hh = int(std::lround(14.0f * k));
                const std::string shown = rg->style(style).uppercase ? upper_text(text) : text;
                const int tw = int(std::lround(rg->text_width(shown, style, k)));
                const int x0 = std::max(cx - half, cx - tw / 2 - 2), x1 = std::min(cx + half, cx + tw / 2 + 4);
                rg->draw_label(*out, ui.view_w(), ui.view_h(), x0, cy - hh, x1, cy + hh, text, style, k, look, 1.0f);
            };
            line(172.0f, episode, "Campaign_FloatingEpisode");
            line(200.0f, title, "Campaign_FloatingTitle");
            line(237.5f, progress, "Campaign_FloatingProgress");
        }
    }
    ctx.set_campaign_hover(hovered);
    if (ui.escape_pending() && ui.state().modal.empty()) {
        ui.use_escape();
        ctx.router.cancel();
    }
    toasts(ui, ctx);
    return true;
}

bool screen_campaign_page(Ui& ui, ShellCtx& ctx) {
    chrome(ui, ctx, "", kChromeFrame | kChromePlate);
    RetailGlue* rg = ctx.retail();
    const RetailGlue::Scene* page = rg ? rg->scene("ScreenSingle/ScreenSingle", ui.view_w(), ui.view_h(), {"CampaignPanel"}) : nullptr;
    const std::vector<campaign::CampaignFlow>& flows = ctx.campaign_flows();
    const int sel = ctx.selected_campaign();
    if (!page || sel < 0 || std::size_t(sel) >= flows.size()) {
        ctx.set_campaign_view(0);
        return false;
    }
    subnav_row(ui, *rg);
    const campaign::CampaignFlow& flow = flows[std::size_t(sel)];
    const std::string title = std::size_t(sel) < ctx.campaign_titles().size() ? ctx.campaign_titles()[std::size_t(sel)] : std::string("Campaign");
    const float k = page->scale();
    const float hk = RetailGlue::tall(ui.view_w(), ui.view_h()) / 864.0f;

    int total = 0, done = 0;
    const campaign::MissionInfo* next = nullptr;
    const campaign::MissionInfo* first = nullptr;
    for (const campaign::MissionInfo& m : flow.missions) {
        if (!m.mission || m.map_path.empty()) continue;
        ++total;
        if (!first) first = &m;
        if (ctx.mission_done(m.id)) ++done;
        else if (!next && ctx.mission_open(m.id)) next = &m;
    }
    const campaign::MissionInfo* shown = next ? next : first;
    if (shown && (!ctx.picked_mission() || ctx.picked_mission()->id != shown->id)) ctx.pick_mission(shown->id);

    if (back_to_hub(ui, ctx, *rg, *page) || (ui.escape_pending() && ui.state().modal.empty())) {
        ui.use_escape();
        ctx.set_campaign_view(0);
        return true;
    }

    const auto at = [&](float px864) { return int(std::lround(px864 * hk)); };
    int side = 0;
    if (const PageBox box = page_box(ui.view_w(), ui.view_h()); box.x || box.y) {
        const std::uint32_t w = std::uint32_t(std::lround(float(ui.view_h()) * 16.0f / 9.0f));
        const int from = rg->find(*page, "ContentBG");
        const float x = from >= 0 ? rg->px_rect(*page, from).x : 0.0f;
        const RetailGlue::Scene* even = from >= 0 ? rg->scene("ScreenSingle/ScreenSingle", w, ui.view_h(), {"CampaignPanel"}) : nullptr;
        if (const int to = even ? rg->find(*even, "ContentBG") : -1; to >= 0) side = int(std::lround(x - rg->px_rect(*even, to).x));
        page = rg->scene("ScreenSingle/ScreenSingle", ui.view_w(), ui.view_h(), {"CampaignPanel"});
        if (!page) return false;
    }
    const int left = side + at(327.0f);
    const campaign::CampaignShown* told = ctx.campaign_shown(flow.name);
    const IconAtlas::Icon* told_image = told && !told->image.empty() ? ctx.data_image(told->image) : nullptr;
    const std::string heading = upper_text(title) + ((total > 0 && done == total) || (told && told->finished) ? " COMPLETED!" : std::string());
    std::string body = rg->text("@UI/" + text_key_of(title) + "Description");
    if (body.empty() || body[0] == '@') body = shown ? shown->summary : std::string();
    const Rect pr = px_of(rg->px_rect(*page, rg->find(*page, "MapPreviewIcon")));
    const Rect panel = px_of(rg->px_rect(*page, rg->find(*page, "ContentBG")));
    ui.publish_region("campaign/panel", panel);
    ui.publish_region("campaign/preview", pr, told_image ? told->image : shown ? shown->loading_image : std::string());
    const int pw = at(195.0f), ph = at(130.0f);
    const Rect pic{(pr.x0 + pr.x1 - pw) / 2, (pr.y0 + pr.y1 - ph) / 2, (pr.x0 + pr.x1 + pw) / 2, (pr.y0 + pr.y1 + ph) / 2};

    const Rect pattern = page_art_old() ? Rect{} : pattern_rect(*rg, *page, panel, hk);
    if (!pattern.empty()) ui.publish_region("campaign/pattern", pattern);
    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        const auto look = [](const std::string&) { return ui::FrameLook{}; };
        for (const char* n : {"ContentBGBlur", "ContentBG"}) {
            const int i = rg->find(*page, n);
            if (i >= 0) rg->paint(*page, *out, ui.view_w(), ui.view_h(), look, nullptr, i);
        }
        blit_art(ui, *rg, pattern, "@UI/SC2_UI_Battlenet_Glue_Campaign_PanelBg_Mask", ui::SliceKind::Stretch, k, theme::Rgb{255, 255, 255},
                 details_old() ? 0.07f : kPatternAlpha, true);
        ctx.campaign_hero_front(*out, ui.view_w(), ui.view_h());
        if (!page_art_old()) chrome_chat_front(ui, ctx);
        for (const char* n : {"BorderTop", "BorderBottom"}) {
            const int i = rg->find(*page, n);
            if (i >= 0) rg->paint(*page, *out, ui.view_w(), ui.view_h(), look, nullptr, i);
        }
        if (const int i = rg->find(*page, "PulseImage", "Background"); i >= 0) rg->paint(*page, *out, ui.view_w(), ui.view_h(), look, nullptr, i);
        const int tl = rg->find(*page, "CampaignTitleLabel");
        if (tl >= 0) {
            const Rect r = px_of(rg->px_rect(*page, tl));
            rg->draw_label(*out, ui.view_w(), ui.view_h(), r.x0, r.y0, r.x0 + at(800.0f), r.y1, upper_text(title), "Campaign_Title", k, ui::FrameLook{}, 1.0f);
        }
    }
    ui.image(pic, told_image ? told_image : shown ? ctx.data_image(shown->loading_image) : nullptr, draw::Fit::Contain, "");
    const std::string miss = "MISSIONS COMPLETED: " + std::to_string(done);
    const std::string diff = std::string("DIFFICULTY: ") + upper_text(kLevels[std::max(0, std::min(3, ctx.campaign_difficulty() - 1))]);
    if (page_art_old()) {
        if (std::vector<std::uint8_t>* out = ui.canvas())
            rg->draw_label(*out, ui.view_w(), ui.view_h(), left, at(326.0f), left + at(480.0f), at(344.0f), heading, "GlueLabel", k, ui::FrameLook{}, 1.0f);
        text_block(ui, Rect{left, at(354.0f), left + at(490.0f), at(470.0f)}, body, v2::kSmall, v2::kTextBody, at(15.0f));
        ui.text(Rect{left, at(476.0f), left + at(300.0f), at(494.0f)}, miss, v2::kSmall, v2::kTextHi);
        ui.text(Rect{left, at(504.0f), left + at(300.0f), at(522.0f)}, diff, v2::kSmall, v2::kTextHi);
    } else {
        const Align left_side = Align::Left;
        retail_text(ui, *rg, Rect{left, at(322.0f), left + at(540.0f), at(348.0f)}, upper_text(heading), "BattlenetTopNav", false, nullptr, &left_side);
        retail_text(ui, *rg, Rect{left, at(355.0f), left + at(496.0f), at(466.0f)}, plain_text(body), "CampaignPanelLastMissionDescription", true);
        retail_text(ui, *rg, Rect{left, at(476.0f), left + at(360.0f), at(494.0f)}, miss, "CampaignPanelItemTitle", false);
        retail_text(ui, *rg, Rect{left, at(504.0f), left + at(360.0f), at(522.0f)}, diff, "CampaignPanelItemTitle", false);
    }

    Opts c;
    c.trigger = "select mission";
    c.enabled = next != nullptr;
    c.why_disabled = "Every mission of this campaign is done. Pick one from the list.";
    c.hint = "Choose the difficulty and start the next mission.";
    const Rect cont{side + at(85.0f), at(559.0f), side + at(286.0f), at(601.0f)};
    const bool left_open = !mission_archive_old() && !ctx.left_game().empty();
    const bool resume = left_open || (!mission_archive_old() && (done > 0 || !new_campaign_old()) && !ctx.campaign_room().empty());
    const bool fresh = !new_campaign_old() && !mission_archive_old() && done == 0 && !resume;
    const std::string cont_label = rg->text(fresh ? "@UI/CampaignPanelNewCampaign_Control" : "@UI/CampaignPanelContinue_Control");
    if (!mission_archive_old()) {
        c.enabled = shown != nullptr;
        c.trigger = resume ? "Continue to story" : "select mission";
        c.hint = left_open ? "Go on where the game was left." : resume ? "Back to the room between missions." : fresh ? "Choose the difficulty and begin." : "Go on with the campaign.";
        if (fresh) c.trigger = "Continue to story";
    }
    if (ui.button("campaign/continue", cont, cont_label.empty() || cont_label[0] == '@' ? "CONTINUE" : cont_label, ButtonKind::Primary, c) && c.enabled) {
        if (fresh) ui.open_modal(kNewCampaign);
        else if (left_open && ctx.continue_left_game()) c.trigger.clear();
        else if (!resume || !ctx.continue_to_room()) ctx.router.follow("select mission");
    }
    Opts ch;
    ch.enabled = false;
    ch.why_disabled = "The challenges are not part of this client yet.";
    ui.button("campaign/challenges", Rect{side + at(298.0f), at(559.0f), side + at(495.0f), at(601.0f)}, "CHALLENGES", ButtonKind::Normal, ch);
    const Rect more_r{side + at(508.0f), at(559.0f), side + at(708.0f), at(598.0f)};
    if (mission_archive_old()) {
        Opts more;
        more.hint = "Pick any open mission from the list.";
        int more_value = 0;
        ui.dropdown("campaign/missions", more_r, {"MORE", "MISSION LIST"}, more_value, more);
        if (more_value == 1) ctx.set_campaign_view(2);
    } else {
        more_menu(ui, ctx, *rg, more_r, hk, first);
        new_campaign_dialog(ui, ctx, *rg, hk);
        new_campaign_question(ui, ctx);
    }
    toasts(ui, ctx);
    return true;
}

bool screen_campaign_difficulty(Ui& ui, ShellCtx& ctx) {
    if (!mission_archive_old() && screen_mission_archive(ui, ctx)) return true;
    if (!mission_panel_old()) return screen_mission_panel(ui, ctx);
    const campaign::MissionInfo* m = ctx.picked_mission();
    if (!m) return false;
    chrome(ui, ctx, "MISSION", kChromeBack | kChromePlate, "ESC Back");
    const Rect side = ui.at(kBriefing);
    ui.panel(side);
    const Rect body = mission_header(ui, ctx, side, *m, "difficulty/mission_image", ui.px(1000.0f));
    text_block(ui, body, m->summary, v2::kBody, v2::kTextBody, ui.px(30.0f));

    const Rect panel = ui.at(kLevelPanel);
    ui.panel(panel, "Difficulty");
    int d = ctx.campaign_difficulty() - 1;
    const int pad = ui.px(24.0f);
    for (int i = 0; i < 4; ++i) {
        const Rect r{panel.x0 + pad, panel.y0 + ui.px(72.0f + 72.0f * float(i)), panel.x1 - pad, panel.y0 + ui.px(136.0f + 72.0f * float(i))};
        if (ui.item("difficulty/level" + std::to_string(i + 1), r, i == d, kLevels[i])) d = i;
    }
    ctx.set_campaign_difficulty(d + 1);
    Opts s;
    s.trigger = "Play / Start Mission";
    s.hint = "Load the mission.";
    const Rect start{panel.x0 + pad, panel.y1 - pad - ui.px(64.0f), panel.x1 - pad, panel.y1 - pad};
    if (ui.button("difficulty/start", start, "Start mission", ButtonKind::Primary, s) && !ctx.start_mission("Play / Start Mission"))
        ctx.fx.toast("The mission could not be started.", true);
    Opts c;
    c.trigger = "CancelButton";
    const Rect cancel{panel.x0 + pad, start.y0 - ui.px(80.0f), panel.x1 - pad, start.y0 - ui.px(16.0f)};
    if (ui.button("difficulty/cancel", cancel, "Back to the missions", ButtonKind::Normal, c)) ctx.router.follow("CancelButton");
    toasts(ui, ctx);
    return true;
}

}
