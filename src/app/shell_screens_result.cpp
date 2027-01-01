#include "omc/app/shell_screens.hpp"
#include "omc/platform/file.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include "omc/app/front_end.hpp"
#include "omc/app/match_leave.hpp"
#include "omc/app/panel_label.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;
namespace L = layout::s50_result;

namespace {
const char* race_word(Race r) { return r == Race::Protoss ? "Protoss" : (r == Race::Zerg ? "Zerg" : "Terran"); }
}

bool screen_score(Ui& ui, ShellCtx& ctx) { return !score_glue_old() && screen_score_glue(ui, ctx); }

namespace {
const char* objective_word(int state) { return state == 2 ? "Completed" : state == 3 ? "Failed" : "Open"; }

theme::Rgb objective_ink(int state) {
    return state == 2 ? theme::Rgb{96, 220, 96} : state == 3 ? theme::Rgb{230, 72, 60} : theme::Rgb{200, 200, 200};
}

void summary_picture(Ui& ui, ShellCtx& ctx, RetailGlue& rg, const RetailGlue::Scene& sc, std::string file) {
    if (file.empty()) return;
    const Rect box = frame_rect(rg.px_rect(sc, rg.find(sc, "SummaryBackgroundImageContainerFrame", "MainPanel")));
    std::replace(file.begin(), file.end(), '\\', '/');
    const IconAtlas::Icon* planet = nullptr;
    for (const char* root : {"campaigns/liberty.sc2campaign/base.sc2assets/", "mods/liberty.sc2mod/base.sc2assets/", "mods/core.sc2mod/base.sc2assets/"})
        if (!planet || !planet->ok()) planet = ctx.data_image(root + file);
    if (planet && planet->ok() && !box.empty()) {
        constexpr int kDim = 175;
        ui.picture(box, planet, draw::Fit::Cover);
        ui.fill(box, theme::Rgb{0, 0, 0}, kDim);
        for (const char* over : {"SummaryBackgroundImage", "SummaryInnerBackgroundImage"})
            if (const int i = rg.find(sc, over, "MainPanel"); i >= 0) paint_campaign_scene(ui, rg, sc, {}, {}, i);
        ui.publish_region("result/summary_picture", box, file);
    }
}

bool victory_caption_old() {
    static const bool old = std::getenv("OMC_VICTORY_CAPTION_OLD") != nullptr;
    return old;
}

bool victory_heading_old() {
    static const bool old = std::getenv("OMC_VICTORY_HEADING_OLD") != nullptr;
    return old;
}

Rect in_band(Ui& ui, RetailGlue& rg, Rect r, const std::string& style) { return caption_in_band(r, campaign_style(rg, style), std::uint32_t(RetailGlue::tall(ui.view_w(), ui.view_h())), &rg); }

int statistic_bar(const RetailGlue::Scene& sc) {
    static const bool old = std::getenv("OMC_RESULT_SCROLL_OLD") != nullptr;
    for (std::size_t i = 0; !old && i < sc.frames.size(); ++i)
        if (sc.frames[i].type == "ScrollBar" && sc.frames[i].parent == "StatisticListBox") return int(i);
    return -1;
}

int first_statistic(Ui& ui, Rect box, int rows, int pitch, int row, Rect bar) {
    const std::string id = "result/statistics";
    int& at = ui.state().scroll_px[id];
    const int was = (at + pitch - 1) / pitch;
    int chosen = was;
    ui.list(id, box, rows, pitch, row, 1, chosen);
    ui.list_end();
    if (chosen != was) at = std::max(0, std::min(chosen * pitch, (rows - 1) * pitch + row - box.h()));
    ui.scrollbar(id, bar);
    return (at + pitch - 1) / pitch;
}

void statistic_rows(Ui& ui, RetailGlue& rg, const RetailGlue::Scene& sc, const MissionPanelRows* sp, const std::string& clock) {
    const float k = sc.scale();
    if (const int si = rg.find(sc, "StatisticListBox"); si >= 0) {
        const Rect lr = frame_rect(rg.px_rect(sc, si));
        const int row = int((sp ? 27.0f : 40.0f) * k), gap = int(7.0f * k);
        if (sp) {
            const int label_w = int(400.0f * k), value_x = lr.x0 + label_w + int(20.0f * k);
            const int count = int(sp->stats.size());
            const int bar = count > 0 && (count - 1) * (row + gap) + row > lr.h() ? statistic_bar(sc) : -1;
            const int first = bar >= 0 ? first_statistic(ui, lr, count, row + gap, row, frame_rect(rg.px_rect(sc, bar))) : 0;
            int y = lr.y0, idx = 0;
            for (int n = first; n < count; ++n) {
                const auto& st = sp->stats[std::size_t(n)];
                if (y + row > lr.y1) break;
                if (!st.first.empty() || !st.second.empty()) {
                    const std::string name = st.first.rfind("@", 0) == 0 ? rg.text(st.first) : st.first;
                    if (std::vector<std::uint8_t>* out = ui.canvas())
                        if (const ui::PaintImage glow = rg.image("@@UI/VictoryPanelStatisticValueBackground"); glow.ok()) {
                            const int gw = int(float(glow.w) * k), gh = int(float(glow.h) * k), gy = y + (row - gh) / 2;
                            ui::PaintTarget t;
                            t.rgba = out;
                            t.w = ui.view_w();
                            t.h = ui.view_h();
                            ui::blit_frame(t, lr.x1 - gw, gy, lr.x1, gy + gh, glow, ui::SliceKind::Stretch, false, k, 255, 255, 255, 1.0f, false, 0, 1);
                        }
                    retail_text(ui, rg, in_band(ui, rg, Rect{lr.x0, y, lr.x0 + label_w, y + row}, "VictoryPanelStatisticText"), name, "VictoryPanelStatisticText", false);
                    retail_text(ui, rg, in_band(ui, rg, Rect{value_x, y, lr.x1 - int(50.0f * k), y + row}, "VictoryPanelStatisticValue"), st.second, "VictoryPanelStatisticValue", false);
                    ui.publish_region("result/statistic" + std::to_string(idx++), Rect{lr.x0, y, lr.x1, y + row}, name + "=" + st.second);
                }
                y += row + gap;
            }
        } else {
            retail_text(ui, rg, Rect{lr.x0, lr.y0, lr.x0 + lr.w() * 2 / 3, lr.y0 + row}, "Mission time", "VictoryPanelStatisticText", false);
            retail_text(ui, rg, Rect{lr.x0 + lr.w() * 2 / 3, lr.y0, lr.x1, lr.y0 + row}, clock, "VictoryPanelStatisticValue", false);
        }
    }
}

void paint_with_picture(Ui& ui, ShellCtx& ctx, RetailGlue& rg, const RetailGlue::Scene& sc, const RetailGlue::Scene& placed, const std::string& pic,
                        const std::vector<std::string>& skip, const std::map<std::string, ui::FrameLook>& looks) {
    const int bi = rg.find(sc, "MissionImageBorderImage", "MainPanel");
    const Rect ir = bi >= 0 ? frame_rect(rg.px_rect(sc, bi)).inset(int(20.0f * sc.scale())) : Rect{};
    const PictureCover over = over_picture(rg, placed, bi, {float(ir.x0), float(ir.y0), float(ir.w()), float(ir.h())}, skip);
    RetailGlue::Scene under = placed;
    for (const std::vector<int>* part : {&over.before, &over.after})
        for (const int i : *part) under.props[std::size_t(i)].hidden = true;
    paint_campaign_scene(ui, rg, under, skip, looks);
    if (bi >= 0) {
        ui.picture(ir, ctx.data_image(pic), draw::Fit::Cover);
        ui.publish_region("result/mission_image", ir, pic);
        for (const int i : over.before) paint_campaign_scene(ui, rg, placed, skip, looks, i);
        paint_campaign_scene(ui, rg, sc, {}, {}, bi);
        for (const int i : over.after) paint_campaign_scene(ui, rg, placed, skip, looks, i);
    }
}

bool mission_result_layout(Ui& ui, ShellCtx& ctx, const ShellCtx::ResultView& v, RetailGlue& rg, const RetailGlue::Scene& sc) {
    const campaign::MissionInfo& m = *v.mission;
    chrome(ui, ctx, "", kChromeBare, "");
    ui.fill(ui.view(), theme::Rgb{0, 0, 0});
    const long long secs = ctx.ticks_per_second() > 0 ? v.ticks / ctx.ticks_per_second() : 0;
    char clock[32];
    std::snprintf(clock, sizeof clock, "%lld:%02lld", secs / 60, secs % 60);
    const std::string outcome = v.victory ? "VICTORY" : "DEFEAT";
    const MissionPanelRows* sp = v.victory && v.panel && v.panel->shown ? v.panel : nullptr;
    auto said = [sp](const char* key) -> const std::string* {
        if (!sp) return nullptr;
        auto it = sp->text.find(key);
        return it == sp->text.end() ? nullptr : &it->second;
    };
    std::string pic = v.victory ? (m.report_image.empty() ? m.loading_image : m.report_image) : (m.defeat_image.empty() ? m.loading_image : m.defeat_image);
    if (const std::string* bg = said("Background"))
        if (!bg->empty()) {
            std::string rel = *bg;
            std::replace(rel.begin(), rel.end(), '\\', '/');
            std::vector<std::string> roots;
            for (const std::string* known : {&m.report_image, &m.loading_image, &m.defeat_image}) {
                const std::size_t a = known->find(".sc2assets/");
                if (a != std::string::npos) roots.push_back(known->substr(0, a + 11));
            }
            roots.push_back("mods/liberty.sc2mod/base.sc2assets/");
            roots.push_back("mods/core.sc2mod/base.sc2assets/");
            roots.push_back("");
            for (const std::string& root : roots)
                if (ctx.data_image(root + rel)) {
                    pic = root + rel;
                    break;
                }
        }
    std::map<std::string, std::string> text = {{"VictoryTextLabel", outcome},
                                               {"TitleLabel", ""},
                                                     {"MissionTextLabel", m.title},
                                                     {"TimeTextLabel", clock},
                                                     {"AchievementHeadingLabel", "Objectives"},
                                                     {"RewardTitleLabel", ""},
                                                     {"RewardTextLabel", ""}};
    if (!v.victory) text["MissionTitleLabel"] = "MISSION FAILED:";
    const std::pair<const char*, const char*> from_script[] = {{"VictoryText", "VictoryTextLabel"},     {"MissionTitle", "MissionTitleLabel"},
                                                               {"MissionText", "MissionTextLabel"},     {"MissionTimeTitle", "TimeTitleLabel"},
                                                               {"MissionTimeText", "TimeTextLabel"},
                                                               {"RewardTitle", "RewardTitleLabel"},     {"RewardCredits", "RewardTextLabel"}};
    for (const auto& fs : from_script)
        if (const std::string* s = said(fs.first)) text[fs.second] = *s;
    if (std::string& sum = text["RewardTextLabel"]; sum.size() > 3 && sum.find_first_not_of("0123456789") == std::string::npos)
        for (std::size_t at = sum.size() - 3; at > 0; at = at > 3 ? at - 3 : 0) sum.insert(at, ",");
    const bool earned = sp && !sp->achievements.empty() && !mission_award_old();
    if (earned) {
        const std::string* title = said("AchievementsTitle");
        text["AchievementHeadingLabel"] = title && !title->empty() ? *title : rg.text("@UI/VictoryPanelAchievementHeading");
    }
    std::vector<std::string> skip = {"RestartPanel", "AchievementFrame0", "AchievementFrame1", "AchievementFrame2", "PlayAgainButton", "BlackMaskImage",
                                     "BackgroundPortrait"};
    for (const auto& t : text) skip.push_back(t.first);
    const float k = sc.scale();
    const int pad = int(20.0f * k);
    Rect close{0, 0, 0, 0};
    if (const int ci = rg.find(sc, "CloseButton", "MainPanel"); ci >= 0) close = frame_rect(rg.hit_rect(sc, ci));
    if (close.empty()) close = ui.at((layout::kCanvasW - 800.0f) / 2.0f, 1080.0f, 800.0f, 80.0f);
    Opts r;
    r.trigger = "Return to campaign";
    r.hint = "Back to the campaign missions.";
    Ui::BareLook bl;
    const bool leave = ui.bare_button("result/return", close, "Return to campaign", r, &bl);
    std::map<std::string, ui::FrameLook> looks;
    bool again = false;
    if (const int pi = ctx.can_play_again() ? rg.find(sc, "PlayAgainButton", "MainPanel") : -1; pi >= 0) {
        skip.erase(std::remove(skip.begin(), skip.end(), "PlayAgainButton"), skip.end());
        Opts o;
        o.trigger = "Continue to story";
        o.hint = "Play this mission once more.";
        Ui::BareLook seen;
        again = ui.bare_button("result/again", frame_rect(rg.hit_rect(sc, pi)), "Play again", o, &seen);
        looks["PlayAgainButton"].hover = seen.hover;
        looks["PlayAgainButton"].pressed = seen.pressed;
        looks["PlayAgainButton"].disabled = !seen.enabled;
    }
    {
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        lk.disabled = !bl.enabled;
        looks["CloseButton"] = lk;
    }
    const RetailGlue::Scene placed = victory_scene(rg, sc);
    paint_with_picture(ui, ctx, rg, sc, placed, pic, skip, looks);
    ui.focus_outline(close, bl.focused);
    if (const std::string* behind = said("SummaryBackground")) {
        summary_picture(ui, ctx, rg, sc, *behind);
        for (const char* front : {"SummaryHeadingLabel", "CloseButton"})
            if (const int i = rg.find(sc, front, "MainPanel"); i >= 0) paint_campaign_scene(ui, rg, placed, {}, looks, i);
    }
    const std::string won_word = text["VictoryTextLabel"];
    if (v.victory && rg.find(sc, "VictoryTextLabel") >= 0) {
        const Align left = Align::Left;
        victory_captions(ui, rg, sc, {{"VictoryTextLabel", won_word}}, &left);
        text.erase("VictoryTextLabel");
    }
    victory_captions(ui, rg, sc, text);
    if (earned) achievement_frames(ui, ctx, rg, sc, sp->achievements);
    if (const int i = rg.find(sc, "VictoryTextLabel"); i >= 0) ui.publish_region("result/mission_outcome", frame_rect(rg.px_rect(sc, i)), outcome);
    if (const int i = rg.find(sc, "AchievementBackgroundImage", "MainPanel"); i >= 0)
        ui.publish_region("result/objective_box", frame_rect(rg.px_rect(sc, i)));
    if (const int i = rg.find(sc, "MissionTextLabel"); i >= 0) ui.publish_region("result/mission_title", frame_rect(rg.px_rect(sc, i)), m.title);
    statistic_rows(ui, rg, sc, sp, clock);
    if (sp)
        for (const std::string& id : sp->uncounted) ui.publish_region("result/uncounted/" + id, Rect{}, id);
    if (const int hi = rg.find(sc, "AchievementHeadingLabel", "MainPanel"); hi >= 0) {
        const int ii = rg.find(sc, "AchievementInnerBackgroundImage", "MainPanel");
        const Rect hr = frame_rect(rg.px_rect(sc, hi));
        const Rect box = ii >= 0 ? frame_rect(rg.px_rect(sc, ii)) : Rect{hr.x0, hr.y1, hr.x1, hr.y1 + int(300.0f * k)};
        const int row = int(40.0f * k);
        int y = hr.y1 + int(15.0f * k);
        int idx = 0;
        const Align left = Align::Left, right = Align::Right;
        if (v.objectives && !earned)
            for (const MissionObjectiveRow& o : *v.objectives) {
                if (y + row > box.y1) break;
                const Rect name{box.x0 + pad, y, box.x1 - pad - int(180.0f * k), y + row};
                const Rect state{name.x1, y, box.x1 - pad, y + row};
                const theme::Rgb ink = objective_ink(o.state);
                retail_text(ui, rg, name, (o.primary ? "" : "Bonus: ") + o.name, "VictoryPanelStatisticText", false, nullptr, &left);
                retail_text(ui, rg, state, objective_word(o.state), "VictoryPanelStatisticText", false, &ink, &right);
                ui.publish_region("result/objective" + std::to_string(idx++), Rect{name.x0, y, state.x1, y + row},
                                  std::string(objective_word(o.state)) + ":" + o.name);
                y += row;
            }
    }
    if (again && ctx.play_mission_again()) {
        toasts(ui, ctx);
        return true;
    }
    if (leave || ui.enter_pending() || ui.escape_pending()) {
        ui.use_escape();
        ctx.leave_mission("Return to campaign");
    }
    toasts(ui, ctx);
    return true;
}

bool mission_result(Ui& ui, ShellCtx& ctx, const ShellCtx::ResultView& v) {
    const campaign::MissionInfo& m = *v.mission;
    if (!campaign_layout_old())
        if (RetailGlue* rg = ctx.retail()) {
            const RetailGlue::SkinScope terran(*rg, "Terr");
            if (const RetailGlue::Scene* sc = rg->scene("VictoryPanel/VictoryPanelTemplate", ui.view_w(), ui.view_h(), {"VictoryPanelTemplate", "MainPanel"}))
                return mission_result_layout(ui, ctx, v, *rg, *sc);
        }
    chrome(ui, ctx, "", kChromeBare, "ESC Campaign");
    const Rect vr = ui.at(L::kDisplay);
    ui.text(vr, v.victory ? "VICTORY" : "DEFEAT", v2::kDisplay, v.victory ? v2::kTextHi : v2::kTextMuted, Align::Centre);
    ui.publish_region("result/mission_outcome", vr, v.victory ? "VICTORY" : "DEFEAT");
    const int rule_w = ui.px(480.0f);
    ui.fill(Rect{(vr.x0 + vr.x1 - rule_w) / 2, vr.y1 + ui.px(4.0f), (vr.x0 + vr.x1 + rule_w) / 2, vr.y1 + ui.px(8.0f)}, v.victory ? v2::kAccent : v2::kLine3);
    const Rect title = ui.at(L::kMap);
    ui.text(title, m.title + "  -  " + plain_text(m.subtitle), v2::kBody, v2::kTextMuted, Align::Centre);
    ui.publish_region("result/mission_title", title, m.title);

    const Rect left = ui.at(64.0f, 264.0f, 1180.0f, 672.0f);
    ui.panel(left);
    const std::string& pic = v.victory ? (m.report_image.empty() ? m.loading_image : m.report_image) : (m.defeat_image.empty() ? m.loading_image : m.defeat_image);
    const Rect img = left.inset(ui.px(24.0f));
    ui.image(img, ctx.data_image(pic), draw::Fit::Contain, "No image");
    ui.publish_region("result/mission_image", img, pic);

    const Rect right = ui.at(1276.0f, 264.0f, 793.0f, 672.0f);
    ui.panel(right, "Objectives");
    const int pad = ui.px(24.0f), lh = ui.px(32.0f);
    int y = right.y0 + ui.px(72.0f);
    if (!v.objectives || v.objectives->empty())
        ui.text(Rect{right.x0 + pad, y, right.x1 - pad, y + lh}, "No objective was posted.", v2::kBody, v2::kTextMuted);
    else
        for (const MissionObjectiveRow& o : *v.objectives) {
            if (y + lh > right.y1 - pad) break;
            const std::string mark = o.state == 2 ? "[x] " : o.state == 3 ? "[-] " : "[ ] ";
            y += text_block(ui, Rect{right.x0 + pad, y, right.x1 - pad, right.y1 - pad}, mark + (o.primary ? "" : "Bonus: ") + o.name, v2::kBody, v2::kTextBody, lh) +
                 ui.px(8.0f);
        }
    {
        const long long s = ctx.ticks_per_second() > 0 ? v.ticks / ctx.ticks_per_second() : 0;
        char clock[48];
        std::snprintf(clock, sizeof clock, "Mission time %lld:%02lld", s / 60, s % 60);
        ui.text(Rect{right.x0 + pad, right.y1 - pad - lh, right.x1 - pad, right.y1 - pad}, clock, v2::kSmall, v2::kTextMuted);
    }

    Opts r;
    r.trigger = "Return to campaign";
    r.hint = "Back to the campaign missions.";
    if (ui.button("result/return", ui.at((layout::kCanvasW - 800.0f) / 2.0f, L::kMainMenu.y, 800.0f, L::kMainMenu.h), "Return to campaign", ButtonKind::Primary, r) ||
        ui.escape_pending()) {
        ui.use_escape();
        ctx.leave_mission("Return to campaign");
    }
    toasts(ui, ctx);
    return true;
}
}

