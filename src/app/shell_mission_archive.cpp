#include "omc/app/shell_mission_archive.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "omc/app/front_end.hpp"
#include "omc/core/install_ids.hpp"
#include "omc/app/panel_label.hpp"
#include "omc/app/profile_data.hpp"
#include "omc/app/shell_mission_panel.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/shell_screens.hpp"
#include "omc/casc/storage.hpp"
#include "omc/data/strings.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::app::shell {

namespace {

constexpr const char* kPanel = "BattleReportPanel/BattleReportPanelTemplate";
constexpr const char* kPanelRoot = "BattleReportPanelTemplate";
constexpr const char* kItem = "BattleReportPanel/BattleReportListBoxItem";

std::string lower_text(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string upper_case(std::string s) {
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string with_token(std::string s, const std::string& token, const std::string& value) {
    if (const std::size_t at = s.find(token); at != std::string::npos) s.replace(at, token.size(), value);
    return s;
}

void rename_all(std::string& s, const std::string& from, const std::string& to) {
    for (std::size_t p = 0; (p = s.find(from, p)) != std::string::npos; p += to.size()) s.replace(p, from.size(), to);
}

theme::Rgb colour_of(const std::string& hex, theme::Rgb fallback) {
    if (hex.size() != 6) return fallback;
    char* end = nullptr;
    const unsigned long v = std::strtoul(hex.c_str(), &end, 16);
    if (end != hex.c_str() + 6) return fallback;
    return theme::Rgb{std::uint8_t(v >> 16), std::uint8_t(v >> 8), std::uint8_t(v)};
}

struct ArchiveData {
    const casc::Storage* store = nullptr;
    std::string root;
    MissionArchiveArt art;
    std::map<campaign::MissionId, std::string> icon_paths;
    std::string best_time;
};

const ArchiveData& archive_data(const casc::Storage& store, const campaign::CampaignFlow& flow) {
    static ArchiveData d;
    if (d.store == &store && d.root == flow.root) return d;
    d = ArchiveData{};
    d.store = &store;
    d.root = flow.root;
    d.art = mission_archive_art(mission_campaign_scripts(store, flow.root));
    for (const auto& [id, file] : d.art.icons) d.icon_paths[id] = mission_asset_path(store, flow, file);
    try {
        data::StringTable t;
        t.load(store.read_by_name(flow.root + "/" + install_ids::kLocalePackage + "/LocalizedData/GameStrings.txt"));
        if (const std::string* s = t.find(install_ids::kBestTimeString)) d.best_time = *s;
    } catch (const std::exception&) {
    }
    return d;
}

bool labels_old() {
    static const bool old = std::getenv("OMC_MISSION_LABELS_OLD") != nullptr;
    return old;
}

constexpr float kKindLift = 11.0f, kNameLift = 4.0f;

float label_alpha(const RetailGlue::Scene& sc, int i) {
    if (i < 0 || labels_old()) return 1.0f;
    const ui::PaintProps& p = sc.props[std::size_t(i)];
    return std::clamp(p.alpha * p.group_alpha, 0.0f, 1.0f);
}

template <class Draw>
void faded(Ui& ui, Rect r, float alpha, const Draw& draw) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || alpha >= 0.999f) return draw();
    const int y0 = std::clamp(r.y0 - r.h(), 0, int(ui.view_h())), y1 = std::clamp(r.y1 + r.h(), y0, int(ui.view_h()));
    const std::size_t from = std::size_t(y0) * ui.view_w() * 4, to = std::size_t(y1) * ui.view_w() * 4;
    if (to > out->size()) return draw();
    const std::vector<std::uint8_t> under(out->begin() + std::ptrdiff_t(from), out->begin() + std::ptrdiff_t(to));
    draw();
    for (std::size_t i = from; i < to; ++i) {
        const std::uint8_t was = under[i - from];
        if ((*out)[i] != was) (*out)[i] = std::uint8_t(std::lround(float(was) + float(int((*out)[i]) - int(was)) * alpha));
    }
}

struct Window {
    Ui& ui;
    ShellCtx& ctx;
    RetailGlue& rg;
    const RetailGlue::Scene& sc;
    float k = 1.0f;

    int find(const std::string& name, const std::string& parent = std::string()) const { return rg.find(sc, name, parent); }

    Rect rect(int i) const { return i < 0 ? Rect{} : frame_rect(rg.px_rect(sc, i)); }

