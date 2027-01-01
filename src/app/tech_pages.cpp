#include "omc/app/tech_pages.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <tuple>

#include "omc/app/mission_hooks.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/touch_reach.hpp"
#include "omc/app/ui_page.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/economy.hpp"
#include "omc/platform/display_control.hpp"
#include "omc/platform/touch_input.hpp"
#include "omc/render/input.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

namespace {

constexpr char kHelpTemplate[] = "HelpMenuDialog/HelpMenuDialogGame";
constexpr char kTreeTemplate[] = "TechTreePanel/TechTreeTemplate";
constexpr char kTreePanel[] = "TechTreePanel";
constexpr char kNameList[] = "TechButtonListBox";
constexpr char kNameTemplate[] = "StandardBattlenetTemplates/BattlenetVerticalTabButtonTemplate";
constexpr char kGlossaryTemplate[] = "TechGlossaryPanel/TechGlossaryPanelTemplate", kGlossaryPanel[] = "TechGlossaryPanel";
constexpr char kModelRef[] = "made:unit";
constexpr const char* kRaces[] = {"Terr", "Prot", "Zerg"};

constexpr bool kDisabledWhenForbidden = true;
constexpr bool kDisabledWhenNeedMissing = true;
constexpr bool kOwnedIsNeverDisabled = true;
constexpr bool kOneOfAPlaceWhenNoneIsHad = false;
constexpr bool kLineNeedsEveryEnd = false;
constexpr bool kForbiddenUnitGrey = true;
constexpr bool kForbiddenRowsGrey = true;

constexpr float kNameHigh = 73.0f, kNameLow = 48.0f, kGap = 10.0f, kIconInset = 4.0f;
constexpr float kListWide = 0.36f, kRowHigh = 56.0f, kHeadHigh = 34.0f, kFace = 96.0f, kSmall = 56.0f, kLine = 30.0f;
constexpr int kAgainst = 6;
constexpr int kGrid = 45, kAcross = 15;
constexpr double kModelEveryMs = 66.0, kModelTurnMs = 12000.0;
constexpr float kTipWide = 420.0f, kBarWide = 4.0f;
constexpr const char* kCommonAbilities[] = {"CAbilMove", "CAbilStop", "CAbilAttack", "CAbilBuild", "CAbilTrain", "CAbilWarpTrain", "CAbilResearch", "CAbilHarvest", "CAbilRally", "CAbilQueue", "CAbilRepair"};

bool glossary_flag_old() {
    static const bool old = std::getenv("OMC_GLOSSARY_FLAG_OLD") != nullptr;
    return old;
}

float units_high() { return RetailGlue::kRefH; }

std::string plain_path(std::string path) {
    std::replace(path.begin(), path.end(), '\\', '/');
    return path;
}

std::string icon_of(const data::Catalog& cat, const std::string& unit) { return plain_path(cat.scalar("CButton", unit, "Icon").value_or(std::string())); }

std::string word(const TechAsk& ask, const std::string& key, const std::string& fallback) {
    if (const std::string* own = ask.cat.strings().find("UI/" + key); own && !own->empty()) return *own;
    const std::string shown = ask.glue.text("@UI/" + key);
    return shown.empty() || shown[0] == '@' ? fallback : shown;
}

std::size_t end_of(const RetailGlue::Scene& s, std::size_t root) {
    std::size_t j = root + 1;
    while (j < s.frames.size() && s.frames[j].depth > s.frames[root].depth) ++j;
    return j;
}

int category_of(const TechAsk& ask, const RetailGlue::Scene& s, const std::string& race) {
    const std::string base = "CategoryFrame_" + race;
    const std::vector<std::string> names = ask.hooks.in_mission ? std::vector<std::string>{base + "_Campaign", base, base + "_Void"} : std::vector<std::string>{base + "_Void", base, base + "_Campaign"};
    for (const std::string& name : names)
        if (const int at = ask.glue.find(s, name); at >= 0) return at;
    return -1;
}

const RetailGlue::Scene* tree_scene(const TechAsk& ask, const std::string& race, int& category, bool& own) {
    own = false;
    const RetailGlue::Scene* s = ask.glue.scene(kHelpTemplate, ask.view_w, ask.view_h);
    if (s && ask.glue.find(*s, kTreePanel) >= 0 && (category = category_of(ask, *s, race)) >= 0) return s;
    if (!ask.glue.has_template(kTreeTemplate)) return nullptr;
    own = true;
    s = ask.glue.scene(kTreeTemplate, ask.view_w, ask.view_h);
    return s && (category = category_of(ask, *s, race)) >= 0 ? s : nullptr;
}

std::string race_of(const std::string& category) {
    for (const char* race : kRaces)
        if (category.find(race) != std::string::npos) return race;
    return {};
}

struct GlossaryUnit {
    std::string id, category;
    double priority = 0.0;
};

const std::vector<GlossaryUnit>& glossary(const data::Catalog& cat) {
    static std::vector<GlossaryUnit> units;
    static const data::Catalog* of = nullptr;
    static std::uint64_t stamp = 0;
    if (of == &cat && stamp == cat.data_stamp()) return units;
    of = &cat;
    stamp = cat.data_stamp();
    units.clear();
    for (const std::string& id : cat.ids("CUnit")) {
        const auto category = cat.scalar("CUnit", id, "GlossaryCategory");
        if (category && !category->empty()) units.push_back({id, *category, double(cat.scalar_num("CUnit", id, "GlossaryPriority").value_or(0))});
    }
    std::stable_sort(units.begin(), units.end(), [](const GlossaryUnit& a, const GlossaryUnit& b) { return a.category != b.category ? a.category < b.category : a.priority < b.priority; });
    return units;
}

std::string first_category(const data::Catalog& cat, const std::string& race) {
    for (const GlossaryUnit& u : glossary(cat))
        if (race_of(u.category) == race) return u.category;
    return {};
}

void put(RetailGlue::Scene& s, std::size_t at, bool shown) {
    if (shown) s.props[at].hidden = false;
    else
        for (std::size_t j = at; j < end_of(s, at); ++j) s.props[j].hidden = true;
}

void show_up_to(RetailGlue::Scene& s, std::size_t at) {
    int depth = s.frames[at].depth + 1;
    for (std::size_t a = at + 1; a-- > 0 && depth > 0;)
        if (s.frames[a].depth < depth) {
            s.props[a].hidden = false;
            depth = s.frames[a].depth;
        }
}

void move_to(RetailGlue::Scene& s, float x, float y) {
    const float dx = x - s.frames[0].rect.x, dy = y - s.frames[0].rect.y;
    for (ui::SolvedFrame& f : s.frames) f.rect.x += dx, f.rect.y += dy;
}

int number_after(const std::string& name, const char* head) {
    const std::size_t n = std::strlen(head);
    if (name.size() <= n || name.size() > n + 3 || name.compare(0, n, head) != 0) return -1;
    int out = 0;
    for (std::size_t i = n; i < name.size(); ++i) {
        if (name[i] < '0' || name[i] > '9') return -1;
        out = out * 10 + (name[i] - '0');
    }
    return out;
}

struct Fact {
    std::string icon, title, text;
};

std::string button_text(const data::Catalog& cat, const char* field, const std::string& id) {
    const std::string* t = cat.strings().find(std::string("Button/") + field + "/" + id);
    return t ? *t : std::string();
}

std::vector<Fact> equipment_of(const data::Catalog& cat, const std::string& unit) {
    std::vector<Fact> out;
    const auto add = [&](const std::optional<std::string>& icon) {
        if (icon && !icon->empty()) out.push_back({plain_path(*icon), {}, {}});
    };
    for (const std::string& w : cat.array_links("CUnit", unit, "WeaponArray"))
        if (!w.empty()) add(cat.scalar("CWeapon", w, "Icon"));
    add(cat.scalar("CActorUnit", unit, "LifeArmorIcon"));
    if (cat.scalar_num("CUnit", unit, "ShieldsMax").value_or(0) > 0) add(cat.scalar("CActorUnit", unit, "ShieldArmorIcon"));
    return out;
}

constexpr const char* kGlossaryAbilities[] = {"CAbilAugment", "CAbilBattery", "CAbilBehavior", "CAbilEffectInstant", "CAbilEffectTarget", "CAbilHarvest", "CAbilMerge", "CAbilMorph", "CAbilTransport"};
constexpr const char* kGlossaryCommands[] = {"CAbilResearch", "CAbilTrain", "CAbilWarpTrain"};

void glossary_flag(const core::XmlNode& n, bool& on) {
    const bool named = n.name == "ShowInGlossary" || (n.name == "Flags" && n.attr_or("index", "") == "ShowInGlossary");
    if (named) on = n.attr_or("value", "1") != "0";
    if (const std::string* own = n.attr("ShowInGlossary")) on = *own != "0";
    for (const core::XmlNode& c : n.children) glossary_flag(c, on);
}

bool in_glossary(const data::Catalog& cat, const data::Catalog::Entry& e, const data::AbilityCardButton& b) {
    const auto in = [&e](const auto& list) { return std::find(std::begin(list), std::end(list), e.tag) != std::end(list); };
    if (!b.glossary) return false;
    bool on = in(kGlossaryAbilities);
    if (!on && !in(kGlossaryCommands)) return false;
    for (const core::XmlNode& n : cat.resolved("CAbil", b.ability)) {
        const bool row = n.name == "InfoArray" || n.name == "CmdButtonArray";
        if (row ? n.attr_or("index", "") == b.command : n.name == "Flags" || n.name == "ShowInGlossary") glossary_flag(n, on);
    }
    return on;
}

std::vector<Fact> abilities_of(const data::Catalog& cat, const std::string& unit) {
    std::vector<Fact> out;
    std::set<std::string> seen;
    for (const data::AbilityCardButton& b : cat.unit_ability_card_buttons(unit)) {
        const data::Catalog::Entry* e = cat.find("CAbil", b.ability);
        const bool by_command = !glossary_flag_old() && e && std::find(std::begin(kGlossaryCommands), std::end(kGlossaryCommands), e->tag) != std::end(kGlossaryCommands);
        if (!e || (glossary_flag_old() ? std::find(std::begin(kCommonAbilities), std::end(kCommonAbilities), e->tag) != std::end(kCommonAbilities) : !in_glossary(cat, *e, b))) continue;
        if (!seen.insert(by_command ? b.ability + "," + b.command : b.ability).second) continue;
        out.push_back({icon_of(cat, b.face), button_text(cat, "Name", b.face), button_text(cat, "Tooltip", b.face)});
    }
    return out;
}

std::vector<Fact> upgrades_of(const data::Catalog& cat, const std::string& unit) {
    std::vector<Fact> out;
    std::set<std::string> seen;
    for (const std::string& id : cat.ids("CUpgrade")) {
        const std::vector<std::string> whom = cat.array_links("CUpgrade", id, "AffectedUnitArray");
        if (std::find(whom.begin(), whom.end(), unit) == whom.end()) continue;
        const std::string icon = plain_path(cat.scalar("CUpgrade", id, "Icon").value_or(std::string()));
        if (icon.empty() || !seen.insert(id.substr(0, id.find_last_not_of("0123456789") + 1)).second) continue;
        out.push_back({icon, button_text(cat, "Name", id), button_text(cat, "Tooltip", id)});
    }
    return out;
}

std::string attributes_of(const data::Catalog& cat, const std::string& unit) {
    std::map<std::string, bool> on;
    for (const core::XmlNode& n : cat.resolved("CUnit", unit))
        if (n.name == "Attributes" && !n.attr_or("index", "").empty()) on[n.attr_or("index", "")] = n.attr_or("value", "1") != "0";
    std::string out;
    for (const auto& [name, set] : on) {
        if (!set) continue;
        const std::string* t = cat.strings().find("e_unitAttribute" + name);
        out += (out.empty() ? "" : " - ") + (t ? *t : name);
    }
    return out;
}

std::string vitals_of(const TechAsk& ask, const std::string& unit) {
    std::string out;
    for (const auto& [field, key, fallback] : {std::tuple<const char*, const char*, const char*>{"LifeMax", "Life", "Life"}, {"ShieldsMax", "Shields", "Shields"}, {"EnergyMax", "Energy", "Energy"}}) {
        const double most = double(ask.cat.scalar_num("CUnit", unit, field).value_or(0));
        if (most > 0.0) out += (out.empty() ? "" : "   ") + word(ask, key, fallback) + " " + std::to_string(std::llround(most));
    }
    return out;
}

std::set<std::string> owned(const TechAsk& ask) {
    std::set<std::string> out;
    for (const sim::Unit& u : ask.world.units())
        if (u.alive && !u.constructing && u.player == ask.player) out.insert(u.catalog_id);
    return out;
}

bool same_place(const ui::Rect& a, const ui::Rect& b) {
    return std::fabs(a.x - b.x) < 1.0f && std::fabs(a.y - b.y) < 1.0f && std::fabs(a.w - b.w) < 1.0f;
}

std::vector<std::string> ends_of(const std::string& line) {
    std::vector<std::string> out;
    std::size_t at = line.find('-');
    while (at != std::string::npos) {
        const std::size_t next = line.find('-', at + 1);
        out.push_back(line.substr(at + 1, next == std::string::npos ? next : next - at - 1));
        at = next;
    }
    return out;
}

bool line_shown(const std::string& name, const std::vector<TechPages::Building>& buildings) {
    const std::vector<std::string> ends = ends_of(name);
    std::size_t known = 0, shown = 0;
    bool source = true;
    for (std::size_t i = 0; i < ends.size(); ++i) {
        const auto b = std::find_if(buildings.begin(), buildings.end(), [&](const TechPages::Building& x) { return x.id == ends[i]; });
        const bool on = b == buildings.end() || b->shown;
        if (!i) {
            source = on;
            continue;
        }
        ++known;
        shown += on;
    }
    return source && (!known || (kLineNeedsEveryEnd ? shown == known : shown > 0));
}

UiPageHost page_host(RetailGlue& glue) {
    UiPageHost host;
    host.image = [&glue](const std::string& ref) { return glue.image(ref); };
    host.font = [&glue](const std::string& name) -> const render::OverlayFont* {
        ui::FontStyle face;
        face.font = name;
        return glue.font(face);
    };
    host.styles = glue.styles();
    host.text_style = "StandardTemplate";
    return host;
}

void picture(UiPage& page, const ui::Rect& r, const std::string& icon, bool grey) {
    if (icon.empty()) return;
    campaign::DialogImage image;
    image.ref = icon;
    page.image(r, image, 1.0f, {}, grey);
}

UiWords words(std::string text, std::string style, const char* across = "Left", const char* down = "Top") {
    UiWords w;
    w.text = std::move(text);
    w.style = std::move(style);
    w.across = across;
    w.down = down;
    return w;
}

float finger(const TechAsk& ask, float k) { return touch_live() ? float(omc::platform::finger_px(float(ask.view_h))) / k : 0.0f; }

bool race_on(const MissionHooks& hooks, const std::string& race) { return std::find(hooks.races_off.begin(), hooks.races_off.end(), race) == hooks.races_off.end(); }

}