Rect caption_in_band(Rect r, const ui::FontStyle& st, std::uint32_t view_h, RetailGlue* glue) {
    if (victory_caption_old() || !st.vjustify.empty()) return r;
    const float k = float(view_h) / RetailGlue::kRefH;
    ui::FontStyle sized = st;
    sized.height = std::max(8, int(std::lround(float(st.height > 0 ? st.height : 18) * k)));
    const int line = int(std::lround(glue ? font_line(*glue, sized, 1.25f) : float(sized.height) * 1.25f));
    if (r.h() > line) r.y0 += (r.h() - line) / 2;
    return r;
}

PictureCover over_picture(const RetailGlue& rg, const RetailGlue::Scene& sc, int border, const ui::Rect& picture, const std::vector<std::string>& skip) {
    PictureCover out;
    static const bool old = std::getenv("OMC_VICTORY_PICTURE_OVER_OLD") != nullptr;
    if (old || border < 0 || picture.w <= 0.0f || picture.h <= 0.0f) return out;
    const ui::Rect frame = rg.px_rect(sc, border);
    const int depth = sc.frames[std::size_t(border)].depth;
    int to = border + 1;
    while (to < int(sc.frames.size()) && sc.frames[std::size_t(to)].depth > depth) ++to;
    const auto within = [](const ui::Rect& a, const ui::Rect& b) { return a.x >= b.x - 1.0f && a.y >= b.y - 1.0f && a.x + a.w <= b.x + b.w + 1.0f && a.y + a.h <= b.y + b.h + 1.0f; };
    for (int i = 0; i < int(sc.frames.size());) {
        const ui::SolvedFrame& f = sc.frames[std::size_t(i)];
        const ui::Rect r = rg.px_rect(sc, i);
        const bool meets = r.w > 0.0f && r.h > 0.0f && r.x < picture.x + picture.w && picture.x < r.x + r.w && r.y < picture.y + picture.h && picture.y < r.y + r.h;
        const bool own = i >= border && i < to, gone = sc.props[std::size_t(i)].hidden || std::find(skip.begin(), skip.end(), f.name) != skip.end();
        if (!gone && (own || !meets || within(picture, r) || (i < border && !within(r, frame)))) {
            ++i;
            continue;
        }
        if (!gone) (i < border ? out.before : out.after).push_back(i);
        for (++i; i < int(sc.frames.size()) && sc.frames[std::size_t(i)].depth > f.depth;) ++i;
    }
    return out;
}

