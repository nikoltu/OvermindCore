#include "omc/app/setting_trouble.hpp"
#include "omc/app/shell_screens.hpp"
#include "omc/app/shell_scene_lease.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <map>
#include <utility>

#include "omc/app/player_profile.hpp"
#include "omc/app/portrait_catalog.hpp"
#include "omc/app/shell_retail.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;

bool profile_old() {
    static const bool old = std::getenv("OMC_PROFILE_OLD") != nullptr;
    return old;
}

namespace {

std::string with_progress(const ShellCtx& ctx, const AchievementDef& d) {
    const std::string progress = award_progress(ctx.settings, d);
    return progress.empty() ? d.description : d.description + " (" + progress + ")";
}

layout::R rp(float x, float y, float w, float h) {
    constexpr float k = 2136.0f / 1538.0f;
    return layout::R{x * k, (y - 31.0f) * k, w * k, h * k};
}

Rect glue_rect(const ui::Rect& r) {
    return Rect{int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h))};
}

ui::Rect to_ui(const Rect& r) { return ui::Rect{float(r.x0), float(r.y0), float(r.w()), float(r.h())}; }

const theme::Rgb kBlue{70, 150, 230};
const theme::Rgb kPale{140, 200, 255};
const theme::Rgb kLine{22, 90, 160};

void line(Ui& ui, const Rect& r) { ui.fill(r, kLine, 255); }

bool art_off(const char* name) { return std::getenv(name) != nullptr; }
bool banner_old() { return art_off("OMC_PROFILE_BANNER_OLD"); }
bool tint_old() { return art_off("OMC_PROFILE_TINT_OLD"); }
bool chevron_old() { return art_off("OMC_PROFILE_CHEVRON_OLD"); }
bool ach_art_old() { return art_off("OMC_ACH_ART_OLD"); }
bool ladder_art_old() { return art_off("OMC_LADDER_ART_OLD"); }
bool summary_art_old() { return art_off("OMC_PROFILE_SUMMARY_ART_OLD"); }
bool frame_old() { return art_off("OMC_PROFILE_FRAME_OLD"); }
bool stats_old() { return art_off("OMC_PROFILE_STATS_OLD"); }

const theme::Rgb kNavy{8, 15, 30};
const theme::Rgb kNavyEdge{22, 58, 108};

void navy_panel(Ui& ui, const Rect& r, const char* id = "") {
    if (*id) ui.publish_region(id, r);
    if (tint_old()) {
        ui.panel(r, "");
        return;
    }
    ui.fill(r, kNavy, 255);
    ui.edge(r, kNavyEdge, 1.0f);
}

const IconAtlas::Icon* turned(const IconAtlas::Icon* src, int quarter_turns, std::map<std::pair<const IconAtlas::Icon*, int>, IconAtlas::Icon>& cache) {
    if (!src || !src->ok()) return nullptr;
    quarter_turns &= 3;
    if (quarter_turns == 0) return src;
    const auto key = std::make_pair(src, quarter_turns);
    auto it = cache.find(key);
    if (it != cache.end()) return &it->second;
    IconAtlas::Icon out;
    const bool swap = quarter_turns & 1;
    out.w = swap ? src->h : src->w;
    out.h = swap ? src->w : src->h;
    out.rgba.assign(std::size_t(out.w) * out.h * 4, 0);
    for (std::uint32_t y = 0; y < src->h; ++y)
        for (std::uint32_t x = 0; x < src->w; ++x) {
            std::uint32_t dx = x, dy = y;
            if (quarter_turns == 1) {
                dx = src->h - 1 - y;
                dy = x;
            } else if (quarter_turns == 2) {
                dx = src->w - 1 - x;
                dy = src->h - 1 - y;
            } else {
                dx = y;
                dy = src->w - 1 - x;
            }
            std::copy_n(&src->rgba[(std::size_t(y) * src->w + x) * 4], 4, &out.rgba[(std::size_t(dy) * out.w + dx) * 4]);
        }
    return &cache.emplace(key, std::move(out)).first->second;
}

const IconAtlas::Icon* turned_glue(ShellCtx& ctx, const char* ref, int quarter_turns) {
    static std::map<std::pair<const IconAtlas::Icon*, int>, IconAtlas::Icon> cache;
    return turned(ctx.glue_image(ref), quarter_turns, cache);
}

const IconAtlas::Icon* achievement_icon(ShellCtx& ctx, const AchievementDef& d) {
    const IconAtlas::Icon* ic = ctx.achievement_image(d.icon);
    return ic && ic->ok() ? ic : nullptr;
}

const IconAtlas::Icon* medal_icon(ShellCtx& ctx, const std::string& key, bool earned) {
    const char* campaign = key == "LibertyCampaign" ? "WoL" : key == "SwarmCampaign" ? "HotS" : key == "VoidCampaign" ? "LotV" : nullptr;
    if (campaign) return ctx.glue_image(std::string("@UI/SC2_UI_UserProfile_Campaign_Icon_") + campaign + (earned ? "_Normal" : "_Empty"));
    return ctx.data_image("Assets/Textures/ui_achievement.dds");
}

void template_at(Ui& ui, ShellCtx& ctx, const char* tpl, const Rect& r, const std::string& label, const ui::FrameLook& look) {
    RetailGlue* rg = ctx.retail();
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!rg || !out) return;
    std::vector<std::pair<std::string, std::string>> texts;
    if (!label.empty()) {
        texts.emplace_back("Label", label);
        texts.emplace_back("TitleLabel", label);
        texts.emplace_back("LabelShadow", label);
    }
    rg->paint_template_at(tpl, to_ui(r), *out, ui.view_w(), ui.view_h(), texts, look);
}

bool tab_button(Ui& ui, ShellCtx& ctx, const std::string& id, const char* tpl, const Rect& r, const std::string& label, bool selected, const std::string& hint) {
    if (!undrawn_answers_old() && !(ctx.retail() && ctx.retail()->has_template(tpl))) return false;
    Opts o;
    o.hint = hint;
    Ui::BareLook bl;
    const bool hit = ui.bare_button(id, r, label, o, &bl);
    ui::FrameLook lk;
    lk.hover = bl.hover;
    lk.pressed = bl.pressed;
    lk.toggled = selected ? 1.0f : 0.0f;
    template_at(ui, ctx, tpl, r, label, lk);
    ui.focus_outline(r, bl.focused);
    return hit;
}

std::string season_title() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    return std::to_string(tm.tm_year + 1900) + " SEASON " + std::to_string(tm.tm_mon / 3 + 1);
}

std::string ago(long long when) {
    const long long d = std::max<long long>(0, std::time(nullptr) - when);
    const auto unit = [](long long n, const char* w) { return std::to_string(n) + " " + w + (n == 1 ? "" : "s"); };
    if (d < 60) return "just now";
    if (d < 3600) return unit(d / 60, "minute");
    if (d < 86400) return unit(d / 3600, "hour");
    if (d < 86400 * 30) return unit(d / 86400, "day");
    if (d < 86400LL * 365) return unit(d / (86400LL * 30), "month");
    return unit(d / (86400LL * 365), "year");
}

struct Entry {
    std::string label;
    int page = 0;
    std::string key;
    bool arrow = false;
    bool sub = false;
};

