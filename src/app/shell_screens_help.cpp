#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>

#include "omc/app/setting_trouble.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/shell_screens.hpp"
#include "omc/app/shell_scene_lease.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;

namespace {

bool help_old() {
    static const bool old = std::getenv("OMC_HELP_UI_OLD") != nullptr;
    return old;
}

bool faq_old() {
    static const bool old = std::getenv("OMC_HELP_FAQ_OLD") != nullptr;
    return old;
}

bool tab_hilite_old() {
    static const bool old = std::getenv("OMC_TAB_HILITE_OLD") != nullptr;
    return old;
}

bool hotkeys_list_old() {
    static const bool old = std::getenv("OMC_HOTKEYS_LIST_OLD") != nullptr;
    return old;
}

bool tutorial_chrome_old() {
    static const bool old = std::getenv("OMC_TUTORIAL_BAND_OLD") != nullptr;
    return old;
}

// The lit frame of the chosen tab button: a bright outline with glowing lines above and below, as the game draws it.
void tab_glow(Ui& ui, const Rect& r) {
    if (tab_hilite_old()) return;
    ui.publish_region("tab/lit", r);
    if (!ui.canvas()) return;
    const theme::Rgb c{150, 215, 255};
    ui.edge(r, c, 2.0f);
    ui.edge(r.inset(2), theme::Rgb{60, 140, 230}, 1.0f);
    const int in = std::max(4, r.w() / 5);
    ui.fill(Rect{r.x0 + in, r.y0 - 3, r.x1 - in, r.y0 - 1}, c, 220);
    ui.fill(Rect{r.x0 + in, r.y1 + 1, r.x1 - in, r.y1 + 3}, c, 220);
}

bool tutorial_cards_old() {
    static const bool old = std::getenv("OMC_TUTORIAL_CARDS_OLD") != nullptr;
    return old;
}

bool tutorial_old() {
    static const bool old = std::getenv("OMC_TUTORIAL_UI_OLD") != nullptr;
    return old;
}

Rect to_rect(const ui::Rect& r) { return Rect{int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h))}; }
ui::Rect to_ui(const Rect& r) { return ui::Rect{float(r.x0), float(r.y0), float(r.w()), float(r.h())}; }

std::string upper(std::string s) {
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool frame_skip(const ui::SolvedFrame& f) { return f.type == "BlurFrame" || f.name == "BackgroundBlur" || f.name == "LowImage"; }

// The index of a frame's last descendant plus one (frames are stored depth first).
std::size_t subtree_end(const RetailGlue::Scene& s, std::size_t root) {
    std::size_t j = root + 1;
    while (j < s.frames.size() && s.frames[j].depth > s.frames[root].depth) ++j;
    return j;
}

// Dialogs start hidden in the layout (the game shows them from code): show the frame and the frames above it.
void show_frame(RetailGlue::Scene& s, std::size_t i) {
    s.props[i].hidden = false;
    int d = s.frames[i].depth;
    for (std::size_t a = i; a-- > 0 && d > 0;)
        if (s.frames[a].depth < d) {
            s.props[a].hidden = false;
            d = s.frames[a].depth;
        }
}

float ppu_of(const Ui& ui) { return RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH; }

// One line of text in a layout style, in a box.
void label(Ui& ui, ShellCtx& ctx, const Rect& r, const std::string& text, const char* style, float scale = 1.0f) {
    RetailGlue* rg = ctx.retail();
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!rg || !out || text.empty()) return;
    rg->draw_label(*out, ui.view_w(), ui.view_h(), r.x0, r.y0, r.x1, r.y1, text, style, scale * ppu_of(ui), ui::FrameLook{}, 1.0f);
}

float text_px(Ui& ui, ShellCtx& ctx, const std::string& text, const char* style) {
    RetailGlue* rg = ctx.retail();
    if (!rg) return float(text.size()) * 8.0f;
    return rg->text_width(text, style, ppu_of(ui)) * ppu_of(ui);
}

// Greedy word wrap to a pixel width.
std::vector<std::string> wrap(Ui& ui, ShellCtx& ctx, const std::string& text, const char* style, float width_px) {
    std::vector<std::string> lines;
    std::string cur;
    std::size_t i = 0;
    while (i < text.size()) {
        std::size_t e = text.find(' ', i);
        if (e == std::string::npos) e = text.size();
        const std::string word = text.substr(i, e - i);
        const std::string trial = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && text_px(ui, ctx, trial, style) > width_px) {
            lines.push_back(cur);
            cur = word;
        } else {
            cur = trial;
        }
        i = e + 1;
    }
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

struct Para {
    std::string text;
    bool has_color = false;
    theme::Rgb color{255, 255, 255};
};

// The game's text markup reduced to paragraphs: <n/> starts a new one, <c val="rrggbb"> colours it, list items become bullets.
std::vector<Para> paragraphs(const std::string& raw) {
    std::vector<Para> out;
    Para cur;
    const auto flush = [&] {
        while (!cur.text.empty() && cur.text.back() == ' ') cur.text.pop_back();
        if (!cur.text.empty()) out.push_back(cur);
        cur = Para{};
    };
    for (std::size_t i = 0; i < raw.size();) {
        if (raw[i] != '<') {
            cur.text += raw[i++];
            continue;
        }
        const std::size_t e = raw.find('>', i);
        if (e == std::string::npos) {
            cur.text += raw[i++];
            continue;
        }
        const std::string tag = raw.substr(i, e - i + 1);
        if (tag == "<n/>" || tag == "<N/>" || tag == "<li>") {
            flush();
            if (tag == "<li>") cur.text = "- ";
        } else if (tag.rfind("<c val=\"", 0) == 0 && tag.size() >= 8 + 6) {
            if (!cur.text.empty()) flush();
            cur.has_color = true;
            if (tag[8] == '#') {
                // A named colour of the game's style sheet: the "can attack" notes are yellow, the rest white.
                cur.color = tag.find("ColorAttackInfo") != std::string::npos ? theme::Rgb{255, 255, 138} : theme::Rgb{255, 255, 255};
            } else {
                const unsigned v = unsigned(std::strtoul(tag.substr(8, 6).c_str(), nullptr, 16));
                cur.color = theme::Rgb{std::uint8_t(v >> 16), std::uint8_t(v >> 8), std::uint8_t(v)};
            }
        } else if (tag == "</c>" || tag == "</li>") {
            flush();
        }
        i = e + 1;
    }
    flush();
    return out;
}

// "Select Single Target <s val="@@HelpControlsPanelHeaderHighlight">(Left-click)</s>": the name and the highlighted part.
void split_name(const std::string& raw, std::string& name, std::string& keys) {
    name = raw;
    keys.clear();
    const std::size_t a = raw.find("<s ");
    if (a == std::string::npos) return;
    name = raw.substr(0, a);
    const std::size_t b = raw.find('>', a);
    const std::size_t c = raw.find("</s>", a);
    if (b != std::string::npos && c != std::string::npos && c > b) keys = raw.substr(b + 1, c - b - 1);
    while (!name.empty() && name.back() == ' ') name.pop_back();
}

// The client's overlay font draws single bytes: typographic punctuation of the game's texts becomes plain ASCII.
std::string ascii_punct(const std::string& s) {
    static const struct {
        const char* from;
        const char* to;
    } kMap[] = {{"\xE2\x80\x99", "'"}, {"\xE2\x80\x98", "'"}, {"\xE2\x80\x9C", "\""}, {"\xE2\x80\x9D", "\""}, {"\xE2\x80\x93", "-"},
                {"\xE2\x80\x94", "-"}, {"\xE2\x80\xA2", "-"},  {"\xE2\x80\xA6", "..."}, {"\xC2\xA0", " "}};
    std::string out = s;
    for (const auto& m : kMap)
        for (std::size_t p; (p = out.find(m.from)) != std::string::npos;) out.replace(p, std::strlen(m.from), m.to);
    return out;
}

std::string ui_string(ShellCtx& ctx, const std::string& key) {
    const data::Catalog& cat = ctx.catalog();
    if (const std::string* v = cat.strings().find("UI/" + key)) return ascii_punct(*v);
    if (RetailGlue* rg = ctx.retail()) return ascii_punct(rg->text("@UI/" + key));
    return std::string();
}

struct HelpUnit {
    std::string id, name, attrs, tip, icon;
    double life = 0, shields = 0, armor = 0;
    int priority = 0;
    std::vector<std::string> strong, weak;
};

struct HelpData {
    const data::Catalog* cat = nullptr;
    std::vector<HelpUnit> units[3];
};

const char* const kRaceWord[3] = {"Protoss", "Terran", "Zerg"};

const HelpData& help_data(ShellCtx& ctx) {
    static HelpData hd;
    const data::Catalog& cat = ctx.catalog();
    if (hd.cat == &cat) return hd;
    hd = HelpData{};
    hd.cat = &cat;
    for (const std::string& id : cat.ids("CUnit")) {
        const auto category = cat.scalar("CUnit", id, "GlossaryCategory");
        if (!category) continue;
        int race = -1;
        for (int r = 0; r < 3; ++r)
            if (*category == std::string("Unit/Category/") + kRaceWord[r] + "Units") race = r;
        if (race < 0) continue;
        HelpUnit u;
        u.id = id;
        u.name = cat.unit_display_name(id).value_or(id);
        u.priority = int(cat.scalar_num("CUnit", id, "GlossaryPriority").value_or(0));
        const data::Catalog::UnitStats st = cat.unit_stats(id);
        u.life = st.life_max;
        u.shields = st.shields_max;
        u.armor = st.life_armor;
        for (const core::XmlNode& n : cat.resolved("CUnit", id)) {
            if (n.name != "Attributes") continue;
            const std::string* idx = n.attr("index");
            const std::string* val = n.attr("value");
            if (!idx || !val || *val != "1") continue;
            const std::string* nm = cat.strings().find("e_unitAttribute" + *idx);
            if (!u.attrs.empty()) u.attrs += " - ";
            u.attrs += nm ? *nm : *idx;
        }
        if (const std::string* tip = cat.strings().find("Button/Tooltip/" + id)) u.tip = *tip;
        if (const auto icon = cat.scalar("CButton", id, "Icon")) {
            u.icon = *icon;
            for (char& c : u.icon)
                if (c == '\\') c = '/';
        }
        u.strong = cat.array_links("CUnit", id, "GlossaryStrongArray");
        u.weak = cat.array_links("CUnit", id, "GlossaryWeakArray");
        hd.units[race].push_back(std::move(u));
    }
    for (auto& v : hd.units)
        std::stable_sort(v.begin(), v.end(), [](const HelpUnit& a, const HelpUnit& b) { return a.priority < b.priority; });
    return hd;
}

const HelpUnit* find_unit(const HelpData& hd, const std::string& id) {
    for (const auto& v : hd.units)
        for (const HelpUnit& u : v)
            if (u.id == id) return &u;
    return nullptr;
}

// The button picture of a unit: its button of the same name, else the picture file the game names after the unit.
const IconAtlas::Icon* unit_icon(ShellCtx& ctx, const std::string& unit_id, const std::string& name = std::string(), int race = -1) {
    const data::Catalog& cat = ctx.catalog();
    const auto icon = cat.scalar("CButton", unit_id, "Icon");
    if (icon && !icon->empty()) {
        std::string path = *icon;
        for (char& c : path)
            if (c == '\\') c = '/';
        const IconAtlas::Icon* ic = ctx.data_image(path);
        if (ic && ic->ok()) return ic;
    }
    if (name.empty() || race < 0) return nullptr;
    std::string flat;
    for (char c : name)
        if (std::isalnum(static_cast<unsigned char>(c))) flat += char(std::tolower(static_cast<unsigned char>(c)));
    const std::string race_word = lower(kRaceWord[race]);
    for (const char* kind : {"unit", "ability"}) {
        const IconAtlas::Icon* ic = ctx.data_image("Assets/Textures/btn-" + std::string(kind) + "-" + race_word + "-" + flat + ".dds");
        if (ic && ic->ok()) return ic;
    }
    const IconAtlas::Icon* ic = ctx.data_image("Assets/Textures/btn-ability-" + race_word + "-" + flat + ".dds");
    return ic && ic->ok() ? ic : nullptr;
}