bool tech_pages_old() {
    static const bool old = std::getenv("OMC_HELP_TECH_PAGES_OLD") != nullptr;
    return old;
}

static bool glossary_page_old() {
    static const bool old = std::getenv("OMC_HELP_GLOSSARY_PAGE_OLD") != nullptr;
    return old;
}

static bool glossary_frames_old() {
    static const bool old = std::getenv("OMC_HELP_GLOSSARY_FRAMES_OLD") != nullptr;
    return old;
}

void TechPages::show(TechKind kind, const std::string& race) {
    open_.kind = kind;
    open_.race = race;
    unit_.clear();
    rows_.clear();
    buildings_.clear();
    lines_.clear();
    first_ = 0;
    more_ = false;
    tips_.clear();
    tip_at_ = 0;
}

void TechPages::leave() {
    show(TechKind::None, {});
    entries_.clear();
}

bool TechPages::back() {
    if (!stands()) return false;
    show(TechKind::None, {});
    return true;
}

void TechPages::move(const render::InputState& in) {
    const auto has = [&](const char* name) { return std::find(in.key_tokens.begin(), in.key_tokens.end(), name) != in.key_tokens.end(); };
    int to = first_ + (in.wheel < 0.0f || has("Down") || has("PageDown") ? 1 : in.wheel > 0.0f || has("Up") || has("PageUp") ? -1 : 0);
    if (!in.left_down) drag_y_ = -1.0f;
    else if (drag_y_ < 0.0f) drag_y_ = in.mouse_y, from_ = first_;
    else if (touch_live() && pitch_ > 0.0f) to = from_ + int(std::lround((drag_y_ - in.mouse_y) / pitch_));
    if (to > first_ && !more_) return;
    first_ = std::max(0, first_ + std::clamp(to - first_, -1, 1));
}