void dialog_border(Ui& ui, ShellCtx& ctx, const Rect& win) {
    RetailGlue* rg = ctx.retail();
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!rg || !out || win.w() <= 0 || win.h() <= 0) return;
    const RetailGlue::Scene* base = rg->scene("LoadGameDialog/LoadGameDialog", ui.view_w(), ui.view_h());
    if (!base) return;
    const SceneLease lease(base);
    RetailGlue::Scene& s = lease.scene();
    const int bf = rg->find(s, "BackgroundFrame");
    if (bf < 0) return;
    s.props[std::size_t(bf)].hidden = false;
    int d = s.frames[std::size_t(bf)].depth;
    for (std::size_t a = std::size_t(bf); a-- > 0 && d > 0;)
        if (s.frames[a].depth < d) {
            s.props[a].hidden = false;
            d = s.frames[a].depth;
        }
    const float k = s.scale();
    const ui::Rect root = s.frames[std::size_t(bf)].rect;
    const ui::Rect t{float(win.x0) / k, float(win.y0) / k, float(win.w()) / k, float(win.h()) / k};
    const auto map = [](float v, float r0, float rw, float t0, float tw) {
        const float lo = v - r0, hi = r0 + rw - v;
        return lo <= hi ? t0 + lo : t0 + tw - hi;
    };
    for (std::size_t j = std::size_t(bf); j < s.frames.size(); ++j) {
        if (j > std::size_t(bf) && s.frames[j].depth <= s.frames[std::size_t(bf)].depth) break;
        ui::Rect& r = s.frames[j].rect;
        const float x0 = map(r.x, root.x, root.w, t.x, t.w), x1 = map(r.x + r.w, root.x, root.w, t.x, t.w);
        const float y0 = map(r.y, root.y, root.h, t.y, t.h), y1 = map(r.y + r.h, root.y, root.h, t.y, t.h);
        r = ui::Rect{x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
    }
    rg->paint(s, *out, ui.view_w(), ui.view_h(), [](const std::string&) { return ui::FrameLook{}; },
              [](const ui::SolvedFrame& f) { return f.type == "BlurFrame" || f.type == "Label" || f.name == "BackgroundBlur"; }, bf);
}

void window_art(Ui& ui, ShellCtx& ctx, bool& close) {
    RetailGlue* rg = ctx.retail();
    if (!rg) return;
    const RetailGlue::Scene* s = rg->scene("ScreenUserProfile/ScreenUserProfile", ui.view_w(), ui.view_h());
    if (!s) return;
    const int window = rg->find(*s, "ExtendedExperienceBG");
    const int cl = rg->find(*s, "CloseButton");
    if (window < 0 || cl < 0) return;
    Opts o;
    o.hint = "Close the window (Esc).";
    o.trigger = "BackButton";
    Ui::BareLook bl;
    if (ui.bare_button("BackButton", glue_rect(rg->hit_rect(*s, cl)), "Close", o, &bl)) close = true;
    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        const auto skip = [](const ui::SolvedFrame& f) {
            return f.type == "BlurFrame" || f.name == "BackgroundBlur" || f.name == "LowImage" || f.name == "ScanlinesLeft" || f.name == "ScanlinesRight";
        };
        rg->paint(*s, *out, ui.view_w(), ui.view_h(), nullptr, skip, window);
        const int anchor = rg->find(*s, "AnchorFrame", "ExtendedExperienceBG");
        if (anchor >= 0) {
            const Rect a = glue_rect(rg->px_rect(*s, anchor));
            ui.fill(Rect{a.x0 + ui.px(rp(0, 0, 14, 0).w), a.y0 + ui.px(rp(0, 0, 0, 12).h), a.x1 - ui.px(rp(0, 0, 14, 0).w), a.y1 - ui.px(rp(0, 0, 0, 12).h)}, theme::Rgb{2, 8, 18}, 228);
        }
        if (!frame_old()) dialog_border(ui, ctx, ui.at(rp(208, 65, 1122, 717)));
        s = rg->scene("ScreenUserProfile/ScreenUserProfile", ui.view_w(), ui.view_h());
        if (!s) return;
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        rg->paint(*s, *out, ui.view_w(), ui.view_h(), [&lk](const std::string&) { return lk; }, skip, cl);
    }
    if (!frame_old()) ui.publish_region("profile/frame", ui.at(rp(208, 65, 1122, 717)));
    ui.publish_region("profile/window", glue_rect(rg->px_rect(*s, rg->find(*s, "AnchorFrame", "ExtendedExperienceBG"))), "PROFILE");
}

void header(Ui& ui, ShellCtx& ctx, bool& portrait_click) {
    UiState& st = ui.state();
    const Rect avatar = ui.at(rp(518, 108, 58, 58));
    const Rect strip = ui.at(rp(584, 108, 718, 57));
    std::string name = ctx.settings.get(ShellSettings::kProfileNameKey);
    const Rect name_r = ui.at(rp(594, 114, 330, 28));
    Opts no;
    no.hint = "Letters, digits, space and - _ . ; up to 24.";
    std::string typed = name;
    if (ui.text_field("profile/name", name_r, typed, 24, "PLAYER", no)) {
        std::string clean;
        for (char c : typed) {
            const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_' || c == '.';
            if (ok && !(clean.empty() && c == ' ') && clean.size() < 24) clean.push_back(c);
        }
        if (!ctx.settings.set_profile_name(clean)) ctx.fx.toast(setting_trouble(), true);
        name = clean;
    }
    const bool banner = !banner_old();
    ui.fill(strip, theme::Rgb{4, 14, 30}, 255);
    if (banner) {
        static const char* const kRace[4] = {"Terran", "Protoss", "Zerg", "Random"};
        const IconAtlas::Icon* art = ctx.glue_image(std::string("@UI/SC2_UI_UserProfile_HeaderRace_") + kRace[std::min(3, std::max(0, int(ctx.settings.profile_race())))]);
        if (art) ui.picture(strip, art, draw::Fit::Fill);
        const int fade = strip.w() * 2 / 5;
        for (int i = 0; i < fade; i += 2) {
            const float t = 1.0f - float(i) / float(fade);
            ui.fill(Rect{strip.x0 + i, strip.y0, std::min(strip.x1, strip.x0 + i + 2), strip.y1}, theme::Rgb{3, 8, 18}, std::uint8_t(215.0f * t));
        }
        ui.publish_region("profile/banner", strip);
    }
    ui.fill(Rect{strip.x0, strip.y0, strip.x1, strip.y0 + 1}, kLine, 255);
    ui.fill(Rect{strip.x0, strip.y1 - 1, strip.x1, strip.y1}, kLine, 255);
    const bool editing = st.edit_field == "profile/name";
    const theme::Type name_type = banner ? theme::Type{26, 0.0f, theme::Face::Standard} : v2::kH3;
    ui.text(name_r.inset(0), (name.empty() ? std::string("PLAYER") : name) + (editing && std::fmod(st.clock_ms, 1060.0f) < 530.0f ? "|" : ""), name_type, v2::kTextHi);
    if (editing || !banner) ui.edge(name_r, editing ? v2::kAccent : theme::Rgb{4, 14, 30}, 1.0f);
    const int total = ctx.settings.achievements_earned();
    int points = 0;
    for (const AchievementDef& d : ctx.achievements().all())
        if (ctx.settings.achievement_earned(d.id)) points += d.points;
    (void)total;
    const Rect pr = ui.at(rp(1120, 118, 170, 38));
    const theme::Type points_type = banner ? theme::Type{32, 0.06f, theme::Face::HeaderExtended} : v2::kStat;
    ui.text(pr, std::to_string(points), points_type, v2::kTextHi, Align::Right);
    if (const IconAtlas::Icon* ic = ctx.glue_image("@UI/SC2_UI_UserProfile_HeaderPoints_Total")) {
        const int w = ui.text_width(std::to_string(points), points_type), s = ui.px(rp(0, 0, 32, 0).w);
        ui.picture(Rect{pr.x1 - w - s - ui.px(rp(0, 0, 8, 0).w), pr.y0 + (pr.h() - s) / 2, pr.x1 - w - ui.px(rp(0, 0, 8, 0).w), pr.y0 + (pr.h() + s) / 2}, ic, draw::Fit::Contain);
    }

    Opts po;
    po.trigger = "PortraitButton";
    po.hint = "Choose the picture that stands for you.";
    if (ui.hotspot("PortraitButton", avatar, "Change portrait", po)) portrait_click = true;
    ui.portrait(avatar, ctx.player_portrait());
    ui.publish_region("profile/portrait_frame", avatar);
    ui.edge(avatar, kBlue, 1.0f);
}