    Rect rect(const std::string& name, const std::string& parent = std::string()) const { return rect(find(name, parent)); }

    std::string text_of(const std::string& ref, const std::string& fallback) const {
        const std::string s = rg.text(ref);
        return s.empty() ? fallback : s;
    }

    std::string style(const std::string& name, const std::string& parent = std::string()) const {
        const int i = find(name, parent);
        return i < 0 ? std::string() : sc.props[std::size_t(i)].style;
    }

    void text(Rect r, const std::string& s, const std::string& style_name, const theme::Rgb* ink = nullptr, const Align* align = nullptr,
              bool wrap = false, float alpha = 1.0f) const {
        if (!r.empty()) faded(ui, r, alpha, [&] { retail_text(ui, rg, r, s, style_name, wrap, ink, align); });
    }

    float alpha(const std::string& name, const std::string& parent = std::string()) const { return label_alpha(sc, find(name, parent)); }

    void label(const std::string& name, const std::string& s) const {
        text(rect(name), s, style(name), nullptr, nullptr, false, alpha(name));
    }

    int line(const std::string& style_name) const {
        ui::FontStyle st = campaign_style(rg, style_name);
        st.height = std::max(8, int(std::lround(float(st.height > 0 ? st.height : 18) * RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH)));
        return int(std::lround(font_line(rg, st, 1.25f)));
    }

    void art(Rect r, const std::string& texture, ui::SliceKind kind, int state, int states, theme::Rgb tint, bool additive, float alpha = 1.0f) const {
        std::vector<std::uint8_t>* out = ui.canvas();
        if (!out || r.empty()) return;
        const ui::PaintImage img = rg.image(texture);
        if (!img.ok()) return;
        ui::PaintTarget t;
        t.rgba = out;
        t.w = ui.view_w();
        t.h = ui.view_h();
        if (kind == ui::SliceKind::Border) ui::blit_border(t, r.x0, r.y0, r.x1, r.y1, img, false, k, tint.r, tint.g, tint.b, alpha, additive, state, states);
        else ui::blit_frame(t, r.x0, r.y0, r.x1, r.y1, img, kind, true, k, tint.r, tint.g, tint.b, alpha, additive, state, states);
    }
};

int picked_row(ShellCtx& ctx, const std::vector<MissionArchiveRow>& rows) {
    int sel = -1;
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (ctx.picked_mission() && rows[i].id == ctx.picked_mission()->id) sel = int(i);
    if (sel < 0 && !rows.empty()) {
        sel = 0;
        ctx.pick_mission(rows.front().id);
    }
    return sel;
}

RetailGlue::Scene centred_plate(const Window& w, Rect& title_r) {
    const RetailGlue::Scene* sc = &w.sc;
    RetailGlue& rg = w.rg;
    RetailGlue::Scene shown = *sc;
    const int plate = w.find("TitleBackgroundImage"), border = w.find("BorderImage");
    if (plate >= 0 && border >= 0 && w.find("TitleLabel") >= 0) {
        const ui::Rect& frame = sc->frames[std::size_t(border)].rect;
        const float middle = frame.x + frame.w * 0.5f;
        const float half = float(rg.image(sc->props[std::size_t(plate)].layer[0].texture).w) * 0.5f;
        ui::Rect& r = shown.frames[std::size_t(plate)].rect;
        r.x = middle - half;
        r.w = half * 2.0f;
        title_r.x0 = int(std::lround((middle - half) * w.k));
        title_r.x1 = int(std::lround((middle + half) * w.k));
        title_r.y1 = title_r.y0 + w.line(w.style("TitleLabel"));
    }
    return shown;
}

void paint_backdrop(const Window& w, const RetailGlue::Scene& shown) {
    Ui& ui = w.ui;
    UiState& st = ui.state();
    ui.fill(ui.view(), theme::Rgb{0, 0, 0});
    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        const auto look = [&st](const std::string& owner) {
            ui::FrameLook l;
            if (owner == "CloseButton" && st.hot == "archive/close") l.hover = 1.0f;
            return l;
        };
        const auto skip = [](const ui::SolvedFrame& f) {
            if (f.type == "Label" || f.type == "CutsceneFrame" || f.type == "Model") return true;
            for (const char* n : {"BattleReportListBox", "DifficultyButton", "AchievementFrame", "PlaySceneButton", "TextBackgroundImage", "SummaryImage"}) {
                const std::string name = n;
                const bool exact = name == "SummaryImage";
                if (exact ? f.name == name : f.name.rfind(name, 0) == 0 || f.parent.rfind(name, 0) == 0) return true;
            }
            return false;
        };
        w.rg.paint(shown, *out, ui.view_w(), ui.view_h(), look, skip);
    }
}

