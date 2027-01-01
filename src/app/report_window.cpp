#include "omc/app/report_window.hpp"

#include "omc/app/touch_reach.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/app/menu_ahead.hpp"
#include "omc/app/panel_label.hpp"
#include "omc/app/window_fit.hpp"
#include "omc/core/xml.hpp"

namespace omc::app {

namespace {

using campaign::StoryEntry;
using campaign::StoryExtra;
using campaign::StoryKind;
using campaign::StoryLine;
using campaign::StoryList;
using campaign::StoryNumber;
using campaign::StoryPanel;
using campaign::StoryPanels;
using campaign::StoryText;

constexpr const char* kTemplate = "BattleReportPanel/BattleReportPanelTemplate";
constexpr const char* kRowTemplate = "BattleReportPanel/BattleReportListBoxItem";
constexpr const char* kThumbTemplate = "CampaignTemplates/CampaignScrollBarButtonTemplate";
constexpr const char* kCloseText = "@UI/Close_Control";
constexpr const char* kRow = "ReportRow";
constexpr const char* kThumb = "ReportThumb";
constexpr const char *kTall = "row", *kGap = "gap", *kOpen = "open ";
constexpr int kDone = 1;
constexpr float kRail = 26.0f, kThumbHeight = 60.0f;
constexpr float kInset = 8.0f, kRowLine = 25.0f / 16.0f, kRestingType = 0.47f;
constexpr int kPlateOrder = 529, kPlainOrder = 512;

using LabelHeights = std::map<std::string, float>;

bool scene_entry(const StoryPanels& m, std::int32_t id) { return m.extra(id, StoryExtra::Scene) != 0; }

bool inside(const ui::Rect& r, float x, float y) { return r.w > 0.0f && x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

std::string with_token(std::string s, const std::string& token, const std::string& value) {
    if (const std::size_t at = s.find(token); at != std::string::npos) s.replace(at, token.size(), value);
    return s;
}

int number_after(const std::string& name, const std::string& stem) {
    if (name.size() <= stem.size() || name.compare(0, stem.size(), stem) != 0) return -1;
    return std::atoi(name.c_str() + stem.size());
}

std::uint32_t ink_of(const std::string& hex) { return hex.size() == 6 ? std::uint32_t(std::strtoul(hex.c_str(), nullptr, 16)) : 0xffffffu; }

void anchor(ui::Frame& f, const char* side, const std::string& relative, const char* pos, float offset) {
    f.props.push_back(core::XmlNode{"Anchor", {{"side", side}, {"relative", relative}, {"pos", pos}, {"offset", std::to_string(offset)}}, {}, {}});
}

void drop_anchors(ui::Frame& f) {
    f.props.erase(std::remove_if(f.props.begin(), f.props.end(), [](const core::XmlNode& n) { return n.name == "Anchor"; }), f.props.end());
}

void blank_art(ui::Frame& f, const char* name) {
    if (ui::Frame* art = panel_child(f, name)) panel_put_layer(*art, "Texture", "");
}

float value_of(const ui::Frame& f, const char* name, float fallback) {
    const core::XmlNode* p = f.prop(name);
    return p ? float(std::atof(p->attr_or("val", "").c_str())) : fallback;
}

float line_height(RetailGlue& glue, const std::string& style) {
    if (style == "BattleReportPanelListBoxText" || style == "BattleReportPanelListBoxType") return kRowLine * float(glue.style(style).height);
    return panel_line_units(glue, style);
}

bool height_open(const ui::Frame& f) {
    bool top = false, bottom = false;
    for (const core::XmlNode& n : f.props) {
        if (n.name == "Height") return false;
        if (n.name != "Anchor") continue;
        const std::string side = n.attr_or("side", "");
        top = top || side.empty() || side == "Top";
        bottom = bottom || side.empty() || side == "Bottom";
    }
    return !(top && bottom);
}

void open_labels(ui::Frame& f, LabelHeights& heights, bool set) {
    for (ui::Frame& c : f.children) {
        const std::string key = f.name + "/" + c.name;
        if (c.type == "Label" && height_open(c)) {
            if (!set) heights[key] = 0.0f;
            else if (const auto it = heights.find(key); it != heights.end() && it->second > 0.0f) panel_put(c, "Height", std::to_string(it->second));
        }
        open_labels(c, heights, set);
    }
}

}

bool ReportWindow::old() {
    const char* e = std::getenv("OMC_REPORT_WINDOW_OLD");
    return e && *e && *e != '0';
}

std::vector<std::int32_t> ReportWindow::rows(const StoryPanels& model) {
    std::vector<std::int32_t> out = model.visible_entries(0, StoryKind::Report);
    std::stable_sort(out.begin(), out.end(), [&](std::int32_t a, std::int32_t b) {
        return model.find(a)->number(StoryNumber::Order) > model.find(b)->number(StoryNumber::Order);
    });
    return out;
}

std::pair<int, int> ReportWindow::count(const StoryPanels& model) {
    std::pair<int, int> n{0, 0};
    for (const std::int32_t id : model.entries(StoryKind::Report)) {
        if (scene_entry(model, id) || !model.extra(id, StoryExtra::InTotal)) continue;
        ++n.second;
        if (model.find(id)->number(StoryNumber::State) == kDone) ++n.first;
    }
    return n;
}

void ReportWindow::close() {
    down_ = false;
    pressed_ = hover_ = Hot{};
    tag_.clear();
    first_ = 0;
    chosen_ = 0;
    kept_.forget();
}

void ReportWindow::scroll_to(int first) { first_ = std::clamp(first, 0, std::max(0, int(rows_.size()) - page_)); }

void ReportWindow::edit_rows(RetailGlue& glue, RetailGlue::Scene& scene, ui::Frame& root, const StoryPanels& model, const Page& at) {
    ui::Frame* list = panel_child(root, "BattleReportListBox");
    ui::Frame row;
    if (!list) return;
    const float tall = scene.marks[kTall] = value_of(*list, "ItemHeight", 75.0f), gap = scene.marks[kGap] = value_of(*list, "ItemGap", -10.0f), pitch = tall + gap;
    if (!glue.instance(kRowTemplate, row)) return;
    const bool over = int(at.rows.size()) > at.page;
    list->children.clear();
    for (int i = 0; i < at.page && std::size_t(at.first + i) < at.rows.size(); ++i) {
        const std::int32_t id = at.rows[std::size_t(at.first + i)];
        const StoryEntry& e = *model.find(id);
        const bool film = scene_entry(model, id), picked = id == at.chosen;
        const std::string kind = film ? "Cinematic" : "Mission";
        ui::Frame f = row;
        f.type = "Button";
        f.name = kRow + std::to_string(i);
        drop_anchors(f);
        anchor(f, "Top", "$parent", "Min", kInset + pitch * float(i));
        anchor(f, "Left", "$parent", "Min", kInset);
        anchor(f, "Right", "$parent", "Max", -(over ? kRail : kInset));
        panel_put(f, "Height", std::to_string(tall));
        for (const char* state : {"Normal", "Hover"})
            for (const char* part : {"ButtonBackground", "Background"}) {
                ui::Frame* art = panel_child(f, std::string(state) + part + "Image");
                if (!art) continue;
                panel_put_layer(*art, "LayerColor", glue.constant("BattleReportListBoxItem" + std::string(state) + part + kind));
                if (picked && std::string(state) == "Normal") panel_put_layer(*art, "Texture", "");
                if (std::string(state) == "Hover") art->name = "HoverImage";
            }
        if (ui::Frame* icon = panel_child(f, "ButtonImage")) {
            const std::string& file = e.text(StoryText::ContactImage);
            panel_put_layer(*icon, "Texture", file);
            panel_native_size(glue, *icon, file, 1);
        }
        for (const char* none : {"NormalCinematicImage", "HoverCinematicImage"}) panel_drop(f, none);
        panel_say(f, "TextLabel", panel_text(e.text(StoryText::Name)));
        panel_say(f, "TypeLabel", film ? "@UI/BattleReportPanelTypeScene" : "@UI/BattleReportPanelTypeMission");
        list->children.push_back(std::move(f));
    }
    ui::Frame thumb;
    if (!over || !glue.instance(kThumbTemplate, thumb)) return;
    const float room = pitch * float(at.page) - kThumbHeight;
    thumb.type = "Button";
    thumb.name = kThumb;
    drop_anchors(thumb);
    anchor(thumb, "Top", "$parent", "Min", kInset + room * float(at.first) / float(int(at.rows.size()) - at.page));
    anchor(thumb, "Right", "$parent", "Max", 0.0f);
    panel_put(thumb, "Width", std::to_string(kRail - 4.0f));
    panel_put(thumb, "Height", std::to_string(kThumbHeight));
    list->children.push_back(std::move(thumb));
}

void ReportWindow::edit_awards(RetailGlue& glue, ui::Frame& root, const Page& at) {
    for (int i = 0; i < kAwards; ++i) {
        const std::string name = "AchievementFrame" + std::to_string(i);
        const ReportAward a = std::size_t(i) < at.awards.size() ? at.awards[std::size_t(i)] : ReportAward{};
        ui::Frame* f = panel_child(root, name);
        if (!f) continue;
        if (a.name.empty()) {
            panel_put(*f, "Visible", "false");
            continue;
        }
        f->type = "Button";
        panel_say(*f, "NameLabel", panel_text(a.name));
        panel_say(*f, "DescriptionLabel", panel_text(a.text));
        panel_say(*f, "PointsLabel", std::to_string(a.points));
        if (ui::Frame* icon = panel_child(*f, "IconImage")) {
            std::string file = "@UI/" + a.icon;
            if (!glue.natural_size(file).first) file = "Assets/Textures/" + a.icon + ".dds";
            panel_put_layer(*icon, "Texture", file);
        }
    }
}

void ReportWindow::edit_levels(RetailGlue& glue, ui::Frame& root, const StoryEntry& e) {
    const std::vector<StoryLine>& lines = e.list(StoryList::Statistics);
    int hardest = 0;
    for (int i = 0; i < kLevels; ++i) {
        ui::Frame* f = panel_child(root, "DifficultyButton" + std::to_string(i));
        if (!f) continue;
        const StoryLine line = std::size_t(i) < lines.size() ? lines[std::size_t(i)] : StoryLine{};
        const std::string level = glue.text("@UI/Difficulty0" + std::to_string(i + 1) + "Campaign");
        const char* state = line.done ? "Completed" : "Available";
        if (line.done) hardest = i + 1;
        f->type = "Button";
        for (const char* look : {"Normal", "Hover"})
            if (ui::Frame* art = panel_child(*f, std::string(look) + "Image"))
                panel_put_layer(*art, "LayerColor", glue.constant("BattleReport" + std::string(look) + "Difficulty" + state));
        panel_say(*f, "PlayLabel", with_token(glue.text(line.done ? "@UI/BattleReportPanelReplayDifficulty" : "@UI/BattleReportPanelPlayDifficulty"),
                                              "%difficultyLevel%", level));
        if (line.done) {
            panel_say(*f, "BestTimeLabel", panel_text(line.text));
        } else {
            panel_drop(*f, "BestTimeLabel");
            if (ui::Frame* play = panel_child(*f, "PlayLabel")) {
                drop_anchors(*play);
                for (const char* side : {"Top", "Left"}) anchor(*play, side, "$parent", "Min", 0.0f);
                for (const char* side : {"Bottom", "Right"}) anchor(*play, side, "$parent", "Max", 0.0f);
            }
        }
    }
    if (ui::Frame* plate = panel_child(root, "HardestDifficultyCompletedBackgroundImage")) {
        panel_say(*plate, "HardestDifficultyCompletedHeadingLabel", "@UI/BattleReportPanelHardestDifficultyCompleted");
        panel_say(*plate, "HardestDifficultyCompletedTextLabel", hardest ? glue.text("@UI/Difficulty0" + std::to_string(hardest) + "Campaign") : "-");
    }
}

void ReportWindow::edit(RetailGlue& glue, RetailGlue::Scene& made, ui::Frame& root, const StoryPanels& model, const Page& at) {
    panel_put(root, "Visible", "true");
    const std::pair<int, int> n = count(model);
    panel_say(root, "SelectBattleReportHeadingLabel", "@UI/BattleReportPanelSelectHeading");
    panel_say(root, "MissionsCompletedHeadingLabel", "@UI/BattleReportPanelMissionsCompletedHeading");
    panel_say(root, "MissionsCompletedLabel",
              with_token(with_token(glue.text("@UI/BattleReportPanelMissionsCompleted"), "%completedMissons%", std::to_string(n.first)), "%totalMissions%",
                         std::to_string(n.second)));
    edit_rows(glue, made, root, model, at);
    const StoryEntry* e = model.find(at.chosen);
    const bool scene = e && scene_entry(model, at.chosen);
    if (!e || scene) {
        for (int i = 0; i < kAwards; ++i) panel_drop(root, "AchievementFrame" + std::to_string(i));
        for (int i = 0; i < kLevels; ++i) panel_put(*panel_child(root, "DifficultyButton" + std::to_string(i)), "Visible", "false");
        if (ui::Frame* plate = panel_child(root, "HardestDifficultyCompletedBackgroundImage")) panel_put(*plate, "Visible", "false");
    } else {
        edit_awards(glue, root, at);
        edit_levels(glue, root, *e);
    }
    if (!scene) panel_drop(root, "PlaySceneButton");
    if (ui::Frame* picture = panel_child(root, "SummaryImage"); picture && e) {
        panel_put_layer(*picture, "Texture", e->text(StoryText::Image));
        panel_native_size(glue, *picture, e->text(StoryText::Image), 1);
    }
    const std::string shade = glue.constant(std::string("BattleReportListBoxItemNormalBackground") + (scene ? "Cinematic" : "Mission"));
    for (const char* name : {"SummaryTextBackgroundImage", "SummaryImageBackgroundImage"})
        if (ui::Frame* art = panel_child(root, name)) panel_put_layer(*art, "LayerColor", shade);
    panel_say(root, "SummaryTextLabel", e ? panel_text(e->text(StoryText::Text)) : std::string());
    panel_say(root, "SummaryTypeLabel", !e ? "" : scene ? "@UI/BattleReportPanelTypeSceneCaps" : "@UI/BattleReportPanelTypeMissionCaps");
    bool told = false;
    const std::pair<const char*, StoryText> notes[] = {{"ResearchTitleLabel", StoryText::Tech},
                                                       {"ResearchTextLabel", StoryText::TechText},
                                                       {"BonusTitleLabel", StoryText::Contact},
                                                       {"BonusTextLabel", StoryText::ContactText}};
    for (const auto& [name, field] : notes) {
        const std::string text = e && !scene ? panel_text(e->text(field)) : std::string();
        told = told || !text.empty();
        panel_say(root, name, text);
    }
    if (!told) blank_art(root, "TextBackgroundImage");
}

ReportWindow::Page ReportWindow::page_now(const StoryPanels& model) const {
    Page at{rows_, chosen_, first_, page_, {}};
    const StoryEntry* e = awards_ && !scene_entry(model, chosen_) ? model.find(chosen_) : nullptr;
    for (std::size_t i = 0; e && i < std::size_t(kAwards) && i < e->list(StoryList::Rewards).size(); ++i) at.awards.push_back(awards_(e->list(StoryList::Rewards)[i].text));
    return at;
}

bool ReportWindow::arrange(RetailGlue& glue, const StoryPanels& model, std::uint32_t w, std::uint32_t h) {
    try {
        return arrange_whole(glue, model, w, h);
    } catch (const MenuPending&) {
        if (!tag_.empty() && scene_.view_w == w && scene_.view_h == h) return true;
        down_ = true;
        throw;
    }
}

bool ReportWindow::arrange_whole(RetailGlue& glue, const StoryPanels& model, std::uint32_t w, std::uint32_t h) {
    if (!w || !h || !glue.ready()) return false;
    rows_ = rows(model);
    const std::int32_t was = chosen_;
    chosen_ = model.selected(0, StoryPanel::Report);
    const int at = int(std::find(rows_.begin(), rows_.end(), chosen_) - rows_.begin());
    if (chosen_ != was && std::size_t(at) < rows_.size() && (at < first_ || at >= first_ + page_)) first_ = at < first_ ? at : at - page_ + 1;
    scroll_to(first_);
    const auto tag_now = [&] { return "report|" + std::to_string(model.revision()) + "|" + std::to_string(chosen_) + "|" + std::to_string(first_) + "|" + std::to_string(page_); };
    const auto sized = [&] { return tag_now() + "|" + RetailGlue::size_tag(w, h); };
    if (sized() == tag_ && !scene_.frames.empty()) return true;
    LabelHeights heights;
    const auto make = [&]() -> const RetailGlue::Scene* {
        const RetailGlue::Scene* bare = glue.window_scene(kTemplate, w, h, tag_now() + "|bare", [&]() -> RetailGlue::WindowEdit {
            return [model, at_now = page_now(model)](RetailGlue& g, RetailGlue::Scene& s, ui::Frame& root) {
                edit(g, s, root, model, at_now);
                LabelHeights open;
                open_labels(root, open, false);
                for (const auto& kv : open) s.marks[kOpen + kv.first] = kv.second;
            };
        });
        if (!bare) return nullptr;
        glue.need(*bare);
        glue.hold(tag_.empty());
        heights.clear();
        for (const auto& [name, tall] : bare->marks)
            if (name.rfind(kOpen, 0) == 0) heights[name.substr(std::string(kOpen).size())] = tall;
        for (std::size_t i = 0; i < bare->frames.size() && i < bare->props.size(); ++i) {
            const ui::SolvedFrame& f = bare->frames[i];
            const auto it = heights.find(f.parent + "/" + f.name);
            if (it == heights.end() || f.type != "Label" || f.text.empty()) continue;
            const std::string& style = bare->props[i].style;
            it->second = line_height(glue, style) * float(panel_lines(glue, f.text, style, bare->scale(), f.rect.w + 1.0f).size());
        }
        return glue.window_scene(kTemplate, w, h, tag_now(), [&]() -> RetailGlue::WindowEdit {
            return [model, at_now = page_now(model), heights](RetailGlue& g, RetailGlue::Scene& s, ui::Frame& root) mutable {
                edit(g, s, root, model, at_now);
                open_labels(root, heights, true);
            };
        });
    };
    const RetailGlue::Scene* made = make();
    if (!made || made->frames.empty()) return false;
    const int box = glue.find(*made, "BattleReportListBox");
    const auto mark = [&](const char* name, float fallback) {
        const auto it = made->marks.find(name);
        return it == made->marks.end() ? fallback : it->second;
    };
    const float tall = mark(kTall, 75.0f), gap = mark(kGap, -10.0f);
    const int fits = box < 0 ? page_ : std::max(1, int((made->frames[std::size_t(box)].rect.h - 2.0f * kInset - gap) / (tall + gap)));
    if (fits != page_) {
        page_ = fits;
        if (std::size_t(at) < rows_.size() && at >= first_ + page_) first_ = at - page_ + 1;
        scroll_to(first_);
        made = make();
        if (!made || made->frames.empty()) return false;
    }
    glue.need(*made);
    const std::vector<ReportAward> awards = page_now(model).awards;
    glue.hold(tag_.empty());
    closable_ = model.closable(StoryPanel::Report);
    shown_ = chosen_;
    scene_ = *made;
    fill_sides(scene_);
    tag_ = sized();

    hots_.clear();
    inks_.clear();
    line_of_.clear();
    dim_.clear();
    const float k = scene_.scale();
    const StoryEntry* e = model.find(chosen_);
    const auto line_done = [&](int level) {
        const auto& lines = e->list(StoryList::Statistics);
        return std::size_t(level) < lines.size() && lines[std::size_t(level)].done;
    };
    int depth = -1, row = -1, level = -1;
    bool award = false;
    for (std::size_t i = 0; i < scene_.frames.size(); ++i) {
        const ui::SolvedFrame& f = scene_.frames[i];
        const ui::Rect r{f.rect.x * k, f.rect.y * k, f.rect.w * k, f.rect.h * k};
        if (const auto it = heights.find(f.parent + "/" + f.name); f.type == "Label" && it != heights.end() && it->second > 0.0f)
            line_of_[i] = line_height(glue, scene_.props[i].style);
        if (f.name == "BackgroundImage" && f.parent == "CloseButton") scene_.props[i].priority = kPlateOrder;
        if (f.name == "ButtonImage" && number_after(f.parent, kRow) >= 0) scene_.props[i].priority = kPlainOrder;
        if (depth >= 0 && f.depth <= depth) {
            depth = row = level = -1;
            award = false;
        }
        if (const int n = number_after(f.name, kRow); n >= 0) {
            const std::int32_t id = rows_[std::size_t(first_ + n)];
            hots_.push_back({r, Spot::Row, id, f.name, id == chosen_});
            depth = f.depth;
            row = first_ + n;
        } else if (const int l = number_after(f.name, "DifficultyButton"); l >= 0 && e && !scene_entry(model, chosen_)) {
            hots_.push_back({r, Spot::Level, l + 1, f.name, false});
            depth = f.depth;
            level = l;
        } else if (number_after(f.name, "AchievementFrame") >= 0) {
            depth = f.depth;
            award = true;
        } else if (f.name == "PlaySceneButton") {
            hots_.push_back({r, Spot::Scene, chosen_, f.name, false});
        } else if (f.name == "CloseButton") {
            hots_.push_back({r, Spot::Close, 0, f.name, false});
        } else if (f.name == "BattleReportListBox" && int(rows_.size()) > page_) {
            hots_.push_back({{r.x + r.w - kRail * k, r.y, kRail * k, r.h}, Spot::Rail, 0, kThumb, false});
        } else if (row >= 0 && f.type == "Label") {
            const std::string kind = scene_entry(model, rows_[std::size_t(row)]) ? "Cinematic" : "Mission";
            const std::string state = rows_[std::size_t(row)] == chosen_ ? "Selected" : "Normal";
            inks_[i] = ink_of(glue.constant("BattleReportListBoxItem" + state + (f.name == "TextLabel" ? "Text" : "Type") + kind));
            if (f.name == "TypeLabel" && state == "Normal") dim_[i] = kRestingType;
        } else if (level >= 0 && f.name == "PlayLabel") {
            inks_[i] = ink_of(glue.constant(line_done(level) ? "BattleReportNormalDifficultyCompleted" : "BattleReportNormalDifficultyAvailable"));
        } else if (f.name == "SummaryTypeLabel" && e && scene_entry(model, chosen_)) {
            inks_[i] = ink_of(glue.constant("BattleReportListBoxItemNormalTypeCinematic"));
        }
        if (award && f.type == "Label") inks_[i] = 0xebfff0u;
    }
    panel_grey_buttons(scene_, [&](const std::string& name) {
        const int n = number_after(name, "AchievementFrame");
        if (n < 0 || !e || !awards_) return name == "CloseButton" && !closable_;
        return std::size_t(n) < awards.size() && !awards[std::size_t(n)].earned;
    });
    return true;
}

const ReportWindow::Hot* ReportWindow::under(float x, float y) const {
    for (const Hot& h : hots_)
        if (h.spot == Spot::Rail && inside(h.rect, x, y)) return &h;
    for (const Hot& h : hots_)
        if (inside(h.rect, x, y)) return &h;
    return touch_nearest(hots_, x, y, touch_reach(scene_.view_h), [](const Hot& h) { return h.spot != Spot::Rail; });
}

ReportWindowAct ReportWindow::step(RetailGlue& glue, const StoryPanels& model, std::uint32_t w, std::uint32_t h, const PlanetWindowInput& in) {
    using Kind = ReportWindowAct::Kind;
    const bool fresh = tag_.empty();
    if (!arrange(glue, model, w, h)) return {};
    if (fresh && in.down && !window_held_old()) down_ = true;
    if (in.wheel != 0.0f) scroll_to(first_ - (in.wheel > 0.0f ? 1 : -1));
    const Hot* at = under(in.x, in.y);
    hover_ = at ? *at : Hot{};
    const bool pressed = in.down && !down_, released = !in.down && down_;
    down_ = in.down;
    if (pressed) {
        pressed_ = hover_;
        drag_y_ = in.y;
        drag_first_ = first_;
        dragged_ = false;
    }
    if (in.down && pressed_.spot == Spot::Row && !touch_lists_old()) {
        float pitch = pressed_.rect.h;
        for (std::size_t i = 1; i < hots_.size(); ++i)
            if (hots_[i - 1].spot == Spot::Row && hots_[i].spot == Spot::Row) pitch = hots_[i].rect.y - hots_[i - 1].rect.y;
        const int rows = int(std::lround((drag_y_ - in.y) / std::max(1.0f, pitch)));
        dragged_ = dragged_ || rows != 0;
        if (dragged_) scroll_to(drag_first_ + rows);
    }
    if (in.down && pressed_.spot == Spot::Rail) {
        const float half = kThumbHeight * scene_.scale() * 0.5f;
        const float part = (in.y - pressed_.rect.y - half) / std::max(1.0f, pressed_.rect.h - 2.0f * half);
        scroll_to(int(std::lround(std::clamp(part, 0.0f, 1.0f) * float(int(rows_.size()) - page_))));
    }
    if (released) {
        const Hot was = std::exchange(pressed_, Hot{});
        if (std::exchange(dragged_, false)) return {};
        if (was.spot != hover_.spot || was.entry != hover_.entry) return {};
        switch (was.spot) {
            case Spot::Row: return was.on ? ReportWindowAct{} : ReportWindowAct{Kind::Select, was.entry, 0};
            case Spot::Level: return {Kind::Play, shown_, was.entry};
            case Spot::Scene: return {Kind::Play, shown_, 0};
            case Spot::Close: return closable_ ? ReportWindowAct{Kind::Close, 0, 0} : ReportWindowAct{};
            default: return {};
        }
    }
    const auto has = [&](const std::string& key) { return !key.empty() && std::find(in.keys.begin(), in.keys.end(), key) != in.keys.end(); };
    if ((in.escape || has(glue.text("@UI/Close_Hotkey"))) && closable_) return {Kind::Close, 0, 0};
    const int way = has("Down") ? 1 : has("Up") ? -1 : 0;
    const auto now = std::find(rows_.begin(), rows_.end(), chosen_);
    if (now == rows_.end()) return {};
    const int row = int(now - rows_.begin()), last = int(rows_.size()) - 1;
    int next = row + way;
    static const bool keys_old = std::getenv("OMC_PANEL_LIST_KEYS_OLD") != nullptr;
    if (!keys_old && !way) next = has("PageDown") ? std::min(last, row + page_) : has("PageUp") ? std::max(0, row - page_) : has("End") ? last : has("Home") ? 0 : row;
    if (next == row) return {};
    return next >= 0 && std::size_t(next) < rows_.size() ? ReportWindowAct{Kind::Select, rows_[std::size_t(next)], 0} : ReportWindowAct{};
}

bool ReportWindow::paint(RetailGlue& glue, const StoryPanels& model, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) {
    if (!arrange(glue, model, w, h)) return false;
    const RetailGlue::AtOnce now(glue, true);
    const auto all = [&](std::vector<std::uint8_t>& to) { draw(glue, to, w, h); };
    if (KeptPaint::canvas_old()) KeptPaint::black(out, w, h), all(out);
    else kept_.run_solid(out, w, h, all);
    return true;
}

void ReportWindow::draw(RetailGlue& glue, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) const {
    const float k = scene_.scale();
    ui::PaintTarget target;
    target.rgba = &out;
    target.w = w;
    target.h = h;
    ui::PaintEnv env;
    env.sx = env.sy = env.tex_scale = k;
    env.image = [&](const std::string& ref) { return panel_image(glue, ref); };
    env.skip = [](const ui::SolvedFrame& f) { return f.type == "BlurFrame" || f.type == "FlashFrame"; };
    env.look = [&](const std::string& owner) {
        ui::FrameLook look;
        look.hover = owner == hover_.owner ? 1.0f : 0.0f;
        look.pressed = pressed_.spot != Spot::None && owner == pressed_.owner && owner == hover_.owner;
        for (const Hot& hot : hots_)
            if (hot.on && hot.owner == owner) {
                look.hover = 1.0f;
                look.pressed = true;
            }
        if (owner == "CloseButton") look.disabled = !closable_;
        return look;
    };
    const std::string shut = glue.text(kCloseText);
    const int shut_hot = glue.hot_letter(kCloseText);
    const PanelCanvas canvas{out, w, h, k};
    env.label = [&](const ui::SolvedFrame& f, const ui::PaintProps& p, int x0, int y0, int x1, int y1, const ui::FrameLook& look, float alpha) {
        const std::size_t at = std::size_t(&f - scene_.frames.data());
        const auto ink = inks_.find(at);
        const auto line = line_of_.find(at);
        const auto dim = dim_.find(at);
        panel_label(glue, canvas, f, p, {float(x0), float(y0), float(x1 - x0), float(y1 - y0)}, look, dim == dim_.end() ? alpha : alpha * dim->second, f.text == shut ? shut_hot : -1,
                    ink == inks_.end() ? nullptr : &ink->second, line == line_of_.end() ? 0.0f : line->second);
    };
    ui::paint_layout(target, scene_.frames, scene_.props, env);
}

}