std::vector<Entry> left_entries(ShellCtx& ctx, int group, const std::string& cat, std::string& title) {
    std::vector<Entry> out;
    if (group == 1) {
        title = "ACHIEVEMENTS";
        out.push_back({"Summary", 1, "", false, false});
        for (const AchievementCategory& t : ctx.achievements().top()) {
            out.push_back({t.name, 2, t.key, !t.sub.empty(), false});
            const bool open = cat == t.key || cat.compare(0, t.key.size() + 1, t.key + "/") == 0;
            if (open)
                for (const std::string& s : t.sub) out.push_back({ctx.achievements().category_name(s), 2, s, false, true});
        }
    } else if (group == 2) {
        title = "LADDERS";
        const char* const names[] = {"Ladder Summary", "Current Season", "Last Season", "Grandmaster", "Career Summary", "Race Report", "Map Report", "Placements", "Friends"};
        for (int i = 0; i < 9; ++i) out.push_back({names[i], 4 + (i ? 1 : 0), std::to_string(i), i >= 1 && i <= 3, false});
    } else {
        title = "PROFILE";
        out.push_back({"Profile Summary", 0, "", false, false});
        out.push_back({"Achievements", 1, "", true, false});
        out.push_back({"Match History", 3, "", false, false});
        out.push_back({"Ladders", 4, "", true, false});
        out.push_back({"Trophy Case", 6, "", false, false});
        out.push_back({"Reviews", 7, "", false, false});
    }
    return out;
}

}  // namespace

namespace {

std::vector<std::string> wrap(Ui& ui, const std::string& text, int width, theme::Type role, std::size_t max_lines) {
    std::vector<std::string> out;
    std::string cur, word;
    const auto push_word = [&]() {
        if (word.empty()) return;
        const std::string trial = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && ui.text_width(trial, role) > width) {
            out.push_back(cur);
            cur = word;
        } else cur = trial;
        word.clear();
    };
    for (char c : text) {
        if (c == ' ') push_word();
        else word.push_back(c);
    }
    push_word();
    if (!cur.empty()) out.push_back(cur);
    if (out.size() > max_lines) out.resize(max_lines);
    return out;
}

void text_lines(Ui& ui, const std::vector<std::string>& lines, const Rect& r, int lh, theme::Type role, theme::Rgb c) {
    for (std::size_t i = 0; i < lines.size(); ++i) ui.text(Rect{r.x0, r.y0 + int(i) * lh, r.x1, r.y0 + int(i + 1) * lh}, lines[i], role, c);
}

void value_row(Ui& ui, const Rect& r, const std::string& label, const std::string& value) {
    ui.text(Rect{r.x0 + ui.px(8.0f), r.y0, r.x1, r.y1}, label, v2::kSmall, kPale);
    ui.text(Rect{r.x0, r.y0, r.x1 - ui.px(8.0f), r.y1}, value, v2::kSmall, v2::kTextHi, Align::Right);
    line(ui, Rect{r.x0, r.y1 - 1, r.x1, r.y1});
}