RetailGlue::Scene victory_scene(RetailGlue& rg, const RetailGlue::Scene& sc) {
    RetailGlue::Scene out = sc;
    if (victory_caption_old() || victory_heading_old()) return out;
    std::vector<int> buttons;
    for (std::size_t i = 0; i < out.frames.size() && i < out.props.size(); ++i) {
        ui::SolvedFrame& f = out.frames[i];
        while (!buttons.empty() && buttons.back() >= f.depth) buttons.pop_back();
        if (f.type == "Button") buttons.push_back(f.depth);
        if (f.type != "Label" || !buttons.empty() || !out.props[i].has_text) continue;
        const Rect r = frame_rect(rg.px_rect(sc, int(i))), in = caption_in_band(r, campaign_style(rg, out.props[i].style), std::uint32_t(RetailGlue::tall(sc.view_w, sc.view_h)), &rg);
        f.rect.y += float(in.y0 - r.y0) / sc.scale();
    }
    return out;
}

void victory_captions(Ui& ui, RetailGlue& rg, const RetailGlue::Scene& sc, const std::map<std::string, std::string>& text, const Align* align) {
    for (const auto& [name, s] : text) {
        const int i = rg.find(sc, name);
        const Rect r = i < 0 ? Rect{} : frame_rect(rg.px_rect(sc, i));
        if (r.empty()) continue;
        const int depth = sc.frames[std::size_t(i)].depth;
        for (std::size_t j = std::size_t(i) + 1; !s.empty() && !victory_caption_old() && j < sc.frames.size() && sc.frames[j].depth > depth; ++j)
            if (sc.frames[j].depth == depth + 1) paint_campaign_scene(ui, rg, sc, {}, {}, int(j));
        const std::string& style = sc.props[std::size_t(i)].style;
        const bool tall = !align && r.h() > int(float(ui.view_h()) * 0.06f), one = s.find("<n/>") == std::string::npos && s.find('\n') == std::string::npos &&
                                                                                  rg.text_width(plain_text(s), style, sc.scale()) * sc.scale() <= float(r.w());
        const bool wrap = tall && (!one || victory_heading_old());
        if (!s.empty()) retail_text(ui, rg, wrap ? r : in_band(ui, rg, r, style), s, style, wrap, nullptr, align);
        ui.publish_region("layout/" + name, r, s);
    }
}