void draw_heading(const Window& w, const Rect& title_r, const std::string& title, const std::pair<int, int>& count) {
    Ui& ui = w.ui;
    const Align middle_align = Align::Centre;
    w.text(title_r, title, w.style("TitleLabel"), nullptr, &middle_align, false, w.alpha("TitleLabel"));
    ui.publish_region("archive/title", title_r, title);
    w.label("SelectBattleReportHeadingLabel", w.text_of("@UI/BattleReportPanelSelectHeading", "SELECT A MISSION:"));
    w.label("MissionsCompletedHeadingLabel", w.text_of("@UI/BattleReportPanelMissionsCompletedHeading", "MISSIONS COMPLETED:"));
    const std::string counter = with_token(with_token(w.text_of("@UI/BattleReportPanelMissionsCompleted", "%completedMissons% / %totalMissions%"),
                                                      "%completedMissons%", std::to_string(count.first)),
                                           "%totalMissions%", std::to_string(count.second));
    w.label("MissionsCompletedLabel", counter);
    ui.publish_region("archive/count", w.rect("MissionsCompletedLabel"), counter);
}

int draw_list(const Window& w, const campaign::CampaignFlow& flow, const ArchiveData& data, const std::vector<MissionArchiveRow>& rows, int sel) {
    Ui& ui = w.ui;
    ShellCtx& ctx = w.ctx;
    RetailGlue* rg = &w.rg;
    const theme::Rgb white{255, 255, 255};
    const theme::Rgb row_back = colour_of(rg->constant("BattleReportListBoxItemNormalBackgroundMission"), white);
    const theme::Rgb row_icon = colour_of(rg->constant("BattleReportListBoxItemNormalButtonBackgroundMission"), white);
    const theme::Rgb row_text = colour_of(rg->constant("BattleReportListBoxItemNormalTextMission"), white);
    const theme::Rgb row_picked = colour_of(rg->constant("BattleReportListBoxItemSelectedTextMission"), white);
    const theme::Rgb row_type = colour_of(rg->constant("BattleReportListBoxItemNormalTypeMission"), white);
    const std::string type_mission = w.text_of("@UI/BattleReportPanelTypeMission", "Mission");
    const float item_h = rg->template_value(kPanel, "BattleReportListBox", "ItemHeight", 75.0f);
    const float item_gap = rg->template_value(kPanel, "BattleReportListBox", "ItemGap", -10.0f);
    const Rect viewport = w.rect("BattleReportListBox");
    const int item_px = std::max(1, int(std::lround(item_h * w.k)));
    const int pitch = std::max(1, ui.touch_row(int(std::lround((item_h + item_gap) * w.k))));
    const RetailGlue::Scene* item = rg->scene(kItem, ui.view_w(), ui.view_h(), "archive", [item_h](ui::Frame& root) {
        root.props.push_back(core::XmlNode{"Width", {{"val", "480"}}, {}, {}});
        root.props.push_back(core::XmlNode{"Height", {{"val", std::to_string(int(item_h))}}, {}, {}});
    });
    int moved = sel;
    const Ui::Range rg_rows = ui.list("archive/list", viewport, int(rows.size()), pitch, std::max(item_px, pitch), 1, moved);
    int clicked = -1;
    for (int i = rg_rows.first; i < rg_rows.first + rg_rows.count; ++i) {
        const MissionArchiveRow& row = rows[std::size_t(i)];
        const campaign::MissionInfo* m = flow.mission(row.id);
        if (!m) continue;
        const Rect slot = ui.list_item_rect(i);
        const std::string named = upper_case(m->title);
        Ui::BareLook look;
        Opts o;
        o.hint = plain_text(m->subtitle);
        if (ui.bare_button("campaign/mission/" + row.id, slot, m->title, o, &look)) clicked = i;
        if (slot.y0 < viewport.y0 - 1 || slot.y0 + item_px > viewport.y1 + pitch / 4 || !item) continue;
        const bool picked = i == sel;
        const bool lit = picked || look.hover > 0.5f || look.focused;
        const auto part = [&](const char* name) {
            const int j = rg->find(*item, name);
            if (j < 0) return Rect{};
            const Rect root = frame_rect(rg->px_rect(*item, 0)), r = frame_rect(rg->px_rect(*item, j));
            return Rect{slot.x0 + r.x0 - root.x0, slot.y0 + r.y0 - root.y0, slot.x0 + r.x1 - root.x0, slot.y0 + r.y1 - root.y0};
        };
        const Rect back{slot.x0, slot.y0, slot.x1, slot.y0 + item_px};
        w.art(back, lit ? "@@UI/BattleReportListBoxBackgroundHover" : "@@UI/BattleReportListBoxBackgroundNormal", ui::SliceKind::Border, picked ? 1 : 0, 2,
              row_back, true);
        Rect frame = part("NormalButtonBackgroundImage");
        w.art(frame, lit ? "@@UI/BattleReportListBoxImageBackgroundHover" : "@@UI/BattleReportListBoxImageBackgroundNormal", ui::SliceKind::Border,
              picked ? 1 : 0, 2, row_icon, true);
        const auto path = data.icon_paths.find(row.id);
        if (path != data.icon_paths.end() && !frame.empty()) ui.picture(frame.inset(std::max(1, int(std::lround(3.0f * w.k)))), ctx.data_image(path->second), draw::Fit::Cover);
        Rect name_r = part("TextLabel"), type_r = part("TypeLabel");
        name_r.x1 = type_r.x1 = back.x1 - int(std::lround(10.0f * w.k));
        const int j = rg->find(*item, "TextLabel"), t = rg->find(*item, "TypeLabel");
        if (j >= 0 && t >= 0) {
            name_r.y1 = name_r.y0 + w.line(item->props[std::size_t(j)].style);
            type_r.y0 = name_r.y1;
            type_r.y1 = type_r.y0 + w.line(item->props[std::size_t(t)].style);
        }
        if (j >= 0) w.text(name_r, named, item->props[std::size_t(j)].style, picked ? &row_picked : &row_text, nullptr, false, label_alpha(*item, j));
        if (t >= 0) w.text(type_r, row.playable ? type_mission : type_mission + " - not playable", item->props[std::size_t(t)].style, &row_type, nullptr, false,
                        label_alpha(*item, t));
    }
    ui.list_end();
    return clicked >= 0 ? clicked : moved;
}