std::string tabs_upper(std::string s) {
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

int race_matches(const std::vector<MatchRecord>& log, const std::string& race, bool wins_only) {
    int n = 0;
    for (const MatchRecord& m : log)
        if ((race.empty() || m.players.compare(0, race.size(), race) == 0) && (!wins_only || m.result == "Win")) ++n;
    return n;
}

void page_summary(Ui& ui, ShellCtx& ctx) {
    UiState& st = ui.state();
    const char* const kRaceName[4] = {"Terran", "Zerg", "Protoss", "Random"};
    static const LobbyRace kRaceCell[4] = {LobbyRace::Terran, LobbyRace::Zerg, LobbyRace::Protoss, LobbyRace::Random};
    int cell = 0;
    for (int i = 0; i < 4; ++i)
        if (kRaceCell[i] == ctx.settings.profile_race()) cell = i;
    navy_panel(ui, ui.at(rp(508, 183, 798, 330)), "profile/panel/season");
    const bool local = !stats_old();
    ui.text(ui.at(rp(520, 196, 340, 26)), local ? std::string("LOCAL RECORD") : season_title(), v2::kH3, v2::kTextHi);
    static const char* const kTabTpl[4] = {"StandardSmallButtonTemplates/StandardSmallTabButtonLeftTemplate", "StandardSmallButtonTemplates/StandardSmallTabButtonMiddleTemplate",
                                           "StandardSmallButtonTemplates/StandardSmallTabButtonMiddleTemplate", "StandardSmallButtonTemplates/StandardSmallTabButtonRightTemplate"};
    for (int i = 0; i < 4; ++i) {
        const Rect r = ui.at(rp(892.0f + 100.0f * float(i), 195, 101, 27));
        std::string up = kRaceName[i];
        for (char& c : up) c = char(std::toupper(static_cast<unsigned char>(c)));
        if (tab_button(ui, ctx, std::string("profile/race/") + kRaceName[i], kTabTpl[i], r, up, i == cell, "Show this race and prefer it in the setup.") && i != cell)
            if (!ctx.settings.set_profile_race(kRaceCell[i])) ctx.fx.toast(setting_trouble(), true);
    }
    template_at(ui, ctx, "LadderTemplates/LeagueIcon_Placement", ui.at(rp(528, 300, 120, 130)), "", ui::FrameLook{});
    int& mode = st.num["profile/mode"];
    if (local) ui.dropdown("profile/mode", ui.at(rp(681, 245, 293, 26)), {"All Matches", "1V1", "Team"}, mode);
    else ui.dropdown("profile/mode", ui.at(rp(681, 245, 293, 26)), {"1V1", "Team"}, mode);
    const std::vector<std::string> info = wrap(ui, local ? "Matches finished on this device, without campaign missions. League placement needs a connection." : "Must complete a series of Ranked matches to determine initial league placement.", ui.px(rp(0, 0, 285, 0).w), v2::kSmall, 3);
    text_lines(ui, info, ui.at(rp(681, 283, 295, 54)), ui.px(rp(0, 0, 0, 16).h), v2::kSmall, kPale);
    const std::string race = cell < 3 ? kRaceName[cell] : std::string();
    ui.text(ui.at(rp(1000, 249, 250, 20)), "ALL TIME", v2::kLabel, v2::kTextHi);
    if (local) {
        MatchFilter filter;
        filter.campaign = false;
        filter.mode = MatchFilter::Mode(std::max(0, std::min(2, mode)));
        const MatchStats shown = match_stats(match_history(ctx.settings).entries(), filter);
        const MatchStats career = match_stats(match_history(ctx.settings).entries(), MatchFilter{});
        const MatchTally& own = race.empty() ? shown.total : shown.race[race_index(race[0])];
        ui.text(ui.at(rp(681, 375, 250, 20)), race.empty() ? std::string("ALL RACES") : "PLAYED AS " + tabs_upper(race), v2::kLabel, v2::kTextHi);
        value_row(ui, ui.at(rp(681, 407, 293, 26)), "Games Played", std::to_string(own.played));
        value_row(ui, ui.at(rp(681, 437, 293, 26)), "Wins", std::to_string(own.wins));
        value_row(ui, ui.at(rp(681, 467, 293, 26)), "Win Rate", own.win_rate());
        ui.publish_region("profile/local_record", ui.at(rp(681, 407, 293, 86)), std::to_string(own.played) + "|" + std::to_string(own.wins) + "|" + own.win_rate());
        const int matches = ctx.settings.get_int(ShellSettings::kProfileMatchesKey, 0), wins = ctx.settings.get_int(ShellSettings::kProfileWinsKey, 0);
        value_row(ui, ui.at(rp(1000, 284, 293, 26)), "Total Career Games", std::to_string(std::max(matches, career.total.played)));
        value_row(ui, ui.at(rp(1000, 316, 293, 26)), "Total Career Wins", std::to_string(std::max(wins, career.total.wins)));
    } else {
        ui.text(ui.at(rp(681, 405, 250, 20)), "THIS SEASON", v2::kLabel, v2::kTextHi);
        const std::vector<MatchRecord> log = ctx.settings.match_log();
        value_row(ui, ui.at(rp(681, 437, 293, 26)), "Games Played", std::to_string(race_matches(log, race, false)));
        value_row(ui, ui.at(rp(681, 467, 293, 26)), (race.empty() ? std::string("Random") : race) + " Wins", std::to_string(race_matches(log, race, true)));
        value_row(ui, ui.at(rp(1000, 284, 293, 26)), "Total Career Games", std::to_string(ctx.settings.get_int(ShellSettings::kProfileMatchesKey, 0)));
        value_row(ui, ui.at(rp(1000, 316, 293, 26)), (race.empty() ? std::string("Random") : race) + " Level", "-");
    }
    for (int i = 0; i < 2; ++i) {
        const Rect r = ui.at(rp(1000, 363.0f + 73.0f * float(i), 293, 52));
        ui.fill(r, theme::Rgb{6, 20, 44}, 255);
        ui.edge(r, kLine, 1.0f);
        template_at(ui, ctx, "LadderTemplates/LeagueIcon_Placement", ui.at(rp(1004, 366.0f + 73.0f * float(i), 46, 46)), "", ui::FrameLook{});
        ui.text(ui.at(rp(1070, 372.0f + 73.0f * float(i), 200, 22)), i ? "TEAM" : "1V1", v2::kH3, v2::kTextHi);
        ui.text(ui.at(rp(1070, 394.0f + 73.0f * float(i), 200, 16)), "No Career Finishes", v2::kSmall, kPale);
    }

    navy_panel(ui, ui.at(rp(508, 523, 478, 218)));
    ui.text(ui.at(rp(520, 531, 300, 26)), "CO-OP MISSIONS", v2::kH3, v2::kTextHi);
    const Rect co = ui.at(rp(522, 558, 452, 182));
    ui.fill(co, theme::Rgb{4, 14, 30}, 255);
    const bool sart = !summary_art_old();
    if (sart) {
        ui.picture(co, ctx.glue_image("@UI/SC2_UI_UserProfile_Summary_Commander_Empty"), draw::Fit::Cover);
        ui.fill(co, theme::Rgb{4, 8, 20}, 90);
        const Rect bounty = ui.at(rp(773, 573, 66, 70));
        ui.picture(bounty, ctx.glue_image("@UI/SC2_UI_UserProfile_Summary_Coop_Bounties"), draw::Fit::Contain);
        ui.publish_region("profile/coop/bounties", bounty);
        const Rect ring = ui.at(rp(772, 658, 70, 70));
        ui.picture(ring, ctx.glue_image("@UI/SC2_UI_UserProfile_Summary_Coop_AscensionBase"), draw::Fit::Contain);
        ui.publish_region("profile/coop/ascension", ring);
        ui.text(ui.at(rp(853, 592, 120, 18)), "Total Bounties", v2::kSmall, kPale);
        ui.text(ui.at(rp(853, 606, 120, 24)), local ? "-" : "0", theme::Type{22, 0.06f, theme::Face::HeaderExtended}, v2::kTextHi);
        text_lines(ui, wrap(ui, "Earn Mastery levels to show them off", ui.px(rp(0, 0, 112, 0).w), v2::kSmall, 2), ui.at(rp(853, 678, 118, 40)), ui.px(rp(0, 0, 0, 14).h), v2::kSmall, kPale);
    } else {
        ui.text(ui.at(rp(780, 580, 190, 18)), "Total Bounties", v2::kSmall, kPale);
        ui.text(ui.at(rp(780, 598, 190, 22)), local ? "-" : "0", v2::kH3, v2::kTextHi);
    }
    ui.edge(co, kLine, 1.0f);
    ui.text(ui.at(rp(534, 696, 200, 16)), "Last Played", v2::kSmall, kPale);
    ui.text(ui.at(rp(534, 710, 300, 24)), local ? "NONE YET" : "COMMANDER", v2::kH3, v2::kTextHi);

    navy_panel(ui, ui.at(rp(988, 523, 318, 218)));
    ui.text(ui.at(rp(1000, 531, 250, 26)), "CAMPAIGN", v2::kH3, v2::kTextHi);
    static const char* const kBanner[3] = {"@UI/SC2_UI_UserProfile_Campaign_Banner_WoL", "@UI/SC2_UI_UserProfile_Campaign_Banner_HotS", "@UI/SC2_UI_UserProfile_Campaign_Banner_LotV"};
    static const char* const kTitle[3] = {"Wings of Liberty", "Heart of the Swarm", "Legacy of the Void"};
    static const char* const kLevels[4] = {"Casual", "Normal", "Hard", "Brutal"};
    const std::vector<campaign::CampaignFlow>& flows = ctx.campaign_flows();
    for (int i = 0; i < 3; ++i) {
        const Rect r = ui.at(rp(1000, 558.0f + 60.0f * float(i), 290, 60));
        ui.fill(r, theme::Rgb{4, 14, 30}, 255);
        if (const IconAtlas::Icon* ic = ctx.glue_image(kBanner[i])) ui.picture(r, ic, draw::Fit::Cover);
        ui.edge(r, kLine, 1.0f);
        std::size_t done = 0, total = 0;
        const int row = i;
        if (std::size_t(i) < flows.size()) {
            for (const campaign::MissionInfo& m : flows[std::size_t(i)].missions) {
                if (!m.mission) continue;
                ++total;
                if (ctx.mission_done(m.id)) ++done;
            }
        }
        const std::string sub = total == 0 ? std::string("Not started")
                                           : done == total && local ? "All " + std::to_string(total) + " missions"
                                           : done == total ? std::string("All ") + kLevels[std::max(0, std::min(3, ctx.campaign_difficulty() - 1))] + " Missions"
                                                           : std::to_string(done) + " of " + std::to_string(total) + " missions";
        if (!summary_art_old()) {
            static const char* const kIcon[3] = {"WoL", "HotS", "LotV"};
            const bool full = total > 0 && done == total;
            const std::string state = full && local ? std::string("_Normal") : full ? std::string("_") + kLevels[std::max(0, std::min(3, ctx.campaign_difficulty() - 1))] : std::string("_Empty");
            const Rect ic{r.x0 + ui.px(rp(0, 0, 6, 0).w), r.y0 + ui.px(rp(0, 0, 0, 12).h), r.x0 + ui.px(rp(0, 0, 44, 0).w), r.y0 + ui.px(rp(0, 0, 0, 50).h)};
            ui.picture(ic, ctx.glue_image(std::string("@UI/SC2_UI_UserProfile_Campaign_Icon_") + kIcon[row] + state), draw::Fit::Contain);
            ui.publish_region("profile/campaign_icon/" + std::to_string(row), ic);
        }
        ui.text(Rect{r.x0 + ui.px(rp(0, 0, 52, 0).w), r.y0 + ui.px(rp(0, 0, 0, 12).h), r.x1, r.y0 + ui.px(rp(0, 0, 0, 32).h)}, kTitle[i], v2::kBody, v2::kTextHi);
        ui.text(Rect{r.x0 + ui.px(rp(0, 0, 52, 0).w), r.y0 + ui.px(rp(0, 0, 0, 32).h), r.x1, r.y1}, sub, v2::kSmall, kPale);
    }
}

void page_empty(Ui& ui, const Rect& box, const std::string& title, const std::string& line1, const std::string& line2) {
    navy_panel(ui, box);
    if (!title.empty()) ui.text(Rect{box.x0 + ui.px(rp(0, 0, 14, 0).w), box.y0 + ui.px(rp(0, 0, 0, 10).h), box.x1, box.y0 + ui.px(rp(0, 0, 0, 38).h)}, title, v2::kH3, v2::kTextHi);
    const int cy = (box.y0 + box.y1) / 2;
    ui.text(Rect{box.x0, cy - ui.px(rp(0, 0, 0, 30).h), box.x1, cy}, line1, v2::kH3, v2::kTextHi, Align::Centre);
    if (!line2.empty()) ui.text(Rect{box.x0, cy + ui.px(rp(0, 0, 0, 4).h), box.x1, cy + ui.px(rp(0, 0, 0, 30).h)}, line2, v2::kSmall, kPale, Align::Centre);
}

}  // namespace

bool achievements_old() {
    static const bool old = std::getenv("OMC_ACHIEVEMENTS_OLD") != nullptr;
    return old;
}

bool match_history_old() {
    static const bool old = std::getenv("OMC_MATCH_HISTORY_OLD") != nullptr;
    return old;
}

bool ladders_old() {
    static const bool old = std::getenv("OMC_LADDERS_OLD") != nullptr;
    return old;
}