bool TechPages::take(const render::InputState& in) {
    if (tech_pages_old()) return false;
    if (in.left_pressed) {
        const Entry* hit = nullptr;
        const float reach = touch_reach(in.view_h);
        for (const Entry& e : entries_)
            if (in.mouse_x >= e.rect.x && in.mouse_x < e.rect.x + e.rect.w && in.mouse_y >= e.rect.y && in.mouse_y < e.rect.y + e.rect.h) hit = &e;
        if (!hit) hit = touch_nearest(entries_, in.mouse_x, in.mouse_y, reach, [](const Entry&) { return true; });
        if (hit) {
            const Entry to = *hit;
            if (to.kind != open_.kind || to.race != open_.race) show(to.kind, to.race);
            else show(TechKind::None, {});
            return true;
        }
    }
    if (open_.kind != TechKind::Glossary) return stands();
    const auto over = [&in](const ui::Rect& r) { return in.mouse_x >= r.x && in.mouse_x < r.x + r.w && in.mouse_y >= r.y && in.mouse_y < r.y + r.h; };
    if (in.left_pressed)
        for (const Row& r : rows_)
            if (over(r.rect)) unit_ = r.unit;
    if (in.left_pressed || !touch_live()) {
        tip_at_ = tips_.size();
        for (std::size_t i = 0; i < tips_.size(); ++i)
            if (over(tips_[i].rect)) tip_at_ = i;
    }
    move(in);
    return true;
}