void draw_summary(const Window& w, const campaign::MissionInfo& m) {
    Ui& ui = w.ui;
    ShellCtx& ctx = w.ctx;
    const theme::Rgb white{255, 255, 255};
    const Rect frame = w.rect("SummaryImageBackgroundImage");
    const Rect pic = frame.inset(std::max(1, int(std::lround(6.0f * w.k))));
    const std::string& picture = m.report_image.empty() ? m.loading_image : m.report_image;
    ui.picture(pic, ctx.data_image(picture), draw::Fit::Cover);
    ui.publish_region("archive/picture", pic, picture);
    w.art(w.rect("SummaryTextBackgroundImage"), "@@UI/BattleReportPanelSummaryTextBackground", ui::SliceKind::Border, 0, 1, white, true);
    Rect heading = w.rect("SummaryTextLabel");
    heading.y0 = heading.y1 - w.line(w.style("SummaryTextLabel"));
    Rect kind = w.rect("SummaryTypeLabel");
    kind.y1 = heading.y0 + int(std::lround(10.0f * w.k));
    kind.y0 = kind.y1 - w.line(w.style("SummaryTypeLabel"));
    if (!labels_old()) {
        const int name_up = int(std::lround(kNameLift * w.k)), kind_up = int(std::lround(kKindLift * w.k));
        heading.y0 -= name_up, heading.y1 -= name_up;
        kind.y0 -= kind_up, kind.y1 -= kind_up;
    }
    w.text(kind, w.text_of("@UI/BattleReportPanelTypeMissionCaps", "MISSION"), w.style("SummaryTypeLabel"), nullptr, nullptr, false,
           w.alpha("SummaryTypeLabel"));
    w.text(heading, upper_case(m.title), w.style("SummaryTextLabel"), nullptr, nullptr, false, w.alpha("SummaryTextLabel"));
    ui.publish_region("archive/kind", kind, "MISSION");
    ui.publish_region("archive/name", heading, m.title);
}