enum Page { kWelcome, kControls, kMechanics, kFaq, kProtoss, kTerran, kZerg, kTreeProtoss, kTreeTerran, kTreeZerg, kPageCount };

struct PageDef {
    const char* id;
    const char* key;
    const char* fallback;
};

const PageDef kPages[kPageCount] = {
    {"Welcome", "HelpMenuDialogNavButton_Welcome", "Welcome"},
    {"Controls", "HelpMenuDialogNavButton_Controls", "Controls"},
    {"Mechanics", "HelpMenuDialogNavButton_GameMechanics", "Game Mechanics"},
    {"Faq", "", "FAQ"},
    {"ProtossUnits", "HelpMenuDialogTechGlossary_Control_Unit/Category/ProtossUnits", "Protoss Units"},
    {"TerranUnits", "HelpMenuDialogTechGlossary_Control_Unit/Category/TerranUnits", "Terran Units"},
    {"ZergUnits", "HelpMenuDialogTechGlossary_Control_Unit/Category/ZergUnits", "Zerg Units"},
    {"ProtossTree", "HelpMenuDialogTechTree_Control_Prot", "Protoss Tech Tree"},
    {"TerranTree", "HelpMenuDialogTechTree_Control_Terr", "Terran Tech Tree"},
    {"ZergTree", "HelpMenuDialogTechTree_Control_Zerg", "Zerg Tech Tree"},
};

struct ControlGroup {
    const char* category;
    std::vector<const char*> items;
};

const std::vector<ControlGroup>& control_groups() {
    static const std::vector<ControlGroup> v = {
        {"Selection", {"SelectSingleTarget", "SelectMultipleTargets", "AddToSelection", "SelectUnitType", "SelectArmy", "SelectIdleWorker", "CycleSubgroups"}},
        {"BasicUnitCommands", {"AttackMove", "Move", "FocusFire"}},
        {"AdvancedUnitCommands", {"Stop", "HoldPosition", "Patrol", "Follow", "Queueing", "Animations"}},
        {"ControlGroups", {"AssignControlGroup", "AddRemoveControlGroup", "OverrideControlGroup", "SelectControlGroup", "CenterControlGroup"}},
        {"CameraControls", {"MoveMapMiddleMouse", "CameraFollow", "SaveLocation", "RecallLocation", "CycleBases", "CycleNotifications"}},
        {"Communication", {"InitiateChat", "AllChat", "AlliedChat", "PartyChat", "CycleRecipients", "Reply", "Block", "Ping", "Advanced_Ping"}},
    };
    return v;
}

const char* const kTutorialMap = "campaigns/void.sc2campaign/base.sc2maps/maps/campaign/sc2tutorial.sc2map";

const char* band_label(int k) {
    static const char* const n[3] = {"BeginnerButton", "IntermediateButton", "VeteranButton"};
    return n[k];
}

const char* const kMechItems[][2] = {
    {"Minerals", "minerals"},
    {"ReducedMineralFields", "reducedmineralfields"},
    {"RichMinerals", "richminerals"},
    {"VespeneGeysers", "vespene"},
    {"RichVespeneGeysers", "richvespene"},
    {"LineOfSight", "bushes"},
    {"DestructibleRocks", "destructible"},
    {"FallingRocks", "collapsible"},
    {"XelNagaWatchTower", "xelnaga"},
    {"HighLowGround", "highground"},
    {"FogOfWar", "fog"},
    {"AccelerationZoneGenerators", "accelerationzonegenerators"},
    {"InhibitorZoneGenerators", "inhibitorzonegenerators"},
};

struct Placed {
    RetailGlue::Scene s;
    bool ok = false;
};