bool TechPages::settle(const TechAsk& ask) {
    entries_.clear();
    if (tech_pages_old() || ask.player < 0) return false;
    std::vector<std::string> races{ui::layout_race_suffix(ask.race)};
    for (const char* race : kRaces)
        if (races[0] != race) races.push_back(race);
    races.erase(std::remove_if(races.begin(), races.end(), [&](const std::string& race) { return race.empty() || !race_on(ask.hooks, race); }), races.end());
    if (ask.hooks.tree_button)
        for (const std::string& race : races) {
            int category = -1;
            bool own = false;
            if (tree_scene(ask, race, category, own)) entries_.push_back({TechKind::Tree, race, {}});
        }
    if (ask.hooks.glossary_button && !glossary_page_old())
        for (const std::string& race : races)
            if (const auto& all = glossary(ask.cat); std::any_of(all.begin(), all.end(), [&](const GlossaryUnit& u) { return race_of(u.category) == race; })) entries_.push_back({TechKind::Glossary, race, {}});
    if (stands() && std::none_of(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.kind == open_.kind && e.race == open_.race; })) show(TechKind::None, {});
    return stands();
}

void TechPages::draw_names(const TechAsk& ask, std::vector<std::uint8_t>& out) {
    if (entries_.empty()) return;
    const RetailGlue::Scene* s = ask.glue.scene(kHelpTemplate, ask.view_w, ask.view_h);
    const int list = s ? ask.glue.find(*s, kNameList) : -1, panel = s ? ask.glue.find(*s, "PanelFrame") : -1;
    if (panel < 0) return;
    const float k = float(ask.view_h) / units_high(), count = float(entries_.size());
    const ui::Rect area = ask.glue.px_rect(*s, panel), column = list >= 0 ? ask.glue.px_rect(*s, list) : ui::Rect{};
    const bool down = column.w > 0.0f && column.h > 0.0f;
    const float high = down ? std::min(kNameHigh * s->scale(), column.h / count) : std::max(kNameLow, finger(ask, k)) * k;
    const float wide = down ? column.w : (area.w - kGap * k * (count + 1.0f)) / count;
    UiPage page;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        Entry& e = entries_[i];
        e.rect = down ? ui::Rect{column.x, column.y + high * float(i), wide, high} : ui::Rect{area.x + kGap * k + (wide + kGap * k) * float(i), area.y + area.h - high - kGap * k, wide, high};
        const bool chosen = e.kind == open_.kind && e.race == open_.race, tree = e.kind == TechKind::Tree;
        const std::string name = tree ? word(ask, "HelpMenuDialogTechTree_Control_" + e.race, "Tech Tree " + e.race) : word(ask, "HelpMenuDialogTechGlossary_Control_" + first_category(ask.cat, e.race), "Units " + e.race);
        if (ask.glue.has_template(kNameTemplate)) {
            ui::FrameLook look;
            look.toggled = chosen ? 1.0f : 0.0f;
            ask.glue.paint_template_at(kNameTemplate, e.rect, out, ask.view_w, ask.view_h, name, look);
            continue;
        }
        const ui::Rect box{e.rect.x / k, e.rect.y / k, e.rect.w / k, e.rect.h / k};
        page.fill(box, 60, 90, 130, chosen ? 0.75f : 0.3f);
        page.words(box, words(name, "HelpPanelListBoxItemTitle_" + std::string(ui::layout_race_suffix(ask.race)), "Center", "Middle"), 1.0f);
    }
    page.paint(page_host(ask.glue), k, out, ask.view_w, ask.view_h);
}

float TechPages::above(const ui::Rect& area) const {
    if (entries_.empty()) return area.h;
    const ui::Rect& name = entries_[0].rect;
    const bool within = name.h > 0.0f && name.x >= area.x && name.x < area.x + area.w && name.y > area.y && name.y < area.y + area.h;
    return within ? name.y - area.y : area.h;
}