void drain_colour(Ui& ui, const Rect& r) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out) return;
    const int x0 = std::max(0, r.x0), x1 = std::min(int(ui.view_w()), r.x1), y1 = std::min(int(ui.view_h()), r.y1);
    for (int y = std::max(0, r.y0); y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            std::uint8_t* p = out->data() + (std::size_t(y) * std::size_t(ui.view_w()) + std::size_t(x)) * 4;
            p[0] = p[1] = p[2] = std::uint8_t((p[0] * 77 + p[1] * 150 + p[2] * 29) >> 8);
        }
}

void draw_achievements(const Window& w, const std::vector<std::string>& ids) {
    Ui& ui = w.ui;
    ShellCtx& ctx = w.ctx;
    std::vector<const AchievementDef*> defs;
    for (const std::string& id : ids)
        for (const AchievementDef& d : ctx.achievements().all())
            if (d.id == id) defs.push_back(&d);
    for (std::size_t a = 0; a < defs.size() && a < 3; ++a) {
        AchievementDef d = *defs[a];
        const std::string owner = "AchievementFrame" + std::to_string(a);
        const Rect box = w.rect(owner);
        const bool earned = ctx.settings.achievement_earned(d.id);
        const std::string progress = award_progress(ctx.settings, d);
        if (award_hidden(d, earned)) {
            d.name = kHiddenAward;
            d.description = kHiddenAwardText;
            d.icon = "ui_achievement";
        } else if (!progress.empty()) d.description += " (" + progress + ")";
        const bool plain = earned && !labels_old();
        const theme::Rgb tint = plain ? theme::Rgb{255, 255, 255} : earned ? theme::Rgb{90, 235, 130} : theme::Rgb{150, 155, 160};
        const int pad = int(std::lround(24.0f * w.k));
        ui.fill(box.inset(pad), plain ? theme::Rgb{8, 62, 46} : earned ? theme::Rgb{8, 58, 30} : theme::Rgb{30, 34, 38}, 190);
        w.art(box, "@@UI/AchievementFrameBorder", ui::SliceKind::EndCap, 0, 1, tint, false);
        const Rect icon = w.rect("IconImage", owner);
        const IconAtlas::Icon* img = ctx.achievement_image(d.icon);
        if (img && img->ok()) ui.stretch(icon, img, earned ? 255 : 110);
        const theme::Rgb ink = earned ? theme::Rgb{235, 255, 240} : theme::Rgb{170, 180, 185};
        const Rect name_r = w.rect("NameLabel", owner);
        const theme::Rgb* own = plain ? nullptr : &ink;
        w.text(name_r, d.name, w.style("NameLabel", owner), own);
        Rect body = w.rect("DescriptionLabel", owner);
        body.y0 = name_r.y1;
        body.y1 = box.y1 - int(std::lround(20.0f * w.k));
        w.text(body, plain_text(d.description), w.style("DescriptionLabel", owner), own, nullptr, true);
        const Align centre = Align::Centre;
        w.text(w.rect("PointsLabel", owner), std::to_string(d.points), w.style("PointsLabel", owner), own, &centre);
        if (!earned && !mission_award_old()) drain_colour(ui, box);
        ui.publish_region("archive/icon_of_achievement" + std::to_string(a), icon, d.icon + (img && img->ok() ? "" : "|missing"));
        ui.publish_region("archive/achievement" + std::to_string(a), box,
                          std::string(earned ? "done|" : "open|") + d.name + "|" + std::to_string(d.points));
    }
}