namespace {

int earned_points(ShellCtx& ctx, const std::string& key) {
    int p = 0;
    for (const AchievementDef& d : ctx.achievements().all())
        if ((key.empty() || d.category == key || d.category.compare(0, key.size() + 1, key + "/") == 0) && ctx.settings.achievement_earned(d.id)) p += d.points;
    return p;
}

void points_badge(Ui& ui, ShellCtx& ctx, const Rect& r, const std::string& value, theme::Type role, Align a) {
    if (const IconAtlas::Icon* ic = ctx.glue_image("@UI/SC2_UI_Glues_Icons_MiniAchievementPointsIcon")) {
        const int s = std::min(r.h(), ui.px(rp(0, 0, 18, 0).w));
        const int w = ui.text_width(value, role);
        const int x = a == Align::Centre ? (r.x0 + r.x1 - w - s - ui.px(rp(0, 0, 4, 0).w)) / 2 : r.x0;
        ui.picture(Rect{x, r.y0 + (r.h() - s) / 2, x + s, r.y0 + (r.h() + s) / 2}, ic, draw::Fit::Contain);
        ui.text(Rect{x + s + ui.px(rp(0, 0, 4, 0).w), r.y0, r.x1, r.y1}, value, role, v2::kTextHi);
    } else ui.text(r, value, role, v2::kTextHi, a);
}

void bar(Ui& ui, const Rect& r, int part, int whole) {
    ui.fill(r, theme::Rgb{2, 8, 18}, 255);
    ui.edge(r, kLine, 1.0f);
    if (whole > 0 && part > 0) ui.fill(Rect{r.x0 + 1, r.y0 + 1, r.x0 + 1 + (r.w() - 2) * std::min(part, whole) / whole, r.y1 - 1}, theme::Rgb{30, 190, 235}, 255);
}

void page_ach_summary(Ui& ui, ShellCtx& ctx) {
    navy_panel(ui, ui.at(rp(508, 179, 590, 195)));
    ui.text(ui.at(rp(520, 185, 200, 20)), "Showcase", v2::kLabel, v2::kTextHi);
    const bool art = !ach_art_old();
    std::vector<const AchievementDef*> recent;
    if (art) {
        std::vector<std::pair<long long, const AchievementDef*>> got;
        for (const AchievementDef& d : ctx.achievements().all()) {
            long long when = 0;
            if (ctx.settings.achievement_earned(d.id, &when)) got.emplace_back(when, &d);
        }
        std::sort(got.begin(), got.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (std::size_t i = 0; i < got.size() && i < 5; ++i) recent.push_back(got[i].second);
    }
    for (int i = 0; i < 5; ++i) {
        const Rect r = ui.at(rp(526.0f + 110.0f * float(i), 222, 98, 98));
        if (!art) {
            ui.fill(r, theme::Rgb{4, 14, 30}, 255);
            ui.edge(r, kLine, 1.0f);
            ui.edge(ui.at(rp(536.0f + 110.0f * float(i), 329, 80, 20)), kLine, 1.0f);
            continue;
        }
        const Rect slot = ui.at(rp(520.0f + 110.0f * float(i), 216, 110, 132));
        const bool filled = std::size_t(i) < recent.size();
        ui.picture(slot, ctx.glue_image(filled ? "@UI/SC2_UI_UserProfile_Achievements_Showcase_Frame_Normal" : "@UI/SC2_UI_UserProfile_Achievements_Showcase_Frame_Empty"), draw::Fit::Fill);
        if (filled) {
            const Rect in{r.x0 + ui.px(rp(0, 0, 6, 0).w), r.y0 + ui.px(rp(0, 0, 0, 6).h), r.x1 - ui.px(rp(0, 0, 6, 0).w), r.y1 - ui.px(rp(0, 0, 0, 6).h)};
            const IconAtlas::Icon* ic = achievement_icon(ctx, *recent[std::size_t(i)]);
            ui.picture(in, ic ? ic : ctx.data_image("Assets/Textures/ui_achievement.dds"), draw::Fit::Contain);
        }
        if (const IconAtlas::Icon* ed = ctx.glue_image("@UI/SC2_UI_UserProfile_Achievements_Showcase_EditIcon")) {
            const int s = ui.px(rp(0, 0, 15, 0).w);
            const int cx = (slot.x0 + slot.x1) / 2, cy = ui.at(rp(0, 339, 0, 0)).y0;
            ui.picture(Rect{cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2}, ed, draw::Fit::Contain);
        }
        ui.publish_region("profile/showcase/" + std::to_string(i), slot);
    }
    navy_panel(ui, ui.at(rp(508, 383, 590, 347)));
    ui.text(ui.at(rp(520, 389, 200, 20)), "Achievements", v2::kLabel, v2::kTextHi);
    const std::vector<AchievementCategory>& top = ctx.achievements().top();
    for (std::size_t i = 0; i < top.size() && i < 8; ++i) {
        const float x = 512.0f + 144.0f * float(i % 4), y = 410.0f + 160.0f * float(i / 4);
        const Rect t = ui.at(rp(x, y, 143, 158));
        ui.edge(t, kLine, 1.0f);
        const Rect medal = ui.at(rp(x + 36, y + 12, 70, 70));
        if (art) {
            const bool got_any = earned_points(ctx, top[i].key) > 0;
            const Rect mr = ui.at(rp(x + 31, y + 8, 80, 80));
            ui.picture(mr, medal_icon(ctx, top[i].key, got_any), draw::Fit::Contain);
            if (!got_any) ui.fill(mr, theme::Rgb{4, 10, 24}, 185);
            ui.publish_region("profile/medal/" + std::to_string(i), medal);
        } else {
            ui.fill(medal, theme::Rgb{6, 24, 52}, 255);
            ui.edge(medal, kBlue, 1.0f);
        }
        ui.text(ui.at(rp(x, y + 94, 143, 18)), top[i].name, v2::kSmall, v2::kTextBody, Align::Centre);
        points_badge(ui, ctx, ui.at(rp(x, y + 114, 143, 20)), std::to_string(earned_points(ctx, top[i].key)), v2::kBody, Align::Centre);
        bar(ui, ui.at(rp(x + 14, y + 138, 115, 10)), earned_points(ctx, top[i].key), top[i].points);
    }
    navy_panel(ui, ui.at(rp(1101, 179, 205, 551)));
    ui.text(ui.at(rp(1112, 185, 150, 20)), "Recent", v2::kLabel, v2::kTextHi);
    struct Got {
        long long when;
        const AchievementDef* def;
    };
    std::vector<Got> got;
    for (const AchievementDef& d : ctx.achievements().all()) {
        long long when = 0;
        if (ctx.settings.achievement_earned(d.id, &when)) got.push_back({when, &d});
    }
    std::sort(got.begin(), got.end(), [](const Got& a, const Got& b) { return a.when > b.when; });
    if (got.empty()) ui.text(ui.at(rp(1104, 380, 199, 20)), "Nothing earned yet", v2::kSmall, kPale, Align::Centre);
    for (std::size_t i = 0; i < got.size() && i < 8; ++i) {
        const Rect r = ui.at(rp(1108, 214.0f + 64.5f * float(i), 191, 57));
        if (art) {
            template_at(ui, ctx, "UserProfileAchievementsSummaryFrame/RecentAchievementFrameTemplate", r, got[i].def->name, ui::FrameLook{});
            const Rect in{r.x0 + ui.px(rp(0, 0, 6, 0).w), r.y0 + ui.px(rp(0, 0, 0, 6).h), r.x0 + ui.px(rp(0, 0, 51, 0).w), r.y1 - ui.px(rp(0, 0, 0, 6).h)};
            const IconAtlas::Icon* ic = achievement_icon(ctx, *got[i].def);
            ui.picture(in, ic ? ic : ctx.data_image("Assets/Textures/ui_achievement.dds"), draw::Fit::Contain);
            ui.publish_region("profile/recent/" + std::to_string(i), r);
            continue;
        }
        ui.fill(r, theme::Rgb{8, 28, 80}, 255);
        ui.edge(r, kBlue, 1.0f);
        ui.text(Rect{r.x0 + ui.px(rp(0, 0, 58, 0).w), r.y0, r.x1, r.y1}, got[i].def->name, v2::kSmall, kPale);
    }
}

void page_ach_category(Ui& ui, ShellCtx& ctx, const std::string& key) {
    UiState& st = ui.state();
    const std::vector<const AchievementDef*> all = ctx.achievements().in_category(key);
    int& show = st.num["profile/ach_show"];
    const Rect box = ui.at(rp(508, 179, 598, 563));
    navy_panel(ui, box);
    ui.text(ui.at(rp(526, 192, 60, 20)), "Show:", v2::kSmall, v2::kTextHi);
    ui.dropdown("profile/ach_show", ui.at(rp(588, 186, 178, 30)), {"All", "Earned", "Not earned"}, show);
    int earned = 0;
    for (const AchievementDef* d : all)
        if (ctx.settings.achievement_earned(d->id)) ++earned;
    bar(ui, ui.at(rp(995, 198, 86, 7)), earned, int(all.size()));
    ui.text(ui.at(rp(995, 208, 86, 16)), std::to_string(earned) + " / " + std::to_string(all.size()), v2::kSmall, kPale, Align::Centre);
    std::vector<const AchievementDef*> rows;
    for (const AchievementDef* d : all) {
        const bool e = ctx.settings.achievement_earned(d->id);
        if (show == 1 && !e) continue;
        if (show == 2 && e) continue;
        rows.push_back(d);
    }
    if (rows.empty()) {
        ui.text(ui.at(rp(508, 440, 598, 24)), "Nothing to show here", v2::kH3, v2::kTextHi, Align::Centre);
        return;
    }
    const Rect vp = ui.at(rp(517, 229, 575, 508));
    int sel = -1;
    const Ui::Range rg = ui.list("profile/ach/list", vp, int(rows.size()), ui.px(rp(0, 0, 0, 102).h), ui.px(rp(0, 0, 0, 96).h), 1, sel);
    for (int i = rg.first; i < rg.first + rg.count; ++i) {
        const AchievementDef& d = *rows[std::size_t(i)];
        const Rect r = ui.list_item_rect(i);
        long long when = 0;
        const bool e = ctx.settings.achievement_earned(d.id, &when);
        const bool hidden = d.cloaked && !e;
        const bool art = !ach_art_old();
        const Rect icon{r.x0 + ui.px(rp(0, 0, 14, 0).w), r.y0 + ui.px(rp(0, 0, 0, 16).h), r.x0 + ui.px(rp(0, 0, 80, 0).w), r.y0 + ui.px(rp(0, 0, 0, 82).h)};
        if (art) {
            ui.picture(r, ctx.glue_image(e ? "@UI/SC2_UI_UserProfile_Achievements_Background_Earned" : "@UI/SC2_UI_UserProfile_Achievements_Background_Unearned"), draw::Fit::Fill);
            const Rect in{icon.x0 + ui.px(rp(0, 0, 4, 0).w), icon.y0 + ui.px(rp(0, 0, 0, 4).h), icon.x1 - ui.px(rp(0, 0, 4, 0).w), icon.y1 - ui.px(rp(0, 0, 0, 4).h)};
            const IconAtlas::Icon* ic = hidden ? nullptr : achievement_icon(ctx, d);
            ui.fill(in, theme::Rgb{3, 8, 18}, 255);
            ui.picture(in, ic ? ic : ctx.data_image("Assets/Textures/ui_achievement.dds"), draw::Fit::Contain);
            if (!e) ui.fill(in, theme::Rgb{3, 8, 18}, 150);
            ui.picture(icon, ctx.data_image("Assets/Textures/ui_battlenet_glue_collection_achievementiconframe_normal.dds"), draw::Fit::Fill);
            ui.publish_region("profile/ach/icon/" + std::to_string(i), icon);
        } else {
            ui.fill(r, e ? theme::Rgb{8, 30, 96} : theme::Rgb{6, 18, 52}, 255);
            ui.edge(r, e ? kBlue : kLine, 1.0f);
            ui.fill(icon, theme::Rgb{4, 12, 30}, 255);
            ui.edge(icon, e ? theme::Rgb{255, 190, 70} : kLine, 1.0f);
        }
        const int tx = r.x0 + ui.px(rp(0, 0, 90, 0).w), tr = r.x1 - ui.px(rp(0, 0, 100, 0).w);
        ui.text(Rect{tx, r.y0 + ui.px(rp(0, 0, 0, 12).h), tr, r.y0 + ui.px(rp(0, 0, 0, 34).h)}, hidden ? std::string("Hidden achievement") : d.name, v2::kBody, v2::kTextHi);
        text_lines(ui, wrap(ui, hidden ? std::string("Keep playing to find out.") : with_progress(ctx, d), tr - tx, v2::kSmall, 3),
                   Rect{tx, r.y0 + ui.px(rp(0, 0, 0, 36).h), tr, r.y1}, ui.px(rp(0, 0, 0, 16).h), v2::kSmall, e ? kPale : theme::Rgb{90, 130, 180});
        const Rect pts{r.x1 - ui.px(rp(0, 0, 90, 0).w), r.y0 + ui.px(rp(0, 0, 0, 12).h), r.x1 - ui.px(rp(0, 0, 14, 0).w), r.y0 + ui.px(rp(0, 0, 0, 84).h)};
        if (ach_art_old()) ui.edge(pts, e ? kBlue : kLine, 1.0f);
        ui.text(Rect{pts.x0, pts.y0, pts.x1, pts.y0 + ui.px(rp(0, 0, 0, 52).h)}, std::to_string(d.points), v2::kStat, e ? v2::kTextHi : theme::Rgb{90, 130, 180}, Align::Centre);
        if (e) ui.text(Rect{pts.x0, pts.y0 + ui.px(rp(0, 0, 0, 52).h), pts.x1, pts.y1}, achievement_date(when), v2::kSmall, kPale, Align::Centre);
    }
    ui.list_end();
    ui.scrollbar("profile/ach/list", ui.at(rp(1096, 229, 6, 508)));
}

void page_history(Ui& ui, ShellCtx& ctx) {
    UiState& st = ui.state();
    const Rect box = ui.at(rp(508, 179, 798, 563));
    navy_panel(ui, box);
    ui.text(ui.at(rp(524, 192, 100, 20)), "Game Type:", v2::kSmall, v2::kTextHi);
    int& type = st.num["profile/hist_type"];
    ui.dropdown("profile/hist_type", ui.at(rp(622, 186, 178, 30)), {"All Types", "Versus A.I.", "Custom", "Campaign"}, type);
    static const char* const kTypes[4] = {"", "Versus A.I.", "Custom", "Campaign"};
    const float cols[4] = {525, 804, 962, 1102};
    const char* const heads[4] = {"Map Name", "Type", "Result", "Match Date"};
    ui.fill(ui.at(rp(510, 224, 794, 27)), theme::Rgb{4, 14, 30}, 255);
    for (int i = 0; i < 4; ++i) ui.text(ui.at(rp(cols[i], 227, 150, 20)), heads[i], v2::kLabel, v2::kTextHi);
    MatchFilter filter;
    filter.type = kTypes[std::max(0, std::min(3, type))];
    const std::vector<MatchEntry>& log = match_history(ctx.settings).entries();
    std::vector<const MatchEntry*> rows;
    for (std::size_t i = log.size(); i-- > 0;)
        if (filter.accepts(log[i])) rows.push_back(&log[i]);
    if (rows.empty()) {
        ui.text(ui.at(rp(508, 420, 798, 24)), "No matches yet", v2::kH3, v2::kTextHi, Align::Centre);
        ui.text(ui.at(rp(508, 448, 798, 20)), "Every finished match is listed here.", v2::kSmall, kPale, Align::Centre);
        return;
    }
    const Rect vp = ui.at(rp(515, 255, 770, 484));
    int sel = -1;
    const Ui::Range rg = ui.list("profile/hist/list", vp, int(rows.size()), ui.px(rp(0, 0, 0, 30.3f).h), ui.px(rp(0, 0, 0, 27).h), 1, sel);
    for (int i = rg.first; i < rg.first + rg.count; ++i) {
        const MatchEntry& m = *rows[std::size_t(i)];
        const Rect r = ui.list_item_rect(i);
        ui.publish_region("profile/hist/" + std::to_string(i), r, m.map + "|" + m.type + "|" + m.result);
        ui.fill(r, theme::Rgb{4, 14, 30}, 255);
        const auto col = [&](float x0, float x1, const std::string& s, theme::Rgb c) {
            ui.text(Rect{ui.at(rp(x0, 0, 0, 0)).x0, r.y0, ui.at(rp(x1, 0, 0, 0)).x0, r.y1}, s, v2::kSmall, c);
        };
        col(527, 800, m.map.empty() ? std::string("-") : m.map, v2::kTextHi);
        col(804, 960, m.type, theme::Rgb{90, 130, 180});
        col(962, 1100, m.result, m.result == "Win" ? theme::Rgb{40, 220, 70} : m.result == "Draw" ? kPale : theme::Rgb{235, 40, 40});
        col(1104, 1280, ago(m.when), theme::Rgb{90, 130, 180});
    }
    ui.list_end();
    ui.scrollbar("profile/hist/list", ui.at(rp(1289, 255, 6, 484)));
}

void page_ladder_summary(Ui& ui, ShellCtx& ctx) {
    navy_panel(ui, ui.at(rp(508, 179, 798, 320)));
    ui.text(ui.at(rp(526, 186, 300, 22)), stats_old() ? season_title() : std::string("Ladder Summary"), v2::kLabel, v2::kTextHi);
    for (int i = 0; i < 3; ++i) {
        const float x = 516.0f + 264.0f * float(i);
        const Rect card = ui.at(rp(x, 226, 255, 246));
        if (!ladder_art_old()) {
            ui.picture(card, ctx.glue_image("@UI/SC2_UI_UserProfile_Ladders_Showcase_EmptyBg"), draw::Fit::Fill);
            ui.publish_region("profile/ladder/card/" + std::to_string(i), card);
        } else {
            ui.fill(card, theme::Rgb{52, 58, 66}, 255);
            ui.edge(card, theme::Rgb{120, 130, 140}, 2.0f);
            ui.fill(ui.at(rp(x + 12, 330, 231, 130)), theme::Rgb{36, 40, 46}, 255);
        }
        template_at(ui, ctx, "LadderTemplates/LeagueIcon_Placement", ui.at(rp(x + 2, 216, 100, 108)), "", ui::FrameLook{});
    }
    navy_panel(ui, ui.at(rp(508, 507, 798, 235)));
    ui.text(ui.at(rp(526, 522, 300, 22)), "League Placement", v2::kLabel, v2::kTextHi);
    ui.fill(ui.at(rp(510, 553, 794, 26)), theme::Rgb{4, 14, 30}, 255);
    ui.text(ui.at(rp(525, 558, 150, 18)), "Mode", v2::kLabel, v2::kTextHi);
    ui.text(ui.at(rp(692, 558, 150, 18)), "Team", v2::kLabel, v2::kTextHi);
    ui.text(ui.at(rp(1100, 558, 190, 18)), "Remaining", v2::kLabel, v2::kTextHi, Align::Right);
    ui.text(ui.at(rp(508, 640, 798, 20)), "Placement matches need a connection", v2::kSmall, kPale, Align::Centre);
}

struct Column {
    float x, w;
    const char* head;
    Align align;
};

const Column kTallyColumns[6] = {{525, 300, "", Align::Left},          {830, 80, "Played", Align::Right}, {915, 80, "Wins", Align::Right},
                                 {1000, 80, "Losses", Align::Right}, {1085, 80, "Draws", Align::Right}, {1170, 105, "Win Rate", Align::Right}};

void column_heads(Ui& ui, float y, const char* first) {
    ui.fill(ui.at(rp(510, y, 794, 27)), theme::Rgb{4, 14, 30}, 255);
    for (int i = 0; i < 6; ++i) ui.text(ui.at(rp(kTallyColumns[i].x, y + 3, kTallyColumns[i].w, 20)), i ? kTallyColumns[i].head : first, v2::kLabel, v2::kTextHi, kTallyColumns[i].align);
}

void tally_row(Ui& ui, const std::string& id, const Rect& r, const std::string& label, const MatchTally& t) {
    ui.fill(r, theme::Rgb{4, 14, 30}, 255);
    const std::string cells[6] = {label, std::to_string(t.played), std::to_string(t.wins), std::to_string(t.losses), std::to_string(t.draws), t.win_rate()};
    std::string all;
    for (int i = 0; i < 6; ++i) {
        const Rect c = ui.at(rp(kTallyColumns[i].x, 0, kTallyColumns[i].w, 0));
        ui.text(Rect{c.x0, r.y0, c.x1, r.y1}, cells[i], v2::kSmall, i == 0 || t.played > 0 ? v2::kTextHi : kPale, kTallyColumns[i].align);
        all += (i ? "|" : "") + cells[i];
    }
    ui.publish_region(id, r, all);
}

std::string play_time(long long seconds) {
    const long long minutes = seconds / 60;
    if (seconds <= 0) return "-";
    return minutes >= 60 ? std::to_string(minutes / 60) + " h " + std::to_string(minutes % 60) + " min" : std::to_string(minutes) + " min";
}

bool report_frame(Ui& ui, const char* title, const MatchStats& stats, bool with_campaign) {
    const Rect box = ui.at(rp(508, 179, 798, 563));
    if (stats.total.played == 0) {
        page_empty(ui, box, title, "No matches yet", with_campaign ? "Every finished match is counted here." : "Finished matches outside the campaign are counted here.");
        return false;
    }
    navy_panel(ui, box);
    ui.text(ui.at(rp(522, 189, 400, 28)), title, v2::kH3, v2::kTextHi);
    ui.text(ui.at(rp(922, 193, 370, 20)), "Matches finished on this device", v2::kSmall, kPale, Align::Right);
    return true;
}

void page_career(Ui& ui, ShellCtx& ctx) {
    const std::vector<MatchEntry>& log = match_history(ctx.settings).entries();
    const MatchStats all = match_stats(log, MatchFilter{});
    if (!report_frame(ui, "Career Summary", all, true)) return;
    column_heads(ui, 224, "Game Type");
    static const char* const kTypes[3] = {"Versus A.I.", "Custom", "Campaign"};
    for (int i = 0; i < 4; ++i) {
        MatchFilter f;
        if (i < 3) f.type = kTypes[i];
        tally_row(ui, "profile/career/" + std::to_string(i), ui.at(rp(515, 256.0f + 30.3f * float(i), 782, 27)), i < 3 ? kTypes[i] : "All Types", match_stats(log, f).total);
    }
    value_row(ui, ui.at(rp(517, 400, 380, 26)), "Longest Winning Streak", std::to_string(all.best_streak));
    value_row(ui, ui.at(rp(517, 432, 380, 26)), "Game Time", play_time(all.total.ticks / std::max(1, ctx.ticks_per_second())));
}

void page_race_report(Ui& ui, ShellCtx& ctx) {
    MatchFilter f;
    f.campaign = false;
    const MatchStats stats = match_stats(match_history(ctx.settings).entries(), f);
    if (!report_frame(ui, "Race Report", stats, false)) return;
    static const char* const kNames[3] = {"Terran", "Zerg", "Protoss"};
    column_heads(ui, 224, "Played As");
    for (int i = 0; i < 3; ++i)
        tally_row(ui, "profile/race_report/" + std::to_string(i), ui.at(rp(515, 256.0f + 30.3f * float(i), 782, 27)), kNames[i], stats.race[race_index(kNames[i][0])]);
    ui.text(ui.at(rp(522, 366, 500, 20)), "1V1, WINS - LOSSES", v2::kLabel, v2::kTextHi);
    ui.fill(ui.at(rp(510, 390, 794, 27)), theme::Rgb{4, 14, 30}, 255);
    for (int i = 0; i < 3; ++i) ui.text(ui.at(rp(780.0f + 170.0f * float(i), 393, 160, 20)), std::string("vs ") + kNames[i], v2::kLabel, v2::kTextHi, Align::Right);
    for (int i = 0; i < 3; ++i) {
        const Rect r = ui.at(rp(515, 422.0f + 30.3f * float(i), 782, 27));
        ui.fill(r, theme::Rgb{4, 14, 30}, 255);
        ui.text(Rect{ui.at(rp(525, 0, 0, 0)).x0, r.y0, r.x1, r.y1}, kNames[i], v2::kSmall, v2::kTextHi);
        std::string all = kNames[i];
        for (int k = 0; k < 3; ++k) {
            const MatchTally& t = stats.versus[race_index(kNames[i][0])][race_index(kNames[k][0])];
            const std::string cell = t.played ? std::to_string(t.wins) + " - " + std::to_string(t.losses) : std::string("-");
            const Rect c = ui.at(rp(780.0f + 170.0f * float(k), 0, 160, 0));
            ui.text(Rect{c.x0, r.y0, c.x1, r.y1}, cell, v2::kSmall, t.played ? v2::kTextHi : kPale, Align::Right);
            all += "|" + cell;
        }
        ui.publish_region("profile/race_versus/" + std::to_string(i), r, all);
    }
}

void page_map_report(Ui& ui, ShellCtx& ctx) {
    MatchFilter f;
    f.campaign = false;
    const MatchStats stats = match_stats(match_history(ctx.settings).entries(), f);
    if (!report_frame(ui, "Map Report", stats, false)) return;
    column_heads(ui, 224, "Map Name");
    const Rect vp = ui.at(rp(515, 255, 770, 484));
    int sel = -1;
    const Ui::Range rg = ui.list("profile/maps/list", vp, int(stats.maps.size()), ui.px(rp(0, 0, 0, 30.3f).h), ui.px(rp(0, 0, 0, 27).h), 1, sel);
    for (int i = rg.first; i < rg.first + rg.count; ++i)
        tally_row(ui, "profile/map_report/" + std::to_string(i), ui.list_item_rect(i), stats.maps[std::size_t(i)].first, stats.maps[std::size_t(i)].second);
    ui.list_end();
    ui.scrollbar("profile/maps/list", ui.at(rp(1289, 255, 6, 484)));
}

bool page_local_report(Ui& ui, ShellCtx& ctx, int ladder) {
    if (stats_old()) return false;
    if (ladder == 4) page_career(ui, ctx);
    else if (ladder == 5) page_race_report(ui, ctx);
    else if (ladder == 6) page_map_report(ui, ctx);
    else return false;
    return true;
}

}  // namespace

bool screen_profile_window(Ui& ui, ShellCtx& ctx) {
    const bool over_match = ctx.saves_over_match();
    if (!over_match) chrome(ui, ctx, "PROFILE", menu_chrome_flags(), "ESC Back");
    UiState& st = ui.state();
    int& group = st.num["profile/group"];
    int& page = st.num["profile/page"];
    std::string& cat = st.str["profile/cat"];
    if (group == 1 && achievements_old()) group = page = 0;
    if (group == 2 && ladders_old()) group = page = 0;
    ctx.achievements();

    bool close = false, portrait = false;
    window_art(ui, ctx, close);
    header(ui, ctx, portrait);

    std::string title;
    const std::vector<Entry> entries = left_entries(ctx, group, cat, title);
    ui.fill(ui.at(rp(236, 103, 261, 30)), theme::Rgb{4, 18, 44}, 255);
    ui.edge(ui.at(rp(236, 103, 261, 30)), kLine, 1.0f);
    ui.text(ui.at(rp(group ? 296.0f : 244.0f, 103, 200, 30)), title, v2::kLabel, v2::kTextHi);
    if (group > 0 &&
        tab_button(ui, ctx, "profile/back", "StandardBattlenetTemplates/BattlenetStandardBackButtonTemplate", ui.at(rp(238, 103, 44, 30)), "", false, "Back to the profile list.")) {
        group = 0;
        page = 0;
        cat.clear();
    }
    const Rect lvp = ui.at(rp(236, 140, 262, 600));
    int lsel = -1;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const Entry& e = entries[i];
        if (group == 0) {
            if (e.page == page) lsel = int(i);
        } else if (group == 1) {
            if (page == 1 ? e.page == 1 : (e.page == 2 && e.key == cat)) lsel = int(i);
        } else if (e.key == std::to_string(st.num["profile/ladder"]))
            lsel = int(i);
    }
    const Ui::Range rg = ui.list("profile/left", lvp, int(entries.size()), ui.px(rp(0, 0, 0, 52.6f).h), ui.px(rp(0, 0, 0, 38).h), 1, lsel);
    int go = -1;
    for (int i = rg.first; i < rg.first + rg.count; ++i) {
        const Entry& e = entries[std::size_t(i)];
        Rect r = ui.list_item_rect(i);
        if (e.sub) r.x0 += ui.px(rp(0, 0, 14, 0).w);
        if (tab_button(ui, ctx, "profile/left/" + std::to_string(i), e.arrow ? "UserProfileTemplates/VerticalTabArrowButtonTemplate" : "UserProfileTemplates/VerticalTabButtonTemplate", r,
                       e.label, i == lsel, "Show " + e.label + ".")) go = i;
        if (e.arrow && !chevron_old()) {
            const bool open = group == 1 && page == 2 && (cat == e.key || cat.compare(0, e.key.size() + 1, e.key + "/") == 0);
            if (const IconAtlas::Icon* ic = turned_glue(ctx, "@UI/Glues_Battlenet_PageAssets_PageArrow", open ? 3 : 2)) {
                const int cw = ui.px(rp(0, 0, open ? 24.0f : 16.0f, 0).w), ch = ui.px(rp(0, 0, 0, open ? 16.0f : 24.0f).h);
                const int cx = r.x1 - ui.px(rp(0, 0, 22, 0).w) - cw / 2, cy = (r.y0 + r.y1) / 2;
                const Rect c{cx - cw / 2, cy - ch / 2, cx + (cw + 1) / 2, cy + (ch + 1) / 2};
                ui.picture(c, ic, draw::Fit::Contain);
                ui.publish_region("profile/chevron/" + std::to_string(i), c);
            }
        }
    }
    ui.list_end();
    ui.scrollbar("profile/left", ui.at(rp(498, 140, 6, 600)));
    if (go >= 0) {
        const Entry& e = entries[std::size_t(go)];
        if (group == 0) {
            page = e.page;
            if (e.page == 1) group = 1, cat.clear(), page = 1;
            if (e.page == 4) group = 2, page = 4;
        } else if (group == 1) {
            page = e.page;
            cat = e.key;
            if (e.page == 2 && e.arrow)
                for (const AchievementCategory& t : ctx.achievements().top())
                    if (t.key == e.key && !t.sub.empty()) cat = t.sub.front();
            if (e.page == 1) cat.clear();
        } else {
            page = e.page;
            st.num["profile/ladder"] = std::atoi(e.key.c_str());
        }
        st.scroll_px["profile/ach/list"] = 0;
        st.scroll_px["profile/hist/list"] = 0;
        st.scroll_px["profile/maps/list"] = 0;
    }

    if (page == 0) page_summary(ui, ctx);
    else if (page == 1) page_ach_summary(ui, ctx);
    else if (page == 2) page_ach_category(ui, ctx, cat);
    else if (page == 3) {
        if (match_history_old()) page = 0;
        else page_history(ui, ctx);
    } else if (page == 4) page_ladder_summary(ui, ctx);
    else if (page == 5 && page_local_report(ui, ctx, st.num["profile/ladder"])) {
    } else if (page == 5) page_empty(ui, ui.at(rp(508, 179, 798, 563)), entries.empty() ? std::string() : entries[std::size_t(std::max(0, st.num["profile/ladder"]))].label, "Not connected",
                                   "Ladder standings need a connection.");
    else if (page == 6) page_empty(ui, ui.at(rp(508, 179, 798, 563)), "Trophy Case", "No trophies yet", "Trophies you win are shown here.");
    else page_empty(ui, ui.at(rp(508, 179, 798, 563)), "Reviews", "No map reviews", "Reviews you write are shown here.");

    if (portrait) ctx.router.follow("PortraitButton");
    if (close) ctx.router.follow(over_match ? "AchievementsCloseButton" : "BackButton");
    toasts(ui, ctx);
    return true;
}

}  // namespace omc::app::shell