// A layout template laid into a pixel box: the same mapping paint_template_at uses, kept so the caller can read where frames landed.
Placed place_template(RetailGlue& rg, const std::string& tpl, const ui::Rect& px, std::uint32_t w, std::uint32_t h, const std::vector<std::string>& show, bool top_left = false) {
    Placed out;
    const RetailGlue::Scene* base = rg.scene(tpl, w, h, show);
    if (!base || base->frames.empty() || px.w <= 0.0f || px.h <= 0.0f) return out;
    out.s = *base;
    RetailGlue::Scene& s = out.s;
    const float k = s.scale();
    const ui::Rect root = s.frames[0].rect;
    const ui::Rect t{px.x / k, px.y / k, px.w / k, px.h / k};
    const auto map = [](float v, float r0, float rw, float t0, float tw) {
        const float lo = v - r0, hi = r0 + rw - v;
        return lo <= hi ? t0 + lo : t0 + tw - hi;
    };
    for (std::size_t j = 0; j < s.frames.size(); ++j) {
        ui::Rect& r = s.frames[j].rect;
        if (j == 0) {
            r = t;
            continue;
        }
        const bool corner = r.x + r.w * 0.5f > root.x + root.w * 0.6f && r.y + r.h * 0.5f > root.y + root.h * 0.8f;
        if (top_left && !corner) {
            r = ui::Rect{t.x + (r.x - root.x), t.y + (r.y - root.y), r.w, r.h};
            continue;
        }
        const float x0 = map(r.x, root.x, root.w, t.x, t.w), x1 = map(r.x + r.w, root.x, root.w, t.x, t.w);
        const float y0 = map(r.y, root.y, root.h, t.y, t.h), y1 = map(r.y + r.h, root.y, root.h, t.y, t.h);
        r = ui::Rect{x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
    }
    out.ok = true;
    return out;
}

bool nav_button(Ui& ui, ShellCtx& ctx, const std::string& id, const Rect& r, const std::string& text, bool selected, const std::string& hint) {
    RetailGlue* rg = ctx.retail();
    Opts o;
    o.hint = hint;
    Ui::BareLook bl;
    const Rect hit{r.x0, r.y0 + r.h() / 8, r.x1, r.y1 - r.h() / 8};
    const bool pressed = ui.bare_button(id, hit, text, o, &bl);
    ui::FrameLook lk;
    lk.hover = bl.hover;
    lk.pressed = bl.pressed;
    lk.toggled = selected ? 1.0f : 0.0f;
    if (rg && ui.canvas()) rg->paint_template_at("StandardBattlenetTemplates/BattlenetVerticalTabButtonTemplate", to_ui(r), *ui.canvas(), ui.view_w(), ui.view_h(), text, lk);
    if (selected) tab_glow(ui, hit);
    ui.focus_outline(hit, bl.focused);
    return pressed;
}

void slot(Ui& ui, const Rect& r, const IconAtlas::Icon* icon, bool selected = false) {
    ui.fill(r, theme::Rgb{5, 12, 30}, 255);
    if (icon) ui.picture(r.inset(std::max(1, r.w() / 12)), icon, draw::Fit::Contain);
    ui.edge(r, selected ? theme::Rgb{190, 240, 255} : theme::Rgb{36, 96, 200}, 2.0f);
    ui.edge(r.inset(2), selected ? theme::Rgb{90, 170, 240} : theme::Rgb{12, 40, 96}, 1.0f);
}

// Text sizes are layout points; the layout canvas is 1200 high, the pixel reference here 864.
theme::Type tt(float px_ref, theme::Face face = theme::Face::Standard) { return theme::Type{int(std::lround(px_ref * 1200.0f / 864.0f)), 0.0f, face}; }

struct PageCtx {
    Ui& ui;
    ShellCtx& ctx;
    RetailGlue& rg;
    Rect panel;
    float f;
    int P(float v) const { return int(std::lround(v * f)); }
};

void button_art(PageCtx& pc, const std::string& id, const Rect& r, const std::string& text, bool enabled, const std::string& hint, const char* trigger, bool* clicked) {
    Opts o;
    o.hint = hint;
    o.enabled = enabled;
    o.why_disabled = "This needs the online service.";
    if (trigger) o.trigger = trigger;
    Ui::BareLook bl;
    const bool hit = pc.ui.bare_button(id, r, text, o, &bl);
    if (clicked) *clicked = hit;
    ui::FrameLook lk;
    lk.hover = bl.hover;
    lk.pressed = bl.pressed;
    lk.disabled = !enabled;
    if (pc.ui.canvas()) pc.rg.paint_template_at("StandardBattlenetTemplates/BattlenetStandardButtonTemplate", to_ui(r), *pc.ui.canvas(), pc.ui.view_w(), pc.ui.view_h(), text, lk);
    pc.ui.focus_outline(r, bl.focused);
}

void welcome_page(PageCtx& pc) {
    Ui& ui = pc.ui;
    const Rect in = pc.panel.inset(pc.P(4.0f));
    ui.fill(in, theme::Rgb{3, 9, 20}, 255);
    struct Band {
        const char* art;
        const char* header;
        const char* head_fallback;
        const char* text;
        const char* b1;
        const char* b1_fallback;
        const char* b2;
        const char* b2_fallback;
        const char* id1;
        const char* id2;
    };
    const Band bands[3] = {
        {"@UI/HelpMenuDialogWelcomeBgTop", "HelpWelcomePanel_LearningToPlayHeader", "HOW TO PLAY", "HelpWelcomePanel_LearningToPlayText", "HelpWelcomePanel_PlayTutorial", "PLAY TUTORIAL",
         "HelpWelcomePanel_GoToOnlineGuide", "GO TO ONLINE GUIDE", "help/tutorial", "help/guide"},
        {"@UI/HelpMenuDialogWelcomeBgMiddle", "HelpWelcomePanel_FindGroupsHeader", "JOIN A GROUP", nullptr, "HelpWelcomePanel_FindGroups", "FIND GROUPS", nullptr, nullptr, "help/groups", nullptr},
        {"@UI/HelpMenuDialogWelcomeBgBottom", "HelpWelcomePanel_NeedHelpHeader", "NEED HELP?", nullptr, "HelpWelcomePanel_GoToSupportSite", "GO TO SUPPORT SITE", "HelpWelcomePanel_ManageAccount",
         "MANAGE ACCOUNT", "help/support", "help/account"},
    };
    const int bh = in.h() / 3;
    for (int b = 0; b < 3; ++b) {
        const Rect r{in.x0, in.y0 + b * bh, in.x1, in.y0 + (b + 1) * bh};
        if (const IconAtlas::Icon* art = pc.ctx.glue_image(bands[b].art)) ui.stretch(r, art, 255);
        ui.fill(Rect{r.x0, r.y1 - 1, r.x1, r.y1}, theme::Rgb{20, 60, 110}, 255);
        std::string head = ui_string(pc.ctx, bands[b].header);
        if (head.empty()) head = bands[b].head_fallback;
        const int cx = (r.x0 + r.x1) / 2 + pc.P(120.0f);
        label(ui, pc.ctx, Rect{cx - pc.P(200.0f), r.y0 + pc.P(26.0f), cx + pc.P(200.0f), r.y0 + pc.P(54.0f)}, head, "HelpWelcomePanelHeader");
        if (bands[b].text) {
            const std::string text = ui_string(pc.ctx, bands[b].text);
            label(ui, pc.ctx, Rect{cx - pc.P(250.0f), r.y0 + pc.P(58.0f), cx + pc.P(250.0f), r.y0 + pc.P(78.0f)}, text, "HelpWelcomePanelText");
        }
        const int bw = pc.P(274.0f), bhh = pc.P(54.0f);
        int y = r.y0 + pc.P(92.0f);
        for (int k = 0; k < 2; ++k) {
            const char* key = k ? bands[b].b2 : bands[b].b1;
            if (!key) continue;
            std::string text = ui_string(pc.ctx, key);
            if (text.empty()) text = k ? bands[b].b2_fallback : bands[b].b1_fallback;
            const Rect br{cx - bw / 2, y, cx + bw / 2, y + bhh};
            const bool tutorial = b == 0 && k == 0;
            bool hit = false;
            button_art(pc, k ? bands[b].id2 : bands[b].id1, br, text, tutorial && !tutorial_old() && pc.ctx.router.edge_for("menu/Tutorial") != nullptr,
                       tutorial ? "Open the tutorial." : "Needs the online service.", tutorial ? "menu/Tutorial" : nullptr, &hit);
            if (hit && tutorial) pc.ctx.router.follow("menu/Tutorial");
            y += bhh + pc.P(6.0f);
        }
    }
}

void controls_page(PageCtx& pc) {
    Ui& ui = pc.ui;
    UiState& st = ui.state();
    const Rect in = pc.panel.inset(pc.P(4.0f));
    ui.fill(in, theme::Rgb{3, 9, 20}, 255);
    if (const IconAtlas::Icon* art = pc.ctx.glue_image("@UI/HelpMenuDialogControlsBg")) ui.stretch(Rect{pc.panel.x0 + pc.panel.w() * 3 / 10, in.y0, in.x1, in.y1}, art, 255);
    int& mode = st.num["help/controls_mode"];
    std::string basic = ui_string(pc.ctx, "HelpControlsPanel_Pulldown_Basic"), full = ui_string(pc.ctx, "HelpControlsPanel_Pulldown_Full");
    if (basic.empty()) basic = "BASIC CONTROLS";
    if (full.empty()) full = "FULL CONTROL LIST";
    const Rect pd{pc.panel.x0 + pc.P(26.0f), pc.panel.y0 + pc.P(29.0f), pc.panel.x0 + pc.P(26.0f + 243.0f), pc.panel.y0 + pc.P(29.0f + 34.0f)};
    ui.set_pulldown_template("StandardTemplates/StandardPulldownTemplate");
    Opts po;
    po.hint = "Show the basic controls or the whole list.";
    ui.dropdown("help/controls_mode", pd, std::vector<std::string>{basic, full}, mode, po);

    struct Row {
        int kind = 0;  // 0 category, 1 category note, 2 item name, 3 item text, 4 gap
        std::string a, b;
        bool yellow = false;
    };
    std::vector<Row> rows;
    const int text_w = in.w() - pc.P(60.0f);
    const auto add_group = [&](const char* category, const std::vector<const char*>& items) {
        rows.push_back({0, upper(ui_string(pc.ctx, std::string("HelpControlCategory_") + category + "_Name")), "", false});
        rows.push_back({0, "", "", false});
        rows.push_back({1, ui_string(pc.ctx, std::string("HelpControlCategory_") + category + "_Description"), "", false});
        rows.push_back({4, "", "", false});
        for (const char* item : items) {
            std::string name, keys;
            split_name(ui_string(pc.ctx, std::string("HelpControl_") + item + "_Name"), name, keys);
            if (name.empty()) continue;
            rows.push_back({2, name, keys, false});
            for (const Para& p : paragraphs(ui_string(pc.ctx, std::string("HelpControl_") + item + "_Description")))
                for (const std::string& line : wrap(ui, pc.ctx, p.text, "HelpControlsPanelText", float(text_w)))
                    rows.push_back({3, line, "", p.has_color});
            rows.push_back({4, "", "", false});
        }
    };
    if (mode == 0) {
        add_group("Selection", {"SelectSingleTarget", "SelectMultipleTargets", "SelectArmy"});
        add_group("BasicUnitCommands", {"AttackMove", "Move", "FocusFire"});
    } else {
        for (const ControlGroup& g : control_groups()) add_group(g.category, g.items);
    }
    const int pitch = pc.P(16.0f);
    const Rect vp{in.x0 + pc.P(26.0f), pc.panel.y0 + pc.P(80.0f), in.x1 - pc.P(26.0f), in.y1 - pc.P(6.0f)};
    int sel = -1;
    const Ui::Range rg = ui.list("help/controls", vp, int(rows.size()), pitch, pitch, 1, sel);
    for (int i = rg.first; i < rg.first + rg.count; ++i) {
        const Row& r = rows[std::size_t(i)];
        const Rect rr = ui.list_item_rect(i);
        if (r.kind == 0 && !r.a.empty()) {
            label(ui, pc.ctx, Rect{rr.x0, rr.y0 - pc.P(2.0f), rr.x1, rr.y0 + pc.P(28.0f)}, r.a, "HelpControlsPanelSection");
        } else if (r.kind == 1) {
            ui.text(rr, r.a, tt(11.0f), theme::Rgb{150, 175, 205}, Align::Left);
        } else if (r.kind == 2) {
            const Rect nr{rr.x0 + pc.P(8.0f), rr.y0, rr.x1, rr.y1 + pc.P(4.0f)};
            label(ui, pc.ctx, nr, r.a, "HelpControlsPanelHeader");
            if (!r.b.empty()) {
                const int w = int(text_px(ui, pc.ctx, r.a + " ", "HelpControlsPanelHeader"));
                label(ui, pc.ctx, Rect{nr.x0 + w, nr.y0, nr.x1, nr.y1}, r.b, "HelpControlsPanelHeaderHighlight");
            }
        } else if (r.kind == 3) {
            ui.text(Rect{rr.x0 + pc.P(10.0f), rr.y0, rr.x1, rr.y1}, r.a, tt(11.0f), r.yellow ? theme::Rgb{255, 255, 138} : theme::Rgb{200, 214, 232}, Align::Left);
        }
    }
    ui.list_end();
    ui.scrollbar("help/controls", Rect{vp.x1, vp.y0, vp.x1 + pc.P(10.0f), vp.y1});
}

void mechanics_page(PageCtx& pc) {
    Ui& ui = pc.ui;
    const Rect in = pc.panel.inset(pc.P(4.0f));
    ui.fill(in, theme::Rgb{3, 9, 20}, 255);
    const int block = pc.P(100.0f);
    const Rect vp{in.x0 + pc.P(26.0f), in.y0 + pc.P(6.0f), in.x1 - pc.P(26.0f), in.y1 - pc.P(6.0f)};
    int sel = -1;
    const int n = int(sizeof(kMechItems) / sizeof(kMechItems[0]));
    const Ui::Range rg = ui.list("help/mechanics", vp, n, block, block, 1, sel);
    for (int i = rg.first; i < rg.first + rg.count; ++i) {
        const Rect rr = ui.list_item_rect(i);
        const std::string key = std::string("HelpGameMechanic_") + kMechItems[i][0];
        const IconAtlas::Icon* ic = pc.ctx.data_image(std::string("Assets/Textures/ui_glues_helpmenu_gamemechanics_") + kMechItems[i][1] + ".dds");
        const Rect ir{rr.x0, rr.y0 + pc.P(2.0f), rr.x0 + pc.P(92.0f), rr.y0 + pc.P(94.0f)};
        ui.fill(ir, theme::Rgb{6, 14, 28}, 255);
        if (ic && ic->ok()) ui.picture(ir.inset(pc.P(2.0f)), ic, draw::Fit::Cover);
        ui.edge(ir, theme::Rgb{24, 60, 112}, 1.0f);
        const int x = ir.x1 + pc.P(10.0f);
        label(ui, pc.ctx, Rect{x, rr.y0 + pc.P(2.0f), rr.x1, rr.y0 + pc.P(20.0f)}, ui_string(pc.ctx, key + "_Name"), "HelpGameMechanicsPanelHeader");
        int y = rr.y0 + pc.P(26.0f);
        for (const Para& p : paragraphs(ui_string(pc.ctx, key + "_Description"))) {
            for (const std::string& line : wrap(ui, pc.ctx, p.text, "HelpGameMechanicsPanelText", float(rr.x1 - x)))
                if (y + pc.P(15.0f) <= rr.y1) {
                    ui.text(Rect{x, y, rr.x1, y + pc.P(15.0f)}, line, tt(11.0f), theme::Rgb{200, 214, 232}, Align::Left);
                    y += pc.P(15.0f);
                }
        }
    }
    ui.list_end();
    ui.scrollbar("help/mechanics", Rect{vp.x1, vp.y0, vp.x1 + pc.P(10.0f), vp.y1});
}

void faq_page(PageCtx& pc) {
    Ui& ui = pc.ui;
    const Rect in = pc.panel.inset(pc.P(4.0f));
    ui.fill(in, theme::Rgb{3, 9, 20}, 255);
    const Rect vp{in.x0 + pc.P(26.0f), in.y0 + pc.P(16.0f), in.x1 - pc.P(26.0f), in.y1 - pc.P(6.0f)};
    struct Row {
        bool question = false;
        std::string text;
    };
    std::vector<Row> rows;
    for (const auto& qa : help_faq()) {
        for (const std::string& line : wrap(ui, pc.ctx, qa.first, "HelpControlsPanelHeader", float(vp.w() - pc.P(20.0f)))) rows.push_back({true, line});
        for (const std::string& line : wrap(ui, pc.ctx, qa.second, "HelpControlsPanelText", float(vp.w() - pc.P(30.0f)))) rows.push_back({false, line});
        rows.push_back({false, ""});
    }
    const int pitch = pc.P(17.0f);
    int sel = -1;
    const Ui::Range rg = ui.list("help/faq", vp, int(rows.size()), pitch, pitch, 1, sel);
    for (int i = rg.first; i < rg.first + rg.count; ++i) {
        const Row& r = rows[std::size_t(i)];
        const Rect rr = ui.list_item_rect(i);
        if (r.text.empty()) continue;
        if (r.question) label(ui, pc.ctx, Rect{rr.x0, rr.y0, rr.x1, rr.y1 + pc.P(4.0f)}, r.text, "HelpControlsPanelHeader");
        else ui.text(Rect{rr.x0 + pc.P(10.0f), rr.y0, rr.x1, rr.y1}, r.text, tt(11.0f), theme::Rgb{200, 214, 232}, Align::Left);
    }
    ui.list_end();
    ui.scrollbar("help/faq", Rect{vp.x1, vp.y0, vp.x1 + pc.P(10.0f), vp.y1});
}

void units_page(PageCtx& pc, int race) {
    Ui& ui = pc.ui;
    UiState& st = ui.state();
    const HelpData& hd = help_data(pc.ctx);
    const std::vector<HelpUnit>& units = hd.units[race];
    const Rect in = pc.panel.inset(pc.P(4.0f));
    ui.fill(in, theme::Rgb{3, 9, 20}, 255);
    std::string& sel = st.str["help/unit"];
    const HelpUnit* cur = find_unit(hd, sel);
    if (!cur || std::find_if(units.begin(), units.end(), [&](const HelpUnit& u) { return u.id == sel; }) == units.end()) cur = units.empty() ? nullptr : &units.front();
    if (cur) sel = cur->id;
    const int x0 = pc.panel.x0 + pc.P(8.0f), y0 = pc.panel.y0 + pc.P(11.0f);
    ui.fill(Rect{in.x0, in.y0, in.x1, pc.panel.y0 + pc.P(200.0f)}, theme::Rgb{4, 11, 24}, 255);
    ui.fill(Rect{in.x0, pc.panel.y0 + pc.P(200.0f), in.x1, pc.panel.y0 + pc.P(201.0f)}, theme::Rgb{24, 66, 120}, 255);
    for (std::size_t i = 0; i < units.size(); ++i) {
        const int col = int(i % 16), row = int(i / 16);
        const Rect r{x0 + int(std::lround(float(col) * 57.5f * pc.f)), y0 + row * pc.P(64.0f), 0, 0};
        const Rect rr{r.x0, r.y0, r.x0 + pc.P(55.0f), r.y0 + pc.P(55.0f)};
        Opts o;
        o.hint = units[i].name;
        Ui::BareLook bl;
        if (ui.bare_button("help/unit:" + units[i].id, rr, units[i].name, o, &bl)) sel = units[i].id;
        slot(ui, rr, unit_icon(pc.ctx, units[i].id, units[i].name, race), units[i].id == sel);
        ui.focus_outline(rr, bl.focused);
    }
    if (!cur) return;
    // Name band.
    const Rect band{in.x0, pc.panel.y0 + pc.P(206.0f), in.x1, pc.panel.y0 + pc.P(255.0f)};
    ui.fill(band, theme::Rgb{58, 66, 76}, 255);
    ui.text(Rect{band.x0 + pc.P(8.0f), band.y0 + pc.P(2.0f), band.x1, band.y0 + pc.P(30.0f)}, cur->name, tt(22.0f, theme::Face::HeaderExtended), theme::Rgb{240, 244, 250}, Align::Left);
    ui.text(Rect{band.x0 + pc.P(8.0f), band.y0 + pc.P(30.0f), band.x1, band.y1}, cur->attrs, tt(11.5f), theme::Rgb{230, 236, 244}, Align::Left);
    ui.publish_region("help/unit_name", band, cur->name);
    // Picture box.
    const Rect model{in.x0 + pc.P(4.0f), band.y1 + pc.P(7.0f), in.x0 + pc.P(341.0f), band.y1 + pc.P(295.0f)};
    ui.fill(model, theme::Rgb{3, 8, 18}, 255);
    ui.edge(model, theme::Rgb{36, 60, 96}, 1.0f);
    if (const IconAtlas::Icon* ic = unit_icon(pc.ctx, cur->id, cur->name, race)) ui.picture(model.inset(pc.P(40.0f)), ic, draw::Fit::Contain, 3.0f);
    // Description.
    int y = pc.panel.y0 + pc.P(246.0f) + pc.P(90.0f);
    const int cx = in.x0 + pc.P(526.0f);
    for (const Para& p : paragraphs(cur->tip)) {
        for (const std::string& line : wrap(ui, pc.ctx, p.text, "HelpGameMechanicsPanelText", float(pc.P(330.0f)))) {
            ui.text(Rect{cx - pc.P(200.0f), y, cx + pc.P(200.0f), y + pc.P(17.0f)}, line, tt(12.0f), p.has_color ? p.color : theme::Rgb{235, 240, 248}, Align::Centre);
            y += pc.P(17.0f);
        }
        y += pc.P(17.0f);
    }
    // Vitals under the picture.
    int vy = model.y1 + pc.P(66.0f);
    const int vx = (model.x0 + model.x1) / 2;
    const auto vital = [&](const char* word, double v) {
        std::string w = ui_string(pc.ctx, std::string(word) + "_Colon");
        if (w.empty()) w = std::string(word) + ":";
        char num[32];
        std::snprintf(num, sizeof(num), "%d", int(std::lround(v)));
        ui.text(Rect{vx - pc.P(110.0f), vy, vx - pc.P(4.0f), vy + pc.P(15.0f)}, w, tt(10.5f), theme::Rgb{200, 208, 220}, Align::Right);
        ui.text(Rect{vx + pc.P(4.0f), vy, vx + pc.P(110.0f), vy + pc.P(15.0f)}, num, tt(10.5f, theme::Face::HeaderExtended), theme::Rgb{245, 248, 252}, Align::Left);
        vy += pc.P(14.0f);
    };
    if (cur->shields > 0) vital("Shields", cur->shields);
    vital("Life", cur->life);
    vital("Armor", cur->armor);
    // Strong and weak against, abilities, upgrades.
    const auto slots = [&, race](const char* key, const char* fallback, theme::Rgb c, int x, int yy, const std::vector<std::string>& ids) {
        std::string t = ui_string(pc.ctx, key);
        if (t.empty()) t = fallback;
        ui.text(Rect{x, yy - pc.P(4.0f), x + pc.P(200.0f), yy + pc.P(12.0f)}, t, tt(11.0f), c, Align::Left);
        for (int k = 0; k < 4; ++k) {
            const Rect r{x + k * pc.P(59.0f), yy + pc.P(14.0f), x + k * pc.P(59.0f) + pc.P(50.0f), yy + pc.P(64.0f)};
            const IconAtlas::Icon* ic = k < int(ids.size()) ? unit_icon(pc.ctx, ids[std::size_t(k)], pc.ctx.catalog().unit_display_name(ids[std::size_t(k)]).value_or(std::string()), race) : nullptr;
            if (ic) {
                slot(ui, r, ic);
            } else {
                ui.fill(r, theme::Rgb{4, 10, 22}, 255);
                ui.edge(r, theme::Rgb{16, 34, 62}, 1.0f);
            }
        }
    };
    const int sx = in.x0 + pc.P(389.0f), wx = in.x0 + pc.P(631.0f);
    slots("StrongAgainst_Colon", "Strong Against:", theme::Rgb{40, 220, 60}, sx, pc.panel.y0 + pc.P(483.0f), cur->strong);
    slots("WeakAgainst_Colon", "Weak Against:", theme::Rgb{240, 50, 50}, wx, pc.panel.y0 + pc.P(483.0f), cur->weak);
    slots("Abilities_Colon", "Abilities:", theme::Rgb{235, 240, 248}, sx, pc.panel.y0 + pc.P(567.0f), {});
    slots("Upgrades_Colon", "Upgrades:", theme::Rgb{235, 240, 248}, wx, pc.panel.y0 + pc.P(567.0f), {});
}

void tree_page(PageCtx& pc, int race) {
    Ui& ui = pc.ui;
    const HelpData& hd = help_data(pc.ctx);
    (void)hd;
    const data::Catalog& cat = pc.ctx.catalog();
    static const char* const kCategory[3] = {"CategoryFrame_Prot_Void", "CategoryFrame_Terr_Void", "CategoryFrame_Zerg_Void"};
    static const char* const kSuffix[3] = {"Prot", "Terr", "Zerg"};
    const Rect in = pc.panel.inset(pc.P(4.0f));
    ui.fill(in, theme::Rgb{3, 9, 20}, 255);
    Placed pl = place_template(pc.rg, "TechTreePanel/TechTreeTemplate", to_ui(pc.panel), ui.view_w(), ui.view_h(), {kCategory[race]}, true);
    if (!pl.ok) return;
    RetailGlue::Scene& s = pl.s;
    const int c = pc.rg.find(s, kCategory[race]);
    if (c < 0) return;
    struct Slot {
        Rect r;
        std::string unit;
    };
    std::vector<Slot> icons, lines;
    std::vector<std::pair<Rect, std::vector<std::string>>> unlocks;
    const std::size_t end = subtree_end(s, std::size_t(c));
    std::size_t structure = 0;
    std::string id;
    std::vector<std::string> produced, unlocked;
    for (std::size_t j = std::size_t(c) + 1; j < end; ++j) {
        const ui::SolvedFrame& fr = s.frames[j];
        if (fr.type == "TechTreeStructureFrame") {
            structure = j;
            id = fr.name;
            produced = cat.array_links("CUnit", id, "TechTreeProducedUnitArray");
            unlocked = cat.array_links("CUnit", id, "TechTreeUnlockedUnitArray");
            produced.erase(std::remove(produced.begin(), produced.end(), std::string()), produced.end());
            unlocked.erase(std::remove(unlocked.begin(), unlocked.end(), std::string()), unlocked.end());
            continue;
        }
        if (!structure || j >= subtree_end(s, structure)) continue;
        const Rect r = to_rect(pc.rg.px_rect(s, int(j)));
        if (fr.name == "BuildingIconBackgroundImage") {
            s.frames[j].rect.h = s.frames[j].rect.w;
        } else if (fr.name == "BuildingNameBackgroundImage") {
            ui.fill(r, theme::Rgb{8, 30, 62}, 255);
        }
        if (fr.name == "BuildingNameLabel") {
            s.frames[j].text = cat.unit_display_name(id).value_or(id);
            s.props[j].has_text = true;
        } else if (fr.name == "BuildingIconBackgroundImage") {
            icons.push_back({to_rect(pc.rg.px_rect(s, int(j))), id});
        } else if (fr.name == "UnlocksLabel") {
            s.frames[j].text.clear();
            s.props[j].has_text = false;
            unlocks.push_back({r, unlocked});
        } else if (fr.name.size() == 5 && fr.name.compare(0, 4, "Unit") == 0 && std::isdigit(static_cast<unsigned char>(fr.name[4]))) {
            const std::size_t k = std::size_t(fr.name[4] - '0');
            if (k < produced.size()) {
                lines.push_back({r, produced[k]});
            } else {
                for (std::size_t q = j; q < subtree_end(s, j); ++q) s.props[q].hidden = true;
            }
        }
    }
    if (std::vector<std::uint8_t>* out = ui.canvas()) pc.rg.paint(s, *out, ui.view_w(), ui.view_h(), nullptr, frame_skip);
    for (const Slot& sl : icons)
        if (const IconAtlas::Icon* ic = unit_icon(pc.ctx, sl.unit)) ui.picture(sl.r.inset(std::max(1, sl.r.w() / 12)), ic, draw::Fit::Contain);
    for (const Slot& sl : lines)
        if (const IconAtlas::Icon* ic = unit_icon(pc.ctx, sl.unit, cat.unit_display_name(sl.unit).value_or(std::string()), race)) ui.picture(sl.r.inset(1), ic, draw::Fit::Contain);
    const std::string style = std::string("TechTreeUnlocksLabel_") + kSuffix[race];
    for (const auto& u : unlocks) {
        int y = u.first.y0;
        for (const std::string& unit : u.second) {
            label(ui, pc.ctx, Rect{u.first.x0, y, u.first.x1 + pc.P(120.0f), y + pc.P(13.0f)}, cat.unit_display_name(unit).value_or(unit), style.c_str());
            y += pc.P(13.0f);
        }
    }
    ui.publish_region("help/tree", pc.panel, kSuffix[race]);
}

const char* const kHotkeyTabs[5] = {"Protoss", "Terran", "Zerg", "Global", "Unbound"};

// The structures of a race, in the order of the game's tech tree.
std::vector<std::string> race_structures(RetailGlue& rg, int race, std::uint32_t w, std::uint32_t h) {
    static const char* const kCategory[3] = {"CategoryFrame_Prot_Void", "CategoryFrame_Terr_Void", "CategoryFrame_Zerg_Void"};
    std::vector<std::string> out;
    const RetailGlue::Scene* s = rg.scene("TechTreePanel/TechTreeTemplate", w, h, std::vector<std::string>{kCategory[race]});
    if (!s) return out;
    const int c = rg.find(*s, kCategory[race]);
    if (c < 0) return out;
    for (std::size_t j = std::size_t(c) + 1; j < subtree_end(*s, std::size_t(c)); ++j)
        if (s->frames[j].type == "TechTreeStructureFrame" && std::find(out.begin(), out.end(), s->frames[j].name) == out.end()) out.push_back(s->frames[j].name);
    return out;
}

struct GlobalKey {
    std::string id, name, key;
    int category = 0;
};

const char* const kGlobalCategories[][2] = {{"00", "AI"},     {"01", "Camera"},         {"02", "Chat"},        {"04", "ControlGroups"}, {"05", "Hero"},
                                            {"06", "Inventory"}, {"07", "Menu"},        {"08", "Observer"},    {"09", "Replay"},        {"10", "UnitManagement"},
                                            {"11", "UI"},     {"12", "UIEditor"},      {"13", "CommanderAbility"}};

int global_category_of(const std::string& id) {
    static const struct {
        const char* prefix;
        int cat;
    } kPrefix[] = {{"AI", 0}, {"Camera", 1}, {"Chat", 2}, {"ControlGroup", 3}, {"Hero", 4}, {"Inventory", 5}, {"Menu", 6}, {"Observe", 7},
                   {"Replay", 8}, {"UIEditor", 11}, {"CommanderAbility", 12}, {"Select", 9}, {"Unit", 9}, {"Patrol", 9}, {"Stop", 9}, {"Hold", 9}};
    for (const auto& p : kPrefix)
        if (id.rfind(p.prefix, 0) == 0) return p.cat;
    return 10;
}

const std::vector<GlobalKey>& global_keys(ShellCtx& ctx) {
    static std::vector<GlobalKey> keys;
    static std::uint64_t built = 0;
    const data::Catalog& cat = ctx.catalog();
    if (built == cat.data_stamp()) return keys;
    built = cat.data_stamp();
    keys.clear();
    for (const std::string& k : cat.strings().keys_with_prefix("UI/Hotkey/Name/")) {
        const std::size_t slash = k.rfind('/');
        if (slash == std::string::npos || slash + 1 >= k.size()) continue;
        GlobalKey g;
        g.id = k.substr(slash + 1);
        if (const std::string* n = cat.strings().find(k)) g.name = ascii_punct(*n);
        if (const std::string* v = cat.hotkeys().find("UI/Hotkey/" + g.id)) g.key = *v;
        else if (const std::string* v2 = cat.strings().find("UI/Hotkey/" + g.id)) g.key = *v2;
        g.category = global_category_of(g.id);
        if (!g.name.empty()) keys.push_back(std::move(g));
    }
    std::stable_sort(keys.begin(), keys.end(), [](const GlobalKey& a, const GlobalKey& b) { return a.category != b.category ? a.category < b.category : a.name < b.name; });
    return keys;
}

void mini_button(PageCtx& pc, const std::string& id, const Rect& r, const std::string& text, bool enabled, const std::string& hint, bool* clicked) {
    Opts o;
    o.hint = hint;
    o.enabled = enabled;
    o.why_disabled = hint;
    Ui::BareLook bl;
    const bool hit = pc.ui.bare_button(id, r, text, o, &bl);
    if (clicked) *clicked = hit;
    ui::FrameLook lk;
    lk.hover = bl.hover;
    lk.pressed = bl.pressed;
    lk.disabled = !enabled;
    if (pc.ui.canvas())
        pc.rg.paint_template_at("StandardBattlenetTemplates/StandardBattlenetMiniButtonTemplate", to_ui(r), *pc.ui.canvas(), pc.ui.view_w(), pc.ui.view_h(), text, lk);
    pc.ui.focus_outline(r, bl.focused);
}

bool check_box(PageCtx& pc, const std::string& id, const Rect& r, bool on, const std::string& text, const std::string& hint) {
    Opts o;
    o.hint = hint;
    Ui::BareLook bl;
    const Rect hit{r.x0, r.y0, r.x1 + pc.P(160.0f), r.y1};
    const bool pressed = pc.ui.bare_button(id, hit, text, o, &bl);
    pc.ui.fill(r, theme::Rgb{4, 12, 28}, 255);
    pc.ui.edge(r, bl.hover > 0.3f ? theme::Rgb{130, 210, 255} : theme::Rgb{40, 110, 200}, 1.5f);
    if (on) {
        pc.ui.fill(r.inset(pc.P(4.0f)), theme::Rgb{70, 170, 250}, 255);
    }
    label(pc.ui, pc.ctx, Rect{r.x1 + pc.P(8.0f), r.y0 - pc.P(2.0f), r.x1 + pc.P(300.0f), r.y1 + pc.P(2.0f)}, text, "OptionsLabelLeft", 1.0f);
    pc.ui.focus_outline(hit, bl.focused);
    return pressed;
}

// Racial page: the unit and structure grids, and the command card of the chosen unit.
void hotkey_race_page(PageCtx& pc, int race) {
    Ui& ui = pc.ui;
    UiState& st = ui.state();
    const Rect o = pc.panel;
    const auto at = [&](float x, float y, float w, float h) { return Rect{o.x0 + pc.P(x), o.y0 + pc.P(y), o.x0 + pc.P(x + w), o.y0 + pc.P(y + h)}; };
    // Header row: the conflicts check box and the restore button.
    int& allow = st.num["hk/conflicts"];
    std::string conflicts = ui_string(pc.ctx, "AllowToggleConflicts");
    if (conflicts.empty()) conflicts = "Allow Toggle Conflicts";
    if (check_box(pc, "hotkeys/conflicts", at(19.0f, 25.0f, 15.0f, 15.0f), allow != 0, conflicts, "Let a key be used by a toggle and another command.")) allow = allow ? 0 : 1;
    std::string restore = ui_string(pc.ctx, "RestoreRacialDefaults");
    if (restore.empty()) restore = "Restore Race Defaults";
    mini_button(pc, "hotkeys/restore", at(592.0f, 12.0f, 241.0f, 27.0f), restore, false, "The profile keeps the game's keys for this race; nothing has been changed.", nullptr);
    if (!hotkeys_list_old()) {
        const Rect rb = at(592.0f, 12.0f, 241.0f, 27.0f);
        ui.fill(rb, theme::Rgb{40, 44, 48}, 255);
        ui.edge(rb, theme::Rgb{74, 80, 88}, 1.0f);
        ui.text(rb, restore, tt(10.5f), theme::Rgb{118, 124, 130}, Align::Centre);
    }

    const HelpData& hd = help_data(pc.ctx);
    const std::vector<std::string> structures = race_structures(pc.rg, race, ui.view_w(), ui.view_h());
    std::vector<const HelpUnit*> units;
    for (const HelpUnit& u : hd.units[race]) {
        if (std::find(structures.begin(), structures.end(), u.id) != structures.end()) continue;
        if (!hotkeys_list_old()) {
            // Units nobody commands (interceptors, stasis wards, phase shifts) have no hotkeys to set.
            bool has = false;
            for (const auto& card : pc.ctx.catalog().unit_command_cards(u.id)) has = has || !card.slots.empty();
            // Wards and phase shifts are placed by abilities; the player never commands them.
            if (!has || u.name.find("Shift") != std::string::npos || u.name.find("Ward") != std::string::npos || u.id == "Interceptor") continue;
        }
        units.push_back(&u);
    }
    std::string& sel = st.str["hk/unit"];
    bool known = false;
    for (const HelpUnit* u : units) known = known || u->id == sel;
    for (const std::string& s : structures) known = known || s == sel;
    if (!known) sel.clear();

    struct Section {
        const char* key;
        const char* fallback;
        float y;
    };
    const data::Catalog& cat = pc.ctx.catalog();
    const Section sections[2] = {{"Units_Colon", "Units:", 48.0f}, {"Structures_Colon", "Structures:", 379.0f}};
    for (int k = 0; k < 2; ++k) {
        const Rect r = at(13.0f, sections[k].y, 358.0f, 322.0f);
        std::string head = ui_string(pc.ctx, sections[k].key);
        if (head.empty()) head = sections[k].fallback;
        ui.fill(r, theme::Rgb{0, 0, 0}, 255);
        ui.edge(r, theme::Rgb{22, 66, 122}, 1.5f);
        const Rect tabr{r.x0, r.y0 - pc.P(1.0f), r.x0 + pc.P(204.0f), r.y0 + pc.P(21.0f)};
        ui.fill(tabr, theme::Rgb{18, 58, 90}, 255);
        ui.text(Rect{tabr.x0 + pc.P(6.0f), tabr.y0, tabr.x1, tabr.y1}, head, tt(11.5f), theme::Rgb{240, 246, 252}, Align::Left);
        const std::size_t n = k == 0 ? units.size() : structures.size();
        for (std::size_t i = 0; i < n; ++i) {
            const std::string id = k == 0 ? units[i]->id : structures[i];
            const std::string name = k == 0 ? units[i]->name : cat.unit_display_name(id).value_or(id);
            const Rect cell = at(22.0f + float(i % 6) * 58.0f, sections[k].y + 28.0f + float(i / 6) * 58.0f, 52.0f, 52.0f);
            Opts op;
            op.hint = name;
            Ui::BareLook bl;
            if (ui.bare_button("hotkeys/unit:" + id, cell, name, op, &bl)) sel = id;
            slot(ui, cell, unit_icon(pc.ctx, id, name, race), id == sel);
            ui.focus_outline(cell, bl.focused);
        }
    }
    // The right side: a hint, or the command card of the chosen unit.
    const Rect right = at(385.0f, 48.0f, 445.0f, 654.0f);
    if (sel.empty()) {
        std::string hint = ui_string(pc.ctx, "HotkeySelectUnitHint");
        if (hint.empty()) hint = "Click on a unit to view its commands.";
        label(ui, pc.ctx, Rect{right.x0, right.y0 + pc.P(150.0f), right.x1, right.y0 + pc.P(180.0f)}, hint, "OptionsLabelCenter");
        return;
    }
    const std::string uname = cat.unit_display_name(sel).value_or(sel);
    ui.text(Rect{right.x0, right.y0, right.x1, right.y0 + pc.P(30.0f)}, uname, tt(18.0f, theme::Face::HeaderExtended), theme::Rgb{235, 244, 255}, Align::Left);
    const std::vector<data::Catalog::CommandCardLayout> cards = cat.unit_command_cards(sel);
    const data::Catalog::CommandCardLayout* card = nullptr;
    for (const auto& c : cards)
        if (!card || c.slots.size() > card->slots.size()) card = &c;
    std::string& cmd = st.str["hk/cmd"];
    const int bsz = pc.P(64.0f), gap = pc.P(8.0f);
    const int gx = right.x0, gy = right.y0 + pc.P(44.0f);
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 5; ++col) {
            const Rect cell{gx + col * (bsz + gap), gy + row * (bsz + gap), gx + col * (bsz + gap) + bsz, gy + row * (bsz + gap) + bsz};
            ui.fill(cell, theme::Rgb{3, 8, 20}, 255);
            ui.edge(cell, theme::Rgb{16, 40, 80}, 1.0f);
            if (!card) continue;
            for (const auto& cs : card->slots) {
                if (cs.row != row || cs.col != col || cs.face.empty()) continue;
                const std::string face = cs.face;
                Opts op;
                op.hint = cat.button_display_name(face).value_or(face);
                Ui::BareLook bl;
                if (ui.bare_button("hotkeys/cmd:" + face, cell, op.hint, op, &bl)) cmd = face;
                const auto icon = cat.scalar("CButton", face, "Icon");
                const IconAtlas::Icon* ic = nullptr;
                if (icon) {
                    std::string path = *icon;
                    for (char& ch : path)
                        if (ch == '\\') ch = '/';
                    ic = pc.ctx.data_image(path);
                }
                slot(ui, cell, ic && ic->ok() ? ic : nullptr, face == cmd);
                if (const auto key = cat.button_hotkey(face))
                    ui.text(Rect{cell.x0, cell.y1 - pc.P(18.0f), cell.x1 - pc.P(4.0f), cell.y1}, *key, tt(11.0f, theme::Face::HeaderExtended), theme::Rgb{255, 255, 255}, Align::Right);
                ui.focus_outline(cell, bl.focused);
            }
        }
    if (!cmd.empty()) {
        const int y = gy + 3 * (bsz + gap) + pc.P(10.0f);
        ui.text(Rect{gx, y, right.x1, y + pc.P(24.0f)}, cat.button_display_name(cmd).value_or(cmd), tt(16.0f, theme::Face::HeaderExtended), theme::Rgb{235, 244, 255}, Align::Left);
        if (const auto key = cat.button_hotkey(cmd))
            ui.text(Rect{gx, y + pc.P(26.0f), right.x1, y + pc.P(46.0f)}, *key, tt(13.0f, theme::Face::HeaderExtended), theme::Rgb{100, 190, 255}, Align::Left);
        if (const auto tip = cat.button_tooltip(cmd)) {
            int yy = y + pc.P(52.0f);
            for (const std::string& line : wrap(ui, pc.ctx, ascii_punct(*tip), "HelpGameMechanicsPanelText", float(right.x1 - gx)))
                if (yy + pc.P(16.0f) < o.y1) {
                    ui.text(Rect{gx, yy, right.x1, yy + pc.P(16.0f)}, line, tt(11.0f), theme::Rgb{200, 214, 232}, Align::Left);
                    yy += pc.P(16.0f);
                }
        }
    }
}