void TechPages::draw(const TechAsk& ask, std::vector<std::uint8_t>& out) {
    draw_names(ask, out);
    if (!stands()) return;
    const RetailGlue::Scene* s = ask.glue.scene(kHelpTemplate, ask.view_w, ask.view_h);
    const int panel = s ? ask.glue.find(*s, "PanelFrame") : -1;
    if (panel < 0) return;
    ui::Rect area = ask.glue.px_rect(*s, panel);
    area.h = above(area);
    const RetailGlue::SkinScope skin(ask.glue, open_.race);
    if (open_.kind == TechKind::Tree) draw_tree(ask, area, out);
    else if (glossary_frames_old() || !draw_glossary_frames(ask, area, out)) draw_glossary(ask, area, out);
}

void TechPages::draw_tree(const TechAsk& ask, const ui::Rect& area, std::vector<std::uint8_t>& out) {
    int category = -1;
    bool own = false;
    const RetailGlue::Scene* base = tree_scene(ask, open_.race, category, own);
    buildings_.clear();
    lines_.clear();
    if (!base) return;
    RetailGlue::Scene s = *base;
    const float k = s.scale();
    if (own) move_to(s, area.x / k, area.y / k);
    show_up_to(s, std::size_t(category));

    const std::size_t end = end_of(s, std::size_t(category));
    const std::set<std::string> mine = owned(ask);
    std::vector<std::size_t> at;
    for (std::size_t j = std::size_t(category) + 1; j < end; ++j) {
        const ui::SolvedFrame& f = s.frames[j];
        if (f.type != "TechTreeStructureFrame") continue;
        const bool have = mine.count(f.name) != 0;
        const bool forbidden = !ask.world.unit_allowed(ask.player, f.name), missing = !ask.world.tech_requirements_met(ask.player, f.name);
        Building b;
        b.id = f.name;
        b.shown = true;
        b.disabled = !(kOwnedIsNeverDisabled && have) && ((kDisabledWhenForbidden && forbidden) || (kDisabledWhenNeedMissing && missing));
        b.rect = {f.rect.x * k, f.rect.y * k, f.rect.w * k, f.rect.h * k};
        buildings_.push_back(b);
        at.push_back(j);
    }
    for (std::size_t i = 0; i < buildings_.size(); ++i) {
        std::vector<std::size_t> place;
        for (std::size_t j = 0; j < buildings_.size(); ++j)
            if (same_place(s.frames[at[i]].rect, s.frames[at[j]].rect)) place.push_back(j);
        if (place.size() < 2 || place[0] != i) continue;
        std::size_t keep = buildings_.size();
        for (const std::size_t j : place)
            if (keep == buildings_.size() && mine.count(buildings_[j].id)) keep = j;
        for (const std::size_t j : place)
            if (keep == buildings_.size() && ask.world.unit_allowed(ask.player, buildings_[j].id)) keep = j;
        if (keep == buildings_.size() && kOneOfAPlaceWhenNoneIsHad) keep = place[0];
        for (const std::size_t j : place) buildings_[j].shown = j == keep;
    }

    UiPage page;
    const float unit = float(ask.view_h) / units_high();
    const auto box = [&](std::size_t j, float inset) {
        const ui::Rect& r = s.frames[j].rect;
        const float x = k / unit;
        return ui::Rect{r.x * x + inset, r.y * x + inset, std::max(0.0f, r.w * x - 2.0f * inset), std::max(0.0f, r.h * x - 2.0f * inset)};
    };
    const auto name_of = [&](const std::string& id) { return ask.cat.unit_display_name(id).value_or(id); };
    for (std::size_t i = 0; i < buildings_.size(); ++i) {
        Building& b = buildings_[i];
        put(s, at[i], b.shown);
        if (!b.shown) continue;
        std::vector<std::string> trains = ask.cat.array_links("CUnit", b.id, "TechTreeProducedUnitArray"), unlocks = ask.cat.array_links("CUnit", b.id, "TechTreeUnlockedUnitArray");
        trains.erase(std::remove(trains.begin(), trains.end(), std::string()), trains.end());
        unlocks.erase(std::remove(unlocks.begin(), unlocks.end(), std::string()), unlocks.end());
        const std::size_t stop = end_of(s, at[i]);
        for (std::size_t j = at[i] + 1; j < stop; ++j) {
            const std::string& name = s.frames[j].name;
            if (name == "BuildingNameLabel") {
                s.frames[j].text = name_of(b.id);
                s.props[j].has_text = true;
            } else if (name == "BuildingIconBackgroundImage") {
                put(s, j, !b.disabled);
            } else if (name == "DisabledBuildingIconBackgroundImage") {
                put(s, j, b.disabled);
            } else if (name == "BuildingIconImage") {
                put(s, j, false);
                picture(page, box(j, 0.0f), icon_of(ask.cat, b.id), b.disabled);
            } else if (name == "UnlocksLabel") {
                s.frames[j].text.clear();
                s.props[j].has_text = false;
                std::string all;
                for (const std::string& u : unlocks) all += (all.empty() ? "" : "<n/>") + name_of(u);
                if (!all.empty()) page.words(box(j, 0.0f), words(all, s.props[j].style.empty() ? "TechTreeUnlocksLabel_" + open_.race : s.props[j].style), 1.0f);
            } else if (name.size() == 5 && name.compare(0, 4, "Unit") == 0 && name[4] >= '0' && name[4] <= '7') {
                const std::size_t n = std::size_t(name[4] - '0');
                put(s, j, n < trains.size());
                if (n >= trains.size()) continue;
                ++b.units;
                picture(page, box(j, kIconInset), icon_of(ask.cat, trains[n]), kForbiddenUnitGrey && !ask.world.unit_allowed(ask.player, trains[n]));
            }
        }
    }
    for (std::size_t j = std::size_t(category) + 1; j < end; ++j) {
        if (s.frames[j].type != "TechTreeConnectorFrame") continue;
        const bool on = line_shown(s.frames[j].name, buildings_);
        put(s, j, on);
        if (on) lines_.push_back(s.frames[j].name);
    }
    ask.glue.paint(s, out, ask.view_w, ask.view_h, nullptr, [](const ui::SolvedFrame&) { return false; }, own ? 0 : ask.glue.find(s, kTreePanel));
    page.paint(page_host(ask.glue), unit, out, ask.view_w, ask.view_h);
}