bool screen_result(Ui& ui, ShellCtx& ctx) {
    const ShellCtx::ResultView v = ctx.result();
    if (!v.decided) return false;
    if (v.mission) {
        const bool lost = !lost_mission_rows(ctx.outcome(), true).empty();
        if (lost && !result_dialog_old() && ctx.result_over_match() && screen_result_windows(ui, ctx)) return true;
        return mission_result(ui, ctx, v);
    }
    if (!result_dialog_old() && ctx.result_over_match() && screen_result_dialog(ui, ctx)) return true;
    if (!score_glue_old() && screen_score_glue(ui, ctx)) return true;
    chrome(ui, ctx, "", kChromeBare, "ENTER Play again   ESC Main menu");
    ui.fluid_centred(L::kPlayAgain.x, L::kMainMenu.x + L::kMainMenu.w);

    const Rect vr = ui.at(L::kDisplay);
    ui.text(vr, v.victory ? "VICTORY" : v.draw ? "DRAW" : "DEFEAT", v2::kDisplay, v.victory ? v2::kTextHi : v2::kTextMuted, Align::Centre);
    const int rule_w = ui.px(480.0f);
    ui.fill(Rect{(vr.x0 + vr.x1 - rule_w) / 2, vr.y1 + ui.px(4.0f), (vr.x0 + vr.x1 + rule_w) / 2, vr.y1 + ui.px(8.0f)}, v.victory ? v2::kAccent : v2::kLine3);
    {
        const long long s = ctx.ticks_per_second() > 0 ? v.ticks / ctx.ticks_per_second() : 0;
        char clock[32];
        std::snprintf(clock, sizeof clock, "%lld:%02lld", s / 60, s % 60);
        ui.text(ui.at(L::kMap), v.map + "  -  " + clock + "  -  " + ShellSettings::speed_name(ctx.settings.game_speed()), v2::kBody, v2::kTextMuted, Align::Centre);
    }

    theme::Rgb tc0{}, tc1{};
    const bool have0 = ctx.player_color(ctx.own_seat(), tc0), have1 = ctx.player_color(ctx.rival_seat(), tc1);
    const bool many = v.players && v.players->size() > 2;
    if (many) {
        const std::vector<MatchPlayerCard>& ps = *v.players;
        std::vector<int> teams;
        for (const MatchPlayerCard& c : ps) teams.push_back(c.team);
        const std::vector<std::vector<int>> cols = team_columns(teams);
        const float x0 = L::kYourCard.x, x1 = L::kOpponentCard.x + L::kOpponentCard.w;
        const float y0 = L::kYourCard.y, h = L::kYourCard.h, gap = 32.0f;
        std::size_t deepest = 1;
        for (const auto& c : cols) deepest = std::max(deepest, c.size());
        const float col_w = (x1 - x0 - gap * float(cols.size() - 1)) / float(cols.size());
        const float card_h = (h - 12.0f * float(deepest - 1)) / float(deepest);
        const int seat = ctx.own_seat();
        const int you = std::size_t(seat) < ps.size() && ps[std::size_t(seat)].controller == MeleeSlot::Controller::Human ? seat : -1;
        for (std::size_t c = 0; c < cols.size(); ++c) {
            const float cx = x0 + (col_w + gap) * float(c);
            for (std::size_t k = 0; k < cols[c].size(); ++k) {
                const int p = cols[c][k];
                const MatchPlayerCard& pc = ps[std::size_t(p)];
                const Rect card = ui.at(cx, y0 + (card_h + 12.0f) * float(k), col_w, card_h);
                ui.panel(card);
                if (pc.won) ui.edge(card, v2::kAccent);
                ui.publish_region("result/player" + std::to_string(p), card, pc.won ? "WINNER" : "");
                theme::Rgb tc{};
                if (ctx.player_color(p, tc)) ui.fill(Rect{card.x0, card.y0, card.x0 + ui.px(8.0f), card.y1}, tc);
                std::string name = ctx.seat_name(p);
                if (p != you && pc.difficulty > 0) name += std::string(" - ") + ShellSettings::difficulty_name(pc.difficulty);
                const int pad = ui.px(24.0f);
                ui.text(Rect{card.x0 + pad, card.y0 + ui.px(12.0f), card.x1 - ui.px(12.0f), card.y0 + ui.px(48.0f)}, name, v2::kH3, pc.won ? v2::kTextHi : v2::kTextMuted);
                ui.text(Rect{card.x0 + pad, card.y0 + ui.px(52.0f), card.x1 - ui.px(12.0f), card.y0 + ui.px(80.0f)}, race_word(pc.race), v2::kBody, v2::kTextBody);
                if (pc.won && card.h() > ui.px(110.0f))
                    ui.text(Rect{card.x0 + pad, card.y0 + ui.px(84.0f), card.x1 - ui.px(12.0f), card.y0 + ui.px(108.0f)}, "WINNER", v2::kLabel, v2::kOk);
            }
        }
    }
    if (!many) {
        const Rect card = ui.at(L::kYourCard);
        ui.panel(card);
        if (v.victory) ui.edge(card, v2::kAccent);
        const Rect frame = v.victory ? ui.at(L::kPortrait170x258) : ui.at(L::kPortrait170x258.x + 22, L::kPortrait170x258.y + 33, 125, 191);
        ui.portrait(frame, ctx.player_portrait(), have0 ? &tc0 : nullptr);
        ui.publish_region("result/you_portrait", frame);
        const Rect nr = ui.at(L::kName);
        ui.text(nr, ctx.seat_name(ctx.own_seat()), v2::kH3, v.victory ? v2::kTextHi : v2::kTextMuted);
        ui.text(Rect{nr.x0, nr.y1 + ui.px(12.0f), nr.x1, nr.y1 + ui.px(40.0f)}, race_word(v.race[0]), v2::kBody, v2::kTextBody);
        if (v.victory) ui.text(Rect{nr.x0, nr.y1 + ui.px(56.0f), nr.x1, nr.y1 + ui.px(80.0f)}, "WINNER", v2::kLabel, v2::kOk);
    }
    if (!many) {
        const Rect card = ui.at(L::kOpponentCard);
        ui.panel(card);
        if (!v.victory && !v.draw) ui.edge(card, v2::kAccent);
        const Rect frame = v.victory || v.draw ? ui.at(L::kPortrait125x191) : ui.at(L::kPortrait125x191.x, L::kPortrait170x258.y, 170, 258);
        ui.image(frame, ctx.ai_avatar(), draw::Fit::Contain, "A.I.", 1.0f);
        if (have1) ui.fill(Rect{frame.x0, frame.y1, frame.x1, frame.y1 + ui.px(6.0f)}, tc1);
        ui.publish_region("result/ai_portrait", frame);
        const Rect base = ui.at(L::kName2);
        const Rect nr{frame.x1 + ui.px(24.0f), base.y0, base.x1, base.y1};
        std::string name = ctx.seat_name(ctx.rival_seat());
        if (v.tier > 0 && name == "A.I.") name += std::string(" - ") + ShellSettings::difficulty_name(v.tier);
        ui.text(nr, name, v2::kH3, v.victory || v.draw ? v2::kTextMuted : v2::kTextHi);
        ui.text(Rect{nr.x0, nr.y1 + ui.px(12.0f), nr.x1, nr.y1 + ui.px(40.0f)}, race_word(v.race[1]), v2::kBody, v2::kTextBody);
        if (!v.victory && !v.draw) ui.text(Rect{nr.x0, nr.y1 + ui.px(56.0f), nr.x1, nr.y1 + ui.px(80.0f)}, "WINNER", v2::kLabel, v2::kOk);
    }

    {
        const Rect t = ui.at(L::kScoreTable);
        ui.panel(t);
        ui.publish_region("result/score", t);
        const std::vector<ScoreRow>& rows = *v.score;
        const int head = ui.px(44.0f), rh = ui.px(40.0f), pad = ui.px(24.0f);
        const int bar_w = ui.px(400.0f), val_w = ui.px(220.0f);
        const int bx0 = (t.x0 + t.x1 - bar_w) / 2 + ui.px(120.0f);
        if (rows.empty()) {
            ui.text(t, "No score was recorded for this match.", v2::kBody, v2::kTextMuted, Align::Centre);
        } else {
            ui.text(Rect{bx0 - val_w, t.y0, bx0 - pad, t.y0 + head}, "YOU", v2::kLabel, v2::kTextMuted, Align::Right);
            ui.text(Rect{bx0 + bar_w + pad, t.y0, bx0 + bar_w + val_w, t.y0 + head}, many ? "PLAYER 2" : "OPPONENT", v2::kLabel, v2::kTextMuted);
            ui.fill(Rect{t.x0, t.y0 + head - std::max(1, ui.px(2.0f)), t.x1, t.y0 + head}, v2::kLine1);
            const int shown = std::min(int(rows.size()), (t.h() - head) / std::max(1, rh));
            for (int i = 0; i < shown; ++i) {
                const ScoreRow& r = rows[std::size_t(i)];
                const int y0 = t.y0 + head + rh * i, y1 = y0 + rh;
                ui.text(Rect{t.x0 + pad, y0, bx0 - val_w, y1}, r.publish_name.empty() ? r.id : r.publish_name, v2::kBody, v2::kTextBody);
                ui.text(Rect{bx0 - val_w, y0, bx0 - pad, y1}, std::to_string(r.value[0]), v2::kBody, v2::kTextHi, Align::Right);
                ui.text(Rect{bx0 + bar_w + pad, y0, bx0 + bar_w + val_w, y1}, std::to_string(r.value[1]), v2::kBody, v2::kTextHi);
                const Rect bar{bx0, y0 + rh / 2 - ui.px(6.0f), bx0 + bar_w, y0 + rh / 2 + ui.px(6.0f)};
                ui.fill(bar, v2::kSurface3);
                const long long a = std::max(0, r.value[0]), b = std::max(0, r.value[1]);
                if (a + b > 0) {
                    const int split = bar.x0 + int(a * bar.w() / (a + b));
                    ui.fill(Rect{bar.x0, bar.y0, split, bar.y1}, have0 ? tc0 : v2::kTextBody);
                    ui.fill(Rect{split, bar.y0, bar.x1, bar.y1}, have1 ? tc1 : v2::kAccent);
                }
            }
        }
    }

    {
        Opts o;
        o.trigger = "PlayAgainButton";
        o.hint = "The same setup again.";
        if (ui.button("PlayAgainButton", ui.at(L::kPlayAgain), "Play again", ButtonKind::Primary, o) && !ctx.start_selected_match("PlayAgainButton"))
            ctx.fx.toast("The match could not be started.", true);
        Opts c;
        c.trigger = ctx.custom_match() ? "ChangeCustomButton" : "ChangeSetupButton";
        c.hotkey = 'S';
        c.hint = ctx.custom_match() ? "Back to the custom game setup." : "Back to the skirmish setup.";
        if (ui.button("ChangeSetupButton", ui.at(L::kChangeSetup), "Change setup", ButtonKind::Normal, c)) ctx.router.follow(c.trigger);
        std::error_code ec;
        if (!v.replay.empty() && std::filesystem::exists(omc::platform::u8path(v.replay), ec)) {
            Opts w;
            w.trigger = "WatchReplayButton";
            w.hotkey = 'W';
            w.hint = "Watch the recording of this match.";
            if (ui.button("WatchReplayButton", ui.at(L::kWatchReplay), "Watch replay", ButtonKind::Normal, w) && !ctx.watch_replay(v.replay, "WatchReplayButton"))
                ctx.fx.toast("That recording could not be read.", true);
        }
        Opts m;
        m.trigger = "Leave";
        m.hint = "Back to the main menu (Esc).";
        if (ui.button("MainMenuButton", ui.at(L::kMainMenu), "Main menu", ButtonKind::Normal, m)) ctx.router.follow("Leave");
    }
    toasts(ui, ctx);
    return true;
}

}