// Global page: the key tree, one branch per category.
void hotkey_global_page(PageCtx& pc) {
    Ui& ui = pc.ui;
    UiState& st = ui.state();
    const Rect o = pc.panel;
    const auto at = [&](float x, float y, float w, float h) { return Rect{o.x0 + pc.P(x), o.y0 + pc.P(y), o.x0 + pc.P(x + w), o.y0 + pc.P(y + h)}; };
    std::string restore = ui_string(pc.ctx, "RestoreGlobalDefaults");
    if (restore.empty()) restore = "Restore Global Defaults";
    mini_button(pc, "hotkeys/restore", at(592.0f, 12.0f, 241.0f, 27.0f), restore, false, "The profile keeps the game's keys; nothing has been changed.", nullptr);
    ui.fill(at(13.0f, 48.0f, 130.0f, 20.0f), theme::Rgb{16, 54, 92}, 255);
    ui.text(at(18.0f, 48.0f, 120.0f, 20.0f), "Global", tt(11.5f), theme::Rgb{235, 244, 255}, Align::Left);
    ui.fill(at(13.0f, 68.0f, 816.0f, 450.0f), theme::Rgb{0, 3, 10}, 255);
    ui.edge(at(13.0f, 68.0f, 816.0f, 450.0f), theme::Rgb{22, 66, 122}, 1.5f);
    std::string expand = ui_string(pc.ctx, "ExpandAll"), collapse = ui_string(pc.ctx, "CollapseAll");
    if (expand.empty()) expand = "Expand All";
    if (collapse.empty()) collapse = "Collapse All";
    const std::vector<GlobalKey>& keys = global_keys(pc.ctx);
    bool all_on = false, all_off = false;
    mini_button(pc, "hotkeys/expand", at(21.0f, 76.0f, 140.0f, 27.0f), expand, true, "Open every branch.", &all_on);
    mini_button(pc, "hotkeys/collapse", at(176.0f, 76.0f, 140.0f, 27.0f), collapse, true, "Close every branch.", &all_off);
    struct Row {
        int category;
        const GlobalKey* key;
    };
    std::vector<Row> rows;
    const int n_cat = int(sizeof(kGlobalCategories) / sizeof(kGlobalCategories[0]));
    for (int c = 0; c < n_cat; ++c) {
        std::string& open = st.str["hk/open"];
        const std::string tag = std::string("|") + std::to_string(c) + "|";
        if (all_on && open.find(tag) == std::string::npos) open += tag;
        if (all_off) open.clear();
        rows.push_back({c, nullptr});
        if (open.find(tag) != std::string::npos)
            for (const GlobalKey& g : keys)
                if (g.category == c) rows.push_back({c, &g});
    }
    const int pitch = pc.P(21.5f);
    const Rect vp = at(22.0f, 112.0f, 798.0f, 398.0f);
    int sel = -1;
    const Ui::Range rg = ui.list("hotkeys/tree", vp, int(rows.size()), pitch, pitch, 1, sel);
    for (int i = rg.first; i < rg.first + rg.count; ++i) {
        const Row& r = rows[std::size_t(i)];
        const Rect rr = ui.list_item_rect(i);
        if (!r.key) {
            std::string& open = st.str["hk/open"];
            const std::string tag = std::string("|") + std::to_string(r.category) + "|";
            const bool is_open = open.find(tag) != std::string::npos;
            Opts op;
            op.hint = is_open ? "Close this branch." : "Open this branch.";
            Ui::BareLook bl;
            if (ui.bare_button("hotkeys/branch/" + std::string(kGlobalCategories[r.category][1]), rr, "", op, &bl)) {
                if (is_open) open.erase(open.find(tag), tag.size());
                else open += tag;
            }
            const Rect box{rr.x0 + pc.P(4.0f), rr.y0 + pc.P(4.0f), rr.x0 + pc.P(16.0f), rr.y0 + pc.P(16.0f)};
            ui.fill(box, theme::Rgb{12, 34, 66}, 255);
            ui.edge(box, theme::Rgb{40, 96, 170}, 1.0f);
            ui.fill(Rect{box.x0 + pc.P(3.0f), (box.y0 + box.y1) / 2, box.x1 - pc.P(3.0f), (box.y0 + box.y1) / 2 + 1}, theme::Rgb{120, 190, 250}, 255);
            if (!is_open) ui.fill(Rect{(box.x0 + box.x1) / 2, box.y0 + pc.P(3.0f), (box.x0 + box.x1) / 2 + 1, box.y1 - pc.P(3.0f)}, theme::Rgb{120, 190, 250}, 255);
            std::string name;
            if (const std::string* v = pc.ctx.catalog().strings().find(std::string("Hotkey/Category/") + kGlobalCategories[r.category][0] + "/" + kGlobalCategories[r.category][1])) name = ascii_punct(*v);
            if (name.empty()) name = kGlobalCategories[r.category][1];
            ui.text(Rect{rr.x0 + pc.P(26.0f), rr.y0, rr.x1, rr.y1}, name, tt(11.0f, theme::Face::Standard), theme::Rgb{245, 248, 252}, Align::Left);
            ui.focus_outline(rr, bl.focused);
        } else {
            ui.text(Rect{rr.x0 + pc.P(50.0f), rr.y0, rr.x0 + pc.P(520.0f), rr.y1}, r.key->name, tt(11.0f), theme::Rgb{200, 214, 232}, Align::Left);
            ui.text(Rect{rr.x0 + pc.P(520.0f), rr.y0, rr.x1, rr.y1}, r.key->key, tt(11.0f), theme::Rgb{120, 200, 255}, Align::Left);
        }
    }
    ui.list_end();
    ui.scrollbar("hotkeys/tree", Rect{vp.x1, vp.y0, vp.x1 + pc.P(8.0f), vp.y1});
}