void TechPages::draw_glossary(const TechAsk& ask, const ui::Rect& area, std::vector<std::uint8_t>& out) {
    rows_.clear();
    std::vector<const GlossaryUnit*> all;
    for (const GlossaryUnit& u : glossary(ask.cat))
        if (race_of(u.category) == open_.race) all.push_back(&u);
    if (all.empty()) return;
    const float k = float(ask.view_h) / units_high();
    const float left = area.x / k + kGap, top = area.y / k + kGap, right = (area.x + area.w) / k - kGap, bottom = (area.y + area.h) / k - kGap;
    const float wide = (right - left) * kListWide, row = std::max(kRowHigh, finger(ask, k));
    if (std::none_of(all.begin(), all.end(), [&](const GlossaryUnit* u) { return u->id == unit_; })) unit_ = all[0]->id;
    const std::string title = "HelpPanelListBoxItemTitle_" + open_.race, text = "HelpPanelListBoxItemDescription";
    const auto name_of = [&](const std::string& id) { return ask.cat.unit_display_name(id).value_or(id); };
    const UiPageHost host = page_host(ask.glue);
    UiPage page;

    first_ = std::clamp(first_, 0, int(all.size()) - 1);
    more_ = false;
    pitch_ = row * k;
    float y = top;
    for (std::size_t i = std::size_t(first_); i < all.size(); ++i) {
        const GlossaryUnit& u = *all[i];
        const bool head = i == std::size_t(first_) || all[i - 1]->category != u.category;
        if (y + (head ? kHeadHigh : 0.0f) + row > bottom) {
            more_ = true;
            break;
        }
        if (head) {
            const std::size_t slash = u.category.rfind('/');
            page.words({left, y, wide, kHeadHigh}, words(word(ask, "HelpMenuDialogTechGlossary_Control_" + u.category, slash == std::string::npos ? u.category : u.category.substr(slash + 1)), title, "Left", "Middle"), 1.0f);
            y += kHeadHigh;
        }
        const ui::Rect box{left, y, wide, row};
        const bool grey = kForbiddenRowsGrey && !ask.world.unit_allowed(ask.player, u.id);
        page.fill({box.x, box.y, box.w, box.h - 2.0f}, 60, 90, 130, u.id == unit_ ? 0.6f : 0.2f);
        picture(page, {box.x + kIconInset, box.y + kIconInset, kRowHigh - 2.0f * kIconInset, kRowHigh - 2.0f * kIconInset}, icon_of(ask.cat, u.id), grey);
        page.words({box.x + kRowHigh + kGap, box.y, box.w - kRowHigh - kGap, box.h - 2.0f}, words(name_of(u.id), text, "Left", "Middle"), grey ? 0.5f : 1.0f);
        rows_.push_back({u.id, {box.x * k, box.y * k, box.w * k, box.h * k}});
        y += row;
    }

    const float x = left + wide + 2.0f * kGap, room = right - x;
    page.fill({x - kGap, top, room + kGap, bottom - top}, 4, 11, 24, 0.6f);
    picture(page, {x, top + kGap, kFace, kFace}, icon_of(ask.cat, unit_), false);
    page.words({x + kFace + kGap, top + kGap, room - kFace - kGap, kLine}, words(name_of(unit_), title), 1.0f);
    const data::UnitCost cost = data::unit_cost(ask.cat, unit_);
    float cx = x + kFace + kGap;
    const std::tuple<const char*, const char*, int> prices[] = {{"Minerals", "Minerals", cost.minerals}, {"Gas", "Vespene", cost.gas}, {"Supply", "Supply", int(cost.supply.round())}};
    for (const auto& [key, fallback, price] : prices) {
        if (!price) continue;
        const std::string shown = std::to_string(price) + " " + word(ask, key, fallback);
        const float w = measure_words(host, words(shown, text), k, room).w + 1.0f;
        page.words({cx, top + kGap + kLine + kGap, w, kLine}, words(shown, text, "Left", "Middle"), 1.0f);
        cx += w + 2.0f * kGap;
    }
    const float below = 2.0f * (kLine + kSmall + kGap);
    if (const std::string* tip = ask.cat.strings().find("Button/Tooltip/" + unit_))
        page.words({x, top + kFace + 3.0f * kGap, room, std::max(0.0f, bottom - below - top - kFace - 3.0f * kGap)}, words(*tip, text), 1.0f);
    y = bottom - below;
    for (const auto& [key, field, fallback] : {std::tuple<const char*, const char*, const char*>{"StrongAgainst_Colon", "GlossaryStrongArray", "Strong against:"}, {"WeakAgainst_Colon", "GlossaryWeakArray", "Weak against:"}}) {
        std::vector<std::string> against = ask.cat.array_links("CUnit", unit_, field);
        against.erase(std::remove(against.begin(), against.end(), std::string()), against.end());
        if (!against.empty()) page.words({x, y, room, kLine}, words(word(ask, key, fallback), text, "Left", "Middle"), 1.0f);
        for (std::size_t i = 0; i < against.size() && i < std::size_t(kAgainst); ++i) picture(page, {x + float(i) * (kSmall + kGap), y + kLine, kSmall, kSmall}, icon_of(ask.cat, against[i]), false);
        y += kLine + kSmall + kGap;
    }
    page.paint(host, k, out, ask.view_w, ask.view_h);
}