int draw_difficulties(const Window& w, const MissionArchiveRow& row, const std::vector<CampaignRecord>& records, const ArchiveData& data) {
    Ui& ui = w.ui;
    ShellCtx& ctx = w.ctx;
    RetailGlue* rg = &w.rg;
    UiState& st = ui.state();
    const theme::Rgb white{255, 255, 255};
    int level = 0;
    const auto level_name = [&](int l) {
        return w.text_of("@UI/Difficulty0" + std::to_string(l) + "Campaign", std::string(l == 1 ? "CASUAL" : l == 2 ? "NORMAL" : l == 3 ? "HARD" : "BRUTAL"));
    };
    int hardest = 0;
    int best[5] = {-1, -1, -1, -1, -1};
    for (const CampaignRecord& r : records)
        if (r.mission == row.id) {
            hardest = std::max(hardest, r.difficulty);
            best[r.difficulty] = r.seconds;
        }
    w.label("HardestDifficultyCompletedHeadingLabel", w.text_of("@UI/BattleReportPanelHardestDifficultyCompleted", "Hardest Difficulty Completed:"));
    const std::string hardest_name = !row.playable ? "NOT PLAYABLE" : hardest ? level_name(hardest) : "-";
    w.label("HardestDifficultyCompletedTextLabel", hardest_name);
    ui.publish_region("archive/hardest", w.rect("HardestDifficultyCompletedTextLabel"), hardest_name);

    const bool open = row.playable && ctx.mission_open(row.id);
    for (int i = 0; i < 4; ++i) {
        const std::string owner = "DifficultyButton" + std::to_string(i);
        const Rect r = w.rect(owner);
        const bool won = best[i + 1] >= 0;
        const std::string label = with_token(won ? w.text_of("@UI/BattleReportPanelReplayDifficulty", "Replay %difficultyLevel%")
                                                 : w.text_of("@UI/BattleReportPanelPlayDifficulty", "Play %difficultyLevel%"),
                                             "%difficultyLevel%", level_name(i + 1));
        Opts o;
        o.enabled = open;
        o.why_disabled = "This mission cannot be played here yet.";
        o.hint = "Start the mission on this difficulty.";
        Ui::BareLook look;
        if (ui.bare_button("archive/level" + std::to_string(i + 1), r, label, o, &look) && open) level = i + 1;
        const theme::Rgb tint = !open ? theme::Rgb{110, 115, 120}
                                      : won ? colour_of(rg->constant("BattleReportNormalDifficultyCompleted"), white)
                                            : colour_of(rg->constant("BattleReportNormalDifficultyAvailable"), white);
        const bool lit = open && (look.hover > 0.5f || look.focused);
        w.art(r, lit ? "@@UI/BattleReportPanelDifficultyButtonHover" : "@@UI/BattleReportPanelDifficultyButtonNormal", ui::SliceKind::Border,
              look.pressed ? 1 : 0, 2, tint, false);
        const Align centre = Align::Centre;
        const int mid = (r.y0 + r.y1) / 2;
        Rect top = r, under{r.x0, mid - int(std::lround(2.0f * w.k)), r.x1, r.y1};
        if (won && labels_old()) top.y1 = mid + int(std::lround(4.0f * w.k));
        else if (won) top = w.rect("PlayLabel", owner), under = w.rect("BestTimeLabel", owner);
        w.text(top, label, w.style("PlayLabel", owner), &tint, &centre, false, w.alpha("PlayLabel", owner));
        ui.publish_region("archive/label" + std::to_string(i + 1), top, label);
        if (won) {
            const theme::Rgb green{0, 255, 0};
            w.text(under, plain_text(data.best_time) + mission_time_text(best[i + 1]), w.style("BestTimeLabel", owner), &green, &centre, false,
                   w.alpha("BestTimeLabel", owner));
            ui.publish_region("archive/best" + std::to_string(i + 1), under, mission_time_text(best[i + 1]));
        }
    }
    if (open && ui.enter_pending() && st.focus.empty()) {
        ui.use_enter();
        level = ctx.campaign_difficulty();
    }
    return level;
}

bool draw_close(const Window& w) {
    Ui& ui = w.ui;
    bool close = false;
    {
        const Rect r = w.rect("NormalImage", "CloseButton");
        const std::string label = w.text_of("@UI/Close_Control", "CLOSE");
        Opts o;
        o.trigger = "CancelButton";
        Ui::BareLook look;
        close = ui.bare_button("archive/close", r, label, o, &look);
        const Align centre = Align::Centre;
        std::string style = w.style("Label", "CloseButton");
        w.text(r, label, style.empty() ? std::string("StandardButton") : style, nullptr, &centre);
        ui.focus_outline(r, look.focused);
    }
    UiState& st = ui.state();
    if (ui.escape_pending() && st.modal.empty()) {
        ui.use_escape();
        close = true;
    }
    return close;
}

}