void hotkey_unbound_page(PageCtx& pc) {
    Ui& ui = pc.ui;
    const Rect o = pc.panel;
    const auto at = [&](float x, float y, float w, float h) { return Rect{o.x0 + pc.P(x), o.y0 + pc.P(y), o.x0 + pc.P(x + w), o.y0 + pc.P(y + h)}; };
    std::string head = ui_string(pc.ctx, "HotkeyDialogUnbound");
    if (head.empty()) head = "Unbound";
    ui.fill(at(13.0f, 48.0f, 130.0f, 20.0f), theme::Rgb{16, 54, 92}, 255);
    ui.text(at(18.0f, 48.0f, 120.0f, 20.0f), head, tt(11.5f), theme::Rgb{235, 244, 255}, Align::Left);
    ui.fill(at(13.0f, 68.0f, 816.0f, 450.0f), theme::Rgb{0, 3, 10}, 255);
    ui.edge(at(13.0f, 68.0f, 816.0f, 450.0f), theme::Rgb{22, 66, 122}, 1.5f);
    label(ui, pc.ctx, at(13.0f, 270.0f, 816.0f, 24.0f), "No hotkeys are unbound.", "OptionsLabelCenter");
    ui.publish_region("hotkeys/unbound", at(13.0f, 68.0f, 816.0f, 450.0f), head);
}

}  // namespace