ui::PaintImage TechPages::model_picture(const TechAsk& ask, int w, int h) {
    if (!ask.hooks.unit_model || w < 8 || h < 8) return {};
    const double now = double(omc::platform::display_clock_ms());
    if (shot_.unit != unit_ || shot_.w != w || shot_.h != h || now - shot_.at_ms >= kModelEveryMs) {
        const float turn = float(std::fmod(now, kModelTurnMs) / kModelTurnMs) * 6.2831853f;
        std::vector<std::uint8_t> made = ask.hooks.unit_model(unit_, w, h, float(now), turn);
        const bool whole = made.size() == std::size_t(w) * std::size_t(h) * 4;
        shot_ = {unit_, whole ? std::move(made) : std::vector<std::uint8_t>(), w, h, now};
    }
    if (shot_.rgba.empty()) return {};
    return {std::uint32_t(shot_.w), std::uint32_t(shot_.h), &shot_.rgba};
}

bool TechPages::draw_glossary_frames(const TechAsk& ask, const ui::Rect& area, std::vector<std::uint8_t>& out) {
    const RetailGlue::Scene* base = ask.glue.scene(kHelpTemplate, ask.view_w, ask.view_h);
    int root = base ? ask.glue.find(*base, kGlossaryPanel) : -1;
    const auto whole = [&](std::size_t at) {
        bool grid = false, summary = false;
        for (std::size_t j = at; j < end_of(*base, at); ++j) grid |= base->frames[j].name == "Button0", summary |= base->frames[j].name == "UnitSummary";
        return grid && summary;
    };
    const bool own = root < 0 || !whole(std::size_t(root));
    if (own) {
        base = ask.glue.has_template(kGlossaryTemplate) ? ask.glue.scene(kGlossaryTemplate, ask.view_w, ask.view_h) : nullptr;
        if (!base || base->frames.empty() || !whole(0)) return false;
        root = 0;
    }
    std::vector<const GlossaryUnit*> all;
    for (const GlossaryUnit& u : glossary(ask.cat))
        if (race_of(u.category) == open_.race) all.push_back(&u);
    if (all.empty()) return false;
    if (std::none_of(all.begin(), all.end(), [&](const GlossaryUnit* u) { return u->id == unit_; })) unit_ = all[0]->id;

    RetailGlue::Scene s = *base;
    const float k = s.scale(), unit = float(ask.view_h) / units_high();
    if (own) {
        const float right = s.frames[0].rect.x + s.frames[0].rect.w, bottom = s.frames[0].rect.y + s.frames[0].rect.h;
        const float fit = std::min(1.0f, std::min(area.w / k / std::max(1.0f, right - s.frames[0].rect.x), area.h / k / std::max(1.0f, bottom - s.frames[0].rect.y)));
        if (fit < 1.0f) return false;
        move_to(s, area.x / k, area.y / k);
    }
    show_up_to(s, std::size_t(root));
    const std::size_t end = end_of(s, std::size_t(root));
    const int rows = (int(all.size()) + kAcross - 1) / kAcross, seen = kGrid / kAcross;
    first_ = std::clamp(first_, 0, std::max(0, rows - seen));
    more_ = first_ + seen < rows;

    UiPage page;
    const auto px = [&](std::size_t j) { return ui::Rect{s.frames[j].rect.x * k, s.frames[j].rect.y * k, s.frames[j].rect.w * k, s.frames[j].rect.h * k}; };
    const auto box = [&](std::size_t j, float inset) {
        const ui::Rect r = px(j);
        return ui::Rect{r.x / unit + inset, r.y / unit + inset, std::max(0.0f, r.w / unit - 2.0f * inset), std::max(0.0f, r.h / unit - 2.0f * inset)};
    };
    const auto parent_of = [&](std::size_t j) {
        std::size_t a = j;
        while (a > std::size_t(root) && s.frames[a].depth >= s.frames[j].depth) --a;
        return a;
    };
    const auto say = [&](std::size_t j, const std::string& text, const std::string& style) {
        s.frames[j].text.clear();
        s.props[j].has_text = false;
        if (!text.empty()) page.words(box(j, 0.0f), words(text, s.props[j].style.empty() ? style : s.props[j].style), 1.0f);
    };
    const auto put_line = [&](std::size_t j, const std::string& text) {
        s.frames[j].text = text;
        s.props[j].has_text = !text.empty();
    };
    const auto against = [&](const char* field) {
        std::vector<std::string> ids = ask.cat.array_links("CUnit", unit_, field);
        ids.erase(std::remove(ids.begin(), ids.end(), std::string()), ids.end());
        return ids;
    };
    const std::map<std::string, std::vector<Fact>> facts{{"Equipment", equipment_of(ask.cat, unit_)}, {"Upgrades", upgrades_of(ask.cat, unit_)}, {"Abilities", abilities_of(ask.cat, unit_)}};
    const std::map<std::string, std::vector<std::string>> others{{"Weak", against("GlossaryWeakArray")}, {"Strong", against("GlossaryStrongArray")}};

    rows_.clear();
    tips_.clear();
    ui::Rect grid{};
    std::map<std::string, ui::Rect> tip_rects;
    ui::PaintImage model;
    for (std::size_t j = std::size_t(root) + 1; j < end; ++j) {
        const std::string& name = s.frames[j].name;
        const std::string group = s.frames[parent_of(j)].name;
        if (const int n = number_after(name, "Button"); n >= 0) {
            const auto o = others.find(group);
            const std::size_t at = std::size_t(o == others.end() ? first_ * kAcross + n : n), count = o == others.end() ? all.size() : o->second.size();
            put(s, j, at < count);
            if (at >= count) continue;
            const std::string& id = o == others.end() ? all[at]->id : o->second[at];
            picture(page, box(j, kIconInset), icon_of(ask.cat, id), o == others.end() && kForbiddenRowsGrey && !ask.world.unit_allowed(ask.player, id));
            if (o != others.end()) tips_.push_back({group, ask.cat.unit_display_name(id).value_or(id), px(j)});
            else rows_.push_back({id, px(j)});
            if (o == others.end() && id == unit_) {
                const ui::Rect b = box(j, 0.0f);
                for (const ui::Rect& edge : {ui::Rect{b.x, b.y, b.w, 2.0f}, ui::Rect{b.x, b.y + b.h - 2.0f, b.w, 2.0f}, ui::Rect{b.x, b.y, 2.0f, b.h}, ui::Rect{b.x + b.w - 2.0f, b.y, 2.0f, b.h}}) page.fill(edge, 160, 220, 255, 1.0f);
            }
        } else if (const auto f = facts.find(group); f != facts.end() && number_after(name, "Icon") >= 0) {
            const std::size_t at = std::size_t(number_after(name, "Icon"));
            put(s, j, at < f->second.size());
            if (at >= f->second.size()) continue;
            const Fact& fact = f->second[at];
            picture(page, box(j, kIconInset), fact.icon, false);
            if (!fact.title.empty() || !fact.text.empty()) tips_.push_back({group, fact.title + (fact.title.empty() || fact.text.empty() ? "" : "<n/>") + fact.text, px(j)});
        } else if (const auto g = facts.find(name); g != facts.end()) {
            put(s, j, !g->second.empty());
        } else if (const auto w = others.find(name); w != others.end()) {
            put(s, j, !w->second.empty());
        } else if (name.compare(0, 14, "CommandTooltip") == 0) {
            put(s, j, false);
            tip_rects[name.substr(14)] = px(j);
        } else if (name == "ButtonListBorderImage") {
            grid = box(j, 0.0f);
            pitch_ = px(j).h / float(seen);
        } else if (name == "UnitName") {
            put_line(j, ask.cat.unit_display_name(unit_).value_or(unit_));
        } else if (name == "UnitSubtitle") {
            put(s, j, false);
        } else if (name == "AttributesLabel") {
            put_line(j, attributes_of(ask.cat, unit_));
        } else if (name == "VitalsLabel") {
            put_line(j, vitals_of(ask, unit_));
        } else if (name == "DescriptionLabel") {
            const std::string tip = button_text(ask.cat, "Tooltip", unit_);
            say(j, tip, "HelpPanelListBoxItemDescription");
        } else if (name == "UnitModelFrame") {
            const ui::Rect r = px(j);
            model = model_picture(ask, int(r.w), int(r.h));
            if (model.ok()) {
                campaign::DialogImage image;
                image.ref = kModelRef;
                page.image(box(j, 0.0f), image, 1.0f, {}, false);
            } else {
                const ui::Rect b = box(j, 0.0f);
                const float side = std::min(kFace, std::min(b.w, b.h));
                picture(page, {b.x + 0.5f * (b.w - side), b.y + 0.5f * (b.h - side), side, side}, icon_of(ask.cat, unit_), false);
            }
        }
    }
    if (rows > seen && grid.h > 0.0f) {
        const float part = grid.h / float(rows);
        page.fill({grid.x + grid.w - 2.0f * kBarWide, grid.y + part * float(first_), kBarWide, part * float(seen)}, 120, 180, 230, 0.8f);
    }
    ask.glue.paint(s, out, ask.view_w, ask.view_h, nullptr, [](const ui::SolvedFrame&) { return false; }, root);
    UiPageHost host = page_host(ask.glue);
    host.image = [&glue = ask.glue, model](const std::string& ref) { return ref == kModelRef ? model : glue.image(ref); };
    page.paint(host, unit, out, ask.view_w, ask.view_h);

    if (const Tip* t = tip()) {
        const UiWords said = words(t->text, "HelpPanelListBoxItemDescription");
        const UiSize size = measure_words(host, said, unit, kTipWide);
        const float wide = size.w + 2.0f * kGap + 1.0f, high = size.h + 2.0f * kGap;
        const auto at = tip_rects.find(t->group);
        const bool placed = at != tip_rects.end() && at->second.w > 0.0f && at->second.h > 0.0f;
        float x = placed ? at->second.x / unit : t->rect.x / unit, y = placed ? at->second.y / unit : t->rect.y / unit - high - kGap;
        x = std::clamp(x, 0.0f, std::max(0.0f, float(ask.view_w) / unit - wide));
        y = std::clamp(y, 0.0f, std::max(0.0f, units_high() - high));
        UiPage over;
        over.fill({x, y, wide, high}, 4, 11, 24, 0.95f);
        over.words({x + kGap, y + kGap, size.w + 1.0f, size.h + 1.0f}, said, 1.0f);
        over.paint(host, unit, out, ask.view_w, ask.view_h);
    }
    return true;
}

}