MissionArchiveArt mission_archive_art(std::vector<std::string> scripts) {
    MissionArchiveArt out;
    const std::string call = "InitializeMapAchievementDataSingle(", tag = "_MapID_Map";
    for (const std::string& s : scripts)
        for (std::size_t p = 0; (p = s.find(call, p)) != std::string::npos;) {
            p += call.size();
            const std::size_t end = s.find(')', p), at = s.find(tag, p);
            if (end == std::string::npos) break;
            if (at == std::string::npos || at > end) continue;
            std::size_t n = at + tag.size();
            while (n < end && (std::isalnum(static_cast<unsigned char>(s[n])) || s[n] == '_')) ++n;
            std::vector<std::string>& list = out.achievements[lower_text(s.substr(at + tag.size(), n - at - tag.size()))];
            list.clear();
            for (std::size_t q = s.find('"', n); q != std::string::npos && q < end; q = s.find('"', q + 1)) {
                const std::size_t close = s.find('"', q + 1);
                if (close == std::string::npos || close > end) break;
                list.push_back(s.substr(q + 1, close - q - 1));
                q = close;
            }
        }
    for (std::string& s : scripts) {
        rename_all(s, "lp_loadingScreenImage", "lp_hiddenScreenImage");
        rename_all(s, "lp_battleReportIcon", "lp_loadingScreenImage");
    }
    for (const campaign::MissionInfo& m : campaign::mission_records(scripts))
        if (lower_text(m.loading_image).find(".dds") != std::string::npos) out.icons[m.id] = m.loading_image;
    return out;
}

std::vector<MissionArchiveRow> mission_archive_rows(const campaign::CampaignFlow& flow, const campaign::CompletedSet& done,
                                                    const std::vector<CampaignRecord>& records) {
    std::vector<MissionArchiveRow> open, won;
    for (const campaign::MissionInfo& m : flow.missions) {
        if (!m.mission) continue;
        const bool is_done = done.count(m.id) != 0, playable = !m.map_path.empty();
        if (is_done) won.push_back({m.id, true, playable});
        else if (flow.available(m.id, done)) open.push_back({m.id, false, playable});
    }
    const auto when = [&records](const campaign::MissionId& id) {
        for (std::size_t i = records.size(); i > 0; --i)
            if (records[i - 1].mission == id) return int(i);
        return 0;
    };
    static const bool order_old = std::getenv("OMC_ARCHIVE_ORDER_OLD") != nullptr;
    if (!order_old && !won.empty()) {
        const auto first = [&records](const campaign::MissionId& id) {
            std::size_t i = 0;
            while (i < records.size() && !(records[i].mission == id)) ++i;
            return i;
        };
        std::stable_sort(won.begin(), won.end(), [&first](const MissionArchiveRow& a, const MissionArchiveRow& b) { return first(a.id) < first(b.id); });
        return won;
    }
    std::reverse(won.begin(), won.end());
    std::stable_sort(won.begin(), won.end(), [&when](const MissionArchiveRow& a, const MissionArchiveRow& b) { return when(a.id) > when(b.id); });
    open.insert(open.end(), won.begin(), won.end());
    return open;
}

std::pair<int, int> mission_archive_count(const campaign::CampaignFlow& flow, const campaign::CompletedSet& done) {
    std::set<campaign::MissionId> missions;
    for (const campaign::MissionInfo& m : flow.missions)
        if (m.mission) missions.insert(m.id);
    int total = int(missions.size()), won = 0;
    for (const campaign::MissionId& id : missions) won += done.count(id) ? 1 : 0;
    for (const std::vector<campaign::MissionId>& branch : flow.branches) {
        int in = 0;
        for (const campaign::MissionId& id : branch) in += missions.count(id) ? 1 : 0;
        if (in > 1) total -= in - 1;
    }
    return {won, std::max(total, won)};
}