const std::vector<std::pair<std::string, std::string>>& help_faq() {
    static const std::vector<std::pair<std::string, std::string>> v = {
        {"Does this client contain the original game?", "No. Everything shown from the game is read from your own installed copy. The game folder can be changed in the options, "
                                                        "on the game data page; the change applies after a restart."},
        {"Why are some buttons grey?", "Most of them need the online service, which this client does not use. Rest the pointer on a grey button to read the reason."},
        {"How do I play a map of another player?", "Open Custom, Melee and press IMPORT, then choose the folder that holds the maps. They are copied into a folder named maps beside "
                                                   "the settings file and stay in the list. The button is not there on Android yet."},
        {"What do the kinds of map mean?", "Official melee: melee maps of the installed game. Ladder: melee maps from a folder whose name begins with Ladder. Custom melee: other "
                                           "melee maps from your folders. Use map settings: map files with their own rules. Arcade: published map archives with their own rules. "
                                           "Campaign: maps of the installed campaigns."},
        {"Can I play maps with their own rules?", "Not yet. Outside the campaigns, a listed map with its own rules is started with the melee rules."},
        {"Where are my replays, saved games and settings?", "The About page shows the path of the settings file. Replays and saved games are in the folders named replays and saves "
                                                            "beside it, unless another folder is set."},
        {"How do I open the menu during a match?", "Press the Game Menu key, F10 by default. Esc cancels the current command. Keys can be changed in the options under Hotkeys."},
        {"The game stutters. What can I send with a report?", "Close the client, add the line frame_monitor=1 to the settings file and play until it stutters. After you quit, the file "
                                                              "frame_monitor.txt beside the settings file lists the slowest frames with the time of every stage."},
    };
    return v;
}

