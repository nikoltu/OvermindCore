#include "omc/app/shell_screens.hpp"

#include <algorithm>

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

bool screen_campaign(Ui& ui, ShellCtx& ctx) {
    if (campaign::mission_catalog_old()) return screen_campaign_card(ui, ctx);
    chrome(ui, ctx, "CAMPAIGN", kChromeBack | kChromePlate, "ESC Back");
    const std::vector<campaign::CampaignFlow>& flows = ctx.campaign_flows();
    const std::vector<std::string>& titles = ctx.campaign_titles();

    const Rect left = ui.at(kCampaigns);
    ui.panel(left, "Campaigns");
    if (titles.empty())
        ui.text(Rect{left.x0 + ui.px(24.0f), left.y0 + ui.px(72.0f), left.x1 - ui.px(24.0f), left.y0 + ui.px(104.0f)}, "No campaign found in the game data.",
                v2::kBody, v2::kTextMuted);
    for (std::size_t i = 0; i < titles.size() && i < 8; ++i) {
        const Rect r{left.x0 + ui.px(16.0f), left.y0 + ui.px(64.0f + 64.0f * float(i)), left.x1 - ui.px(16.0f), left.y0 + ui.px(120.0f + 64.0f * float(i))};
        const bool has = i < flows.size() && !playable(flows[i]).empty();
        Opts o;
        if (!has) o.tag = "SOON";
        if (ui.item("campaign/pick" + std::to_string(i), r, int(i) == ctx.selected_campaign(), titles[i], o)) ctx.select_campaign(int(i));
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
        const Ui::Range rg = ui.list("campaign/missions", vp, int(missions.size()), ui.px(52.0f), ui.px(48.0f), 1, moved);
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

bool screen_campaign_difficulty(Ui& ui, ShellCtx& ctx) {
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