std::string mission_time_text(int seconds) {
    char buf[32];
    const int s = std::max(0, seconds);
    if (s >= 3600) std::snprintf(buf, sizeof buf, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else std::snprintf(buf, sizeof buf, "%d:%02d", s / 60, s % 60);
    return buf;
}

void achievement_frames(Ui& ui, ShellCtx& ctx, RetailGlue& rg, const RetailGlue::Scene& sc, const std::vector<std::string>& ids) {
    draw_achievements(Window{ui, ctx, rg, sc, sc.scale()}, ids);
}

bool mission_award_old() {
    static const bool old = std::getenv("OMC_MISSION_AWARD_OLD") != nullptr;
    return old;
}

void keep_awards(ShellSettings& settings, const std::vector<std::string>& awarded, long long when) {
    static const bool old = mission_award_old() || std::getenv("OMC_AWARD_AT_ONCE_OLD") != nullptr;
    if (!old)
        for (const std::string& id : awarded) settings.earn_achievement(id, when);
}

static void add_kept(const ShellSettings& settings, const AchievementTerm& t, bool all, std::map<std::string, std::int64_t>& counts) {
    for (const AchievementTerm& part : t.parts) add_kept(settings, part, all, counts);
    if (!all && !t.persist) return;
    const std::int64_t n = settings.award_count(t.id);
    if (n == 0) return;
    std::int64_t& have = counts[t.id];
    have = std::max(have, n);
}

void keep_award_counts(ShellSettings& settings, const AchievementCatalog& catalog, const std::map<std::string, std::int64_t>& counts, long long when) {
    static const bool old = std::getenv("OMC_AWARD_TERMS_OLD") != nullptr;
    if (old) return;
    for (const auto& [term, n] : counts) settings.keep_award_count(term, n);
    const auto earned = [&settings](const std::string& id) { return settings.achievement_earned(id); };
    std::map<std::string, std::int64_t> have = counts;
    for (const AchievementDef& d : catalog.all())
        for (const AchievementTerm& t : d.terms) add_kept(settings, t, false, have);
    for (bool more = true; more;) {
        more = false;
        for (const AchievementDef& d : catalog.all())
            if (!earned(d.id) && achievement_count(d, have, earned).done && settings.earn_achievement(d.id, when)) more = true;
    }
}

bool award_frames_old() { return campaign::native_switch("OMC_AWARD_FRAMES_OLD"); }

bool award_hidden(const AchievementDef& d, bool earned) { return d.cloaked && !earned && !award_frames_old(); }

std::string award_progress(const ShellSettings& settings, const AchievementDef& d) {
    static const bool old = std::getenv("OMC_AWARD_TERMS_OLD") != nullptr;
    if (old || !d.progress || d.terms.empty() || settings.achievement_earned(d.id)) return {};
    std::map<std::string, std::int64_t> counts;
    for (const AchievementTerm& t : d.terms) add_kept(settings, t, true, counts);
    const AchievementCount c = achievement_count(d, counts, [&settings](const std::string& id) { return settings.achievement_earned(id); });
    return std::to_string(c.have) + " / " + std::to_string(c.need);
}

bool mission_archive_old() {
    static const bool old = std::getenv("OMC_MISSION_ARCHIVE_OLD") != nullptr;
    return old;
}

bool screen_mission_archive(Ui& ui, ShellCtx& ctx) {
    RetailGlue* rg = ctx.retail();
    const std::vector<campaign::CampaignFlow>& flows = ctx.campaign_flows();
    const int ci = ctx.selected_campaign();
    if (!rg || ci < 0 || std::size_t(ci) >= flows.size()) return false;
    const RetailGlue::Scene* sc = rg->scene(kPanel, ui.view_w(), ui.view_h(), {kPanelRoot});
    if (!sc) return false;
    const campaign::CampaignFlow& flow = flows[std::size_t(ci)];
    const RetailGlue::SkinScope skin(*rg, "Terr");
    const Window w{ui, ctx, *rg, *sc, sc->scale()};

    campaign::CompletedSet done;
    for (const campaign::MissionInfo& m : flow.missions)
        if (ctx.mission_done(m.id)) done.insert(m.id);
    static std::vector<CampaignRecord> records;
    if (ui.input() || records.empty()) records = load_campaign_records();
    const std::vector<MissionArchiveRow> rows = mission_archive_rows(flow, done, records);
    const ArchiveData& data = archive_data(ctx.fe.storage(), flow);

    int sel = picked_row(ctx, rows);
    const std::string title = w.text_of("@UI/BattleReportPanelTitle", "MISSION ARCHIVES");
    Rect title_r = w.rect("TitleLabel");
    paint_backdrop(w, centred_plate(w, title_r));
    draw_heading(w, title_r, title, mission_archive_count(flow, done));

    const int moved = draw_list(w, flow, data, rows, sel);
    if (moved != sel && moved >= 0 && moved < int(rows.size())) {
        sel = moved;
        ctx.pick_mission(rows[std::size_t(sel)].id);
    }

    int level = 0;
    if (sel >= 0 && sel < int(rows.size())) {
        const MissionArchiveRow& row = rows[std::size_t(sel)];
        const campaign::MissionInfo& m = *flow.mission(row.id);
        draw_summary(w, m);
        if (const auto own = data.art.achievements.find(lower_text(m.map_name)); own != data.art.achievements.end()) draw_achievements(w, own->second);
        level = draw_difficulties(w, row, records, data);
    }

    const bool close = draw_close(w);
    if (close) ctx.router.follow("CancelButton");
    else if (level) {
        ctx.set_campaign_difficulty(level);
        if (!ctx.start_mission("Play / Start Mission")) ctx.fx.toast("The mission could not be started.", true);
    }
    toasts(ui, ctx);
    return true;
}

}