bool screen_help(Ui& ui, ShellCtx& ctx) {
    if (help_old()) {
        chrome(ui, ctx, "HELP", menu_chrome_flags(true));
        return true;
    }
    chrome(ui, ctx, "", menu_chrome_flags());
    RetailGlue* rg = ctx.retail();
    if (!rg) return true;
    const RetailGlue::Scene* base = rg->scene("HelpMenuDialog/HelpMenuDialogGlue", ui.view_w(), ui.view_h());
    if (!base) return true;
    const SceneLease lease(base);
    RetailGlue::Scene& s = lease.scene();
    UiState& st = ui.state();
    int& page = st.num["help/page"];
    page = std::clamp(page, 0, int(kPageCount) - 1);
    if (page == kFaq && faq_old()) page = kWelcome;
    const float f = RetailGlue::tall(ui.view_w(), ui.view_h()) / 864.0f;

    const int dark = rg->find(s, "DarkenBehindDialog"), bg = rg->find(s, "BackgroundFrame"), glabel = rg->find(s, "GeneralLabel"), tlabel = rg->find(s, "TechLabel"),
              panel = rg->find(s, "PanelFrame"), close = rg->find(s, "CloseButton"), general = rg->find(s, "GeneralButtonListBox"), tech = rg->find(s, "TechButtonListBox");
    if (bg < 0 || panel < 0 || close < 0 || general < 0 || tech < 0) return true;
    int panel_border = -1;
    for (std::size_t j = std::size_t(panel) + 1; j < subtree_end(s, std::size_t(panel)); ++j)
        if (s.frames[j].name == "BorderImage" && s.frames[j].parent == "PanelFrame") panel_border = int(j);
    for (int i : {dark, bg, glabel, tlabel, panel, panel_border, close})
        if (i >= 0) show_frame(s, std::size_t(i));
    const auto set_text = [&](int i, const std::string& text) {
        if (i < 0) return;
        s.frames[std::size_t(i)].text = text;
        s.props[std::size_t(i)].has_text = !text.empty();
    };
    const std::string tech_head = ui_string(ctx, "HelpMenuDialogTechVoid");
    set_text(glabel, ui_string(ctx, "HelpMenuDialogGeneral"));
    set_text(tlabel, tech_head.empty() ? std::string("MULTIPLAYER") : tech_head);
    {
        const std::string t = ui_string(ctx, "HelpMenuDialogTitle");
        set_text(rg->find(s, "TitleLabel", "BackgroundFrame"), t.empty() ? std::string("HELP") : t);
        const std::string c = rg->text("@UI/GameMenuClose_Control");
        set_text(rg->find(s, "Label", "CloseButton"), c.empty() ? std::string("CLOSE") : c);
    }

    const Rect panel_r = to_rect(rg->px_rect(s, panel));
    const Rect close_r = to_rect(rg->hit_rect(s, close));
    const Rect gen_r = to_rect(rg->px_rect(s, general)), tech_r = to_rect(rg->px_rect(s, tech));
    const int item_h = int(std::lround(73.0f * s.scale()));
    const int item_w = int(std::lround(355.0f * s.scale()));

    ui.fill(ui.view(), theme::Rgb{0, 0, 0}, 150);
    std::map<std::string, ui::FrameLook> looks;
    const auto look = [&looks](const std::string& owner) {
        const auto it = looks.find(owner);
        return it != looks.end() ? it->second : ui::FrameLook{};
    };
    if (std::vector<std::uint8_t>* out = ui.canvas())
        for (int i : {dark, bg, glabel, tlabel, panel_border})
            if (i >= 0) rg->paint(s, *out, ui.view_w(), ui.view_h(), look, frame_skip, i);
    ui.publish_region("help/window", to_rect(rg->px_rect(s, bg)), "HELP");
    ui.publish_region("help/panel", panel_r);

    int general_h = item_h;
    if (!faq_old() && tlabel >= 0) {
        const int room = to_rect(rg->px_rect(s, tlabel)).y0 - gen_r.y0;
        if (room > 0) general_h = std::min(item_h, room / int(kProtoss));
    }
    for (int p = 0; p < kPageCount; ++p) {
        if (p == kFaq && faq_old()) continue;
        const bool in_general = p < kProtoss;
        const int row_h = in_general ? general_h : item_h;
        const int idx = in_general ? p : p - kProtoss;
        const Rect box = in_general ? gen_r : tech_r;
        const Rect r{box.x0, box.y0 + idx * row_h, box.x0 + item_w, box.y0 + (idx + 1) * row_h};
        std::string text = kPages[p].key[0] ? ui_string(ctx, kPages[p].key) : std::string();
        if (text.empty()) text = kPages[p].fallback;
        if (nav_button(ui, ctx, std::string("help/page/") + kPages[p].id, r, text, p == page, std::string("Show the ") + (p == kFaq ? std::string(kPages[p].fallback) : lower(kPages[p].fallback)) + " page.")) page = p;
    }

    PageCtx pc{ui, ctx, *rg, panel_r, f};
    if (page == kWelcome) welcome_page(pc);
    else if (page == kControls) controls_page(pc);
    else if (page == kMechanics) mechanics_page(pc);
    else if (page == kFaq) faq_page(pc);
    else if (page <= kZerg) units_page(pc, page - kProtoss);
    else tree_page(pc, page - kTreeProtoss);

    Opts co;
    co.hint = "Close the help (Esc).";
    co.trigger = "CloseButton";
    Ui::BareLook cl;
    const bool close_hit = ui.bare_button("help/close", close_r, "CLOSE", co, &cl);
    ui::FrameLook lk;
    lk.hover = cl.hover;
    lk.pressed = cl.pressed;
    looks["CloseButton"] = lk;
    if (std::vector<std::uint8_t>* out = ui.canvas()) rg->paint(s, *out, ui.view_w(), ui.view_h(), look, frame_skip, close);
    ui.focus_outline(close_r, cl.focused);
    if (close_hit) ctx.router.follow("CloseButton");
    return true;
}

bool screen_tutorial(Ui& ui, ShellCtx& ctx) {
    if (tutorial_old()) {
        chrome(ui, ctx, "TUTORIAL", menu_chrome_flags(true));
        return true;
    }
    chrome(ui, ctx, "", kChromeBare | kChromeNoHint);
    UiState& st = ui.state();
    if (!st.num.count("tutorial/level")) st.num["tutorial/level"] = -1;
    int& level = st.num["tutorial/level"];
    RetailGlue* rg = ctx.retail();
    const RetailGlue::Scene* base = rg ? rg->scene("ScreenNewUser/ScreenNewUser", ui.view_w(), ui.view_h()) : nullptr;
    if (!base) {
        ui.publish_region("tutorial/page", ui.view(), "TUTORIAL");
        return true;
    }
    const SceneLease lease(base);
    RetailGlue::Scene& s = lease.scene();
    const float f = RetailGlue::tall(ui.view_w(), ui.view_h()) / 864.0f;
    const int cx = int(ui.view_w()) / 2;
    const auto P = [f](float v) { return int(std::lround(v * f)); };

    // The band across the screen: dark navy with a glowing blue edge line at the top and bottom.
    if (ui.canvas()) {
        const Rect band{0, P(137.0f), int(ui.view_w()), P(726.0f)};
        ui.fill(band, theme::Rgb{4, 12, 26}, 238);
        for (int i = 0; i < 6; ++i) {
            const std::uint8_t a = std::uint8_t(120 - i * 20);
            ui.fill(Rect{band.x0, band.y0 + i, band.x1, band.y0 + i + 1}, theme::Rgb{40, 130, 230}, a);
            ui.fill(Rect{band.x0, band.y1 - i - 1, band.x1, band.y1 - i}, theme::Rgb{40, 130, 230}, a);
        }
        if (!tutorial_chrome_old())
            if (const IconAtlas::Icon* hex = ctx.glue_image("@UI/SC2_UI_NewPlayerXP_Hexagon"); hex && hex->ok()) {
                const int tw = std::max(8, int(hex->w) * P(1.0f) / 2), th = std::max(8, int(hex->h) * P(1.0f) / 2);
                for (int y = band.y0; y < band.y1; y += th)
                    for (int x = band.x0; x < band.x1; x += tw) ui.stretch(Rect{x, y, std::min(x + tw, band.x1), std::min(y + th, band.y1)}, hex, 40);
            }
        ui.fill(Rect{band.x0, band.y0, band.x1, band.y0 + 1}, theme::Rgb{90, 180, 255}, 230);
        ui.fill(Rect{band.x0, band.y1 - 1, band.x1, band.y1}, theme::Rgb{90, 180, 255}, 230);
    }
    const auto style_of = [&](const char* name, const std::string& parent, const char* fallback) -> std::string {
        const int i = rg->find(s, name, parent);
        return i >= 0 && !s.props[std::size_t(i)].style.empty() ? s.props[std::size_t(i)].style : std::string(fallback);
    };
    const std::string title_style = style_of("TitleLabel", std::string(), "BattlenetTitle"), desc_style = style_of("DescriptionLabel", std::string(), "BattlenetSubtitle"),
                      sub_style = style_of("SubtitleLabel", std::string(), "BattlenetSubtitle");
    const auto centred = [&](float y, float h, const std::string& text, const std::string& style) {
        label(ui, ctx, Rect{cx - P(600.0f), P(y), cx + P(600.0f), P(y + h)}, text, style.c_str());
    };
    const auto paragraph = [&](float y, const std::string& text, float width) {
        const std::vector<std::string> lines = wrap(ui, ctx, text, desc_style.c_str(), float(P(width)));
        float yy = y;
        for (const std::string& line : lines) {
            centred(yy, 17.0f, line, desc_style);
            yy += 17.0f;
        }
    };
    static const char* const kLevels[3] = {"Beginner", "Intermediate", "Veteran"};
    static const char* const kCardArt[3] = {"@UI/SC2_UI_NewPlayerXP_Welcome_Beginner", "@UI/SC2_UI_NewPlayerXP_Welcome_Intermediate", "@UI/SC2_UI_NewPlayerXP_Welcome_Veteran"};
    static const char* const kCardIcon[3] = {"@UI/SC2_UI_NewPlayerXP_ExperienceIcon_Beginner", "@UI/SC2_UI_NewPlayerXP_ExperienceIcon_Intermediate",
                                             "@UI/SC2_UI_NewPlayerXP_ExperienceIcon_Veteran"};
    static const char* const kPreview[3] = {"@UI/SC2_UI_NewPlayerXP_Beginner_Tutorial", "@UI/SC2_UI_NewPlayerXP_Intro_Versus", "@UI/SC2_UI_NewPlayerXP_VideoFrame_Veteran"};
    const auto text_of = [&](const std::string& key) { return rg->text("@UI/ScreenNewUser/" + key); };
    const auto button = [&](const std::string& id, const Rect& r, const std::string& text, const char* tpl, bool enabled, const char* hint) {
        Opts o;
        o.hint = hint;
        o.enabled = enabled;
        o.why_disabled = "The tutorial map is not part of the installed game data.";
        if (id == "tutorial/play") o.trigger = "PlayTutorialButton";
        if (id == "tutorial/leave") o.trigger = "BackButton";
        Ui::BareLook bl;
        const bool hit = ui.bare_button(id, r, text, o, &bl);
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        lk.disabled = !enabled;
        if (ui.canvas()) rg->paint_template_at(tpl, to_ui(r), *ui.canvas(), ui.view_w(), ui.view_h(), text, lk);
        ui.focus_outline(r, bl.focused);
        return hit;
    };

    bool back = false;
    if (level < 0 || level > 2) {
        std::string head = text_of("Welcome");
        const std::size_t to = head.find(" to ");
        if (to != std::string::npos) head = head.substr(0, to);
        centred(168.0f, 32.0f, upper(head), title_style);
        paragraph(tutorial_cards_old() ? 224.0f : 226.0f, text_of("WelcomeDesc"), tutorial_cards_old() ? 620.0f : 720.0f);
        const bool cards_old = tutorial_cards_old();
        centred(cards_old ? 311.0f : 298.5f, 20.0f, upper(text_of("ChooseExperience")), sub_style);
        for (int k = 0; k < 3; ++k) {
            const Rect r = cards_old ? Rect{cx + P(-540.0f + 368.5f * float(k)), P(365.0f), cx + P(-540.0f + 368.5f * float(k) + 343.5f), P(612.0f)}
                                     : Rect{(int(ui.view_w()) - P(1538.0f)) / 2 + P(227.52f + 368.64f * float(k)), P(364.0f), (int(ui.view_w()) - P(1538.0f)) / 2 + P(227.52f + 368.64f * float(k)) + P(345.6f), P(613.0f)};
            Opts o;
            o.hint = std::string("Show the ") + lower(kLevels[k]) + " path.";
            Ui::BareLook bl;
            if (ui.bare_button(std::string("tutorial/card/") + kLevels[k], r, text_of(kLevels[k]), o, &bl)) level = k;
            if (ui.canvas()) {
                if (const IconAtlas::Icon* art = ctx.glue_image(kCardArt[k])) ui.stretch(r, art, 255);
                else ui.fill(r, theme::Rgb{10, 24, 48}, 255);
                ui.fill(Rect{r.x0, r.y0 + r.h() * 2 / 3, r.x1, r.y1}, theme::Rgb{0, 8, 24}, 90);
                if (const IconAtlas::Icon* ic = ctx.glue_image(kCardIcon[k])) {
                    const int sz = P(98.0f);
                    if (cards_old) {
                        ui.picture(Rect{(r.x0 + r.x1) / 2 - sz / 2, r.y0 + P(48.0f), (r.x0 + r.x1) / 2 + sz / 2, r.y0 + P(48.0f) + sz}, ic, draw::Fit::Contain);
                    } else {
                        const int ih = ic->w > 0 ? int(std::lround(double(sz) * double(ic->h) / double(ic->w))) : sz;
                        const int mid = (r.y0 + r.y1) / 2 - P(8.0f);
                        ui.stretch(Rect{(r.x0 + r.x1) / 2 - sz / 2, mid - ih / 2, (r.x0 + r.x1) / 2 + sz / 2, mid - ih / 2 + ih}, ic, 255);
                    }
                }
                ui.edge(r, bl.hover > 0.3f ? theme::Rgb{150, 220, 255} : theme::Rgb{60, 140, 210}, bl.hover > 0.3f ? 3.0f : 2.0f);
                const std::string st_name = style_of("Label", band_label(k), "BattlenetSubtitle");
                label(ui, ctx, Rect{r.x0, r.y0 + P(cards_old ? 206.0f : 203.0f), r.x1, r.y0 + P(cards_old ? 232.0f : 229.0f)}, upper(text_of(kLevels[k])), st_name.c_str(), 1.0f);
            }
            ui.focus_outline(r, bl.focused);
        }
        if (tutorial_chrome_old() && button("tutorial/leave", Rect{cx - P(103.0f), P(650.0f), cx + P(103.0f), P(705.0f)}, upper(text_of("Back")), "StandardBattlenetTemplates/BattlenetStandardButtonTemplate", true,
                   "Back to the home screen (Esc).")) {
            ctx.router.follow("BackButton");
        }
    } else {
        centred(168.0f, 32.0f, upper(text_of(kLevels[level])), title_style);
        const Rect pv{cx - P(288.0f), P(230.0f), cx + P(288.0f), P(551.0f)};
        if (ui.canvas()) {
            if (const IconAtlas::Icon* art = ctx.glue_image(kPreview[level])) ui.stretch(pv, art, 255);
            else ui.fill(pv, theme::Rgb{10, 24, 48}, 255);
            ui.edge(pv, theme::Rgb{40, 110, 170}, 1.0f);
        }
        ui.publish_region("tutorial/preview", pv, kLevels[level]);
        paragraph(584.0f, text_of(std::string(kLevels[level]) + "Desc"), 580.0f);
        const bool can_play = ctx.install_has(kTutorialMap);
        const Rect play{cx - P(222.0f), P(645.0f), cx - P(15.0f), P(700.0f)}, back_r{cx + P(15.0f), P(645.0f), cx + P(222.0f), P(700.0f)};
        const bool play_hit = button("tutorial/play", play, upper(text_of("PlayTutorial")), "StandardBattlenetTemplates/BattlenetAlternateButtonTemplate", can_play, "Play the first training mission.");
        back = button("tutorial/back", back_r, upper(text_of("Back")), "StandardBattlenetTemplates/BattlenetStandardButtonTemplate", true, "Back to the experience levels (Esc).");
        if (play_hit && can_play) ctx.start_install_map(kTutorialMap, "PlayTutorialButton");
    }
    if (ui.escape_pending()) {
        ui.use_escape();
        if (level >= 0 && level <= 2) back = true;
        else ctx.router.cancel();
    }
    if (back && level >= 0 && level <= 2) level = -1;
    return true;
}

bool screen_hotkeys(Ui& ui, ShellCtx& ctx) {
    chrome(ui, ctx, "", kChromeBare);
    RetailGlue* rg = ctx.retail();
    const RetailGlue::Scene* base = rg ? rg->scene("HotkeyDialog/HotkeyDialogGlue", ui.view_w(), ui.view_h()) : nullptr;
    if (!base) {
        ui.publish_region("hotkeys/window", ui.view(), "HOTKEYS");
        return true;
    }
    const SceneLease lease(base);
    RetailGlue::Scene& s = lease.scene();
    UiState& st = ui.state();
    int& tab = st.num["hk/tab"];
    tab = std::clamp(tab, 0, 4);
    std::string& initial = st.str["hk/initial"];
    if (initial.empty()) {
        initial = settings_cancel_old() ? ctx.settings.get(ShellSettings::kHotkeyProfileKey) : ctx.settings.stored(ShellSettings::kHotkeyProfileKey);
        if (initial.empty()) initial = "-";
    }
    const float f = RetailGlue::tall(ui.view_w(), ui.view_h()) / 864.0f;

    const int bg = rg->find(s, "BackgroundFrame"), profile = rg->find(s, "ProfileFrame"), list = rg->find(s, "ButtonListBox"), panel = rg->find(s, "PanelFrame"),
              ok = rg->find(s, "OkButton"), cancel = rg->find(s, "CancelButton");
    if (bg < 0 || profile < 0 || list < 0 || panel < 0 || ok < 0 || cancel < 0) return true;
    int panel_border = -1;
    for (std::size_t j = std::size_t(panel) + 1; j < subtree_end(s, std::size_t(panel)); ++j)
        if (s.frames[j].name == "BorderImage" && s.frames[j].parent == "PanelFrame") panel_border = int(j);
    for (int i : {bg, profile, panel, panel_border, ok, cancel})
        if (i >= 0) show_frame(s, std::size_t(i));
    for (const char* nm : {"DeleteButton", "ResetButton", "CreateButton"}) {
        const int b = rg->find(s, nm, "ProfileFrame");
        if (b < 0) continue;
        for (std::size_t j = std::size_t(b); j < subtree_end(s, std::size_t(b)); ++j) {
            s.frames[j].rect.w = 47.0f;
            s.frames[j].rect.h = 47.0f;
            s.frames[j].rect.y += 17.0f;
        }
    }
    const auto set_text = [&](int i, const std::string& text) {
        if (i < 0) return;
        s.frames[std::size_t(i)].text = text;
        s.props[std::size_t(i)].has_text = !text.empty();
    };
    {
        const std::string t = ui_string(ctx, "Hotkeys");
        set_text(rg->find(s, "TitleLabel", "BackgroundFrame"), t.empty() ? std::string("HOTKEYS") : t);
        const std::string p = ui_string(ctx, "HotkeyProfile_Colon");
        set_text(rg->find(s, "SelectProfileLabel", "ProfileFrame"), p.empty() ? std::string("Selected Profile:") : p);
        const std::string a = rg->text("@UI/OptionsDialogOk_Control"), c = rg->text("@UI/OptionsDialogCancel_Control");
        set_text(rg->find(s, "Label", "OkButton"), a.empty() ? std::string("ACCEPT") : a);
        set_text(rg->find(s, "Label", "CancelButton"), c.empty() ? std::string("CANCEL") : c);
    }
    const Rect panel_r = to_rect(rg->px_rect(s, panel));
    const Rect list_r = to_rect(rg->px_rect(s, list));
    const int item_h = int(std::lround(73.0f * s.scale())), item_w = int(std::lround(330.0f * s.scale()));
    const int pull = rg->find(s, "ProfilePulldown", "ProfileFrame");
    const Rect pull_r = pull >= 0 ? to_rect(rg->px_rect(s, pull)) : Rect{};

    std::map<std::string, ui::FrameLook> looks;
    const auto look = [&looks](const std::string& owner) {
        const auto it = looks.find(owner);
        return it != looks.end() ? it->second : ui::FrameLook{};
    };
    // Buttons first: the accept and cancel decide whether the window closes.
    bool leave = false, revert = false;
    const struct {
        int index;
        const char* id;
        bool accept;
    } bottom[2] = {{ok, "hotkeys/accept", true}, {cancel, "hotkeys/cancel", false}};
    for (const auto& b : bottom) {
        Opts o;
        o.trigger = "CancelButton";
        o.hint = b.accept ? "Keep the chosen profile and close (Enter)." : "Put back the profile from when the window opened and close (Esc).";
        Ui::BareLook bl;
        const Rect r = to_rect(rg->hit_rect(s, b.index));
        if (ui.bare_button(b.id, r, b.accept ? "ACCEPT" : "CANCEL", o, &bl)) {
            leave = true;
            revert = !b.accept;
        }
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        looks[s.frames[std::size_t(b.index)].name] = lk;
        ui.focus_outline(r, bl.focused);
    }
    if (!leave && ui.escape_pending()) {
        ui.use_escape();
        leave = revert = true;
    }
    ui.fill(ui.view(), theme::Rgb{0, 0, 0}, 255);
    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        const auto skip = [](const ui::SolvedFrame& fr) { return frame_skip(fr) || fr.type == "Pulldown"; };
        for (int i : {bg, profile, panel_border}) rg->paint(s, *out, ui.view_w(), ui.view_h(), look, skip, i);
    }
    ui.publish_region("hotkeys/window", to_rect(rg->px_rect(s, bg)), "HOTKEYS");
    ui.publish_region("hotkeys/panel", panel_r);

    // Profile choice: the client's own hotkey profiles.
    {
        const std::vector<ShellSettings::Profile>& profiles = ShellSettings::hotkey_profiles();
        std::vector<std::string> names;
        for (const auto& p : profiles) names.push_back(p.name);
        int cur = ctx.settings.hotkey_profile();
        const std::string prev_tpl = ui.pulldown_template();
        ui.set_pulldown_template("StandardTemplates/StandardPulldownTemplate");
        Opts po;
        po.hint = "The key layout the client uses in a match.";
        if (ui.dropdown("hotkeys/profile", pull_r.empty() ? Rect{panel_r.x0 - int(std::lround(220.0f * f)), panel_r.y0 + int(std::lround(35.0f * f)), panel_r.x0 - int(std::lround(15.0f * f)), panel_r.y0 + int(std::lround(65.0f * f))} : pull_r,
                        names, cur, po) &&
            cur >= 0 && std::size_t(cur) < profiles.size())
            {
            if (!ctx.settings.set(ShellSettings::kHotkeyProfileKey, profiles[std::size_t(cur)].id)) ctx.fx.toast(setting_trouble("Hotkey profile could not be saved"), true);
            ctx.apply_settings();
        }
        ui.set_pulldown_template(prev_tpl);
    }
    // The tabs.
    for (int p = 0; p < 5; ++p) {
        const Rect r{list_r.x0, list_r.y0 + p * item_h, list_r.x0 + item_w, list_r.y0 + (p + 1) * item_h};
        std::string text = kHotkeyTabs[p];
        Opts o;
        o.hint = std::string("The ") + lower(kHotkeyTabs[p]) + " hotkeys.";
        Ui::BareLook bl;
        const Rect hit{r.x0, r.y0 + r.h() / 8, r.x1, r.y1 - r.h() / 8};
        if (ui.bare_button(std::string("hotkeys/tab/") + kHotkeyTabs[p], hit, text, o, &bl)) tab = p;
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        lk.toggled = p == tab ? 1.0f : 0.0f;
        if (ui.canvas()) rg->paint_template_at("StandardBattlenetTemplates/BattlenetVerticalTabButtonTemplate", to_ui(r), *ui.canvas(), ui.view_w(), ui.view_h(), p == 4 ? std::string() : text, lk);
        if (p == tab) tab_glow(ui, hit);
        if (p == 4) {
            std::string unbound = ui_string(ctx, "HotkeyDialogUnbound");
            if (unbound.empty()) unbound = "Unbound";
            ui.text(r, unbound, tt(12.0f, theme::Face::HeaderExtended), theme::Rgb{255, 20, 20}, Align::Centre);
        }
        ui.focus_outline(hit, bl.focused);
    }
    PageCtx pc{ui, ctx, *rg, panel_r, f};
    if (tab <= 2) hotkey_race_page(pc, tab);
    else if (tab == 3) hotkey_global_page(pc);
    else hotkey_unbound_page(pc);
    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        for (int i : {ok, cancel}) rg->paint(s, *out, ui.view_w(), ui.view_h(), look, frame_skip, i);
    }
    if (leave) {
        if (revert && (initial != "-" || !settings_cancel_old())) {
            if (!ctx.settings.set(ShellSettings::kHotkeyProfileKey, initial == "-" ? std::string() : initial)) ctx.fx.toast("Hotkey profile could not be put back", true);
            ctx.apply_settings();
        }
        initial.clear();
        ctx.router.follow("CancelButton");
    }
    return true;
}

}  // namespace omc::app::shell
