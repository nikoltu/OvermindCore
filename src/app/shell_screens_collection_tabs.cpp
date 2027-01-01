#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>

#include "omc/app/setting_trouble.hpp"
#include "omc/app/portrait_catalog.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/shell_screens.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;

bool collection_pages_old() { return std::getenv("OMC_COLLECTION_PAGES_OLD") != nullptr || std::getenv("OMC_COLLECTION_UI_OLD") != nullptr; }

namespace {

layout::R rp(float x, float y, float w, float h) {
    constexpr float k = 2136.0f / 1538.0f;
    return layout::R{x * k, (y - 31.0f) * k, w * k, h * k};
}

ui::Rect to_ui(const Rect& r) { return ui::Rect{float(r.x0), float(r.y0), float(r.w()), float(r.h())}; }

const theme::Rgb kEdge{22, 58, 108};
const theme::Rgb kPale{140, 200, 255};
const theme::Rgb kMuted{92, 118, 150};
const theme::Rgb kNavy{7, 16, 36};
const theme::Type kBig{26, 0.04f, theme::Face::HeaderExtended};

bool tile_band_old() {
    static const bool old = std::getenv("OMC_COLLECTION_TILE_OLD") != nullptr;
    return old;
}

std::string upper(std::string s) {
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const IconAtlas::Icon* tex(ShellCtx& ctx, const std::string& file) {
    if (file.empty()) return nullptr;
    const IconAtlas::Icon* ic = ctx.data_image("Assets/Textures/" + file);
    return ic && ic->ok() ? ic : nullptr;
}

const IconAtlas::Icon* glue(ShellCtx& ctx, const char* ref) {
    const IconAtlas::Icon* ic = ctx.glue_image(ref);
    return ic && ic->ok() ? ic : nullptr;
}

void template_at(Ui& ui, ShellCtx& ctx, const char* tpl, const Rect& r, const std::vector<std::pair<std::string, std::string>>& texts, const ui::FrameLook& look) {
    RetailGlue* rg = ctx.retail();
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!rg || !out) return;
    rg->paint_template_at(tpl, to_ui(r), *out, ui.view_w(), ui.view_h(), texts, look);
}

bool tab_button(Ui& ui, ShellCtx& ctx, const std::string& id, const char* tpl, const Rect& r, const std::string& label, bool selected, const std::string& hint) {
    Opts o;
    o.hint = hint;
    Ui::BareLook bl;
    const bool hit = ui.bare_button(id, r, label, o, &bl);
    ui::FrameLook lk;
    lk.hover = bl.hover;
    lk.pressed = bl.pressed;
    lk.toggled = selected ? 1.0f : 0.0f;
    template_at(ui, ctx, tpl, r, {{"Label", label}, {"TitleLabel", label}, {"LabelShadow", label}}, lk);
    if (selected) {
        ui.fill(Rect{r.x0 + ui.px(rp(0, 0, 8, 0).w), r.y0 + 2, r.x1 - ui.px(rp(0, 0, 4, 0).w), r.y1 - 2}, theme::Rgb{130, 195, 240}, 235);
        ui.text(r, label, v2::kLabel, theme::Rgb{8, 24, 52}, Align::Centre);
    }
    ui.focus_outline(r, bl.focused);
    return hit;
}

// Filled circle and ring drawn as rows of the UI's own fills, for the small round icons.
void disc(Ui& ui, const Rect& r, theme::Rgb c, std::uint8_t a = 255) {
    const int d = std::min(r.w(), r.h());
    const float rad = float(d) / 2.0f, cx = float(r.x0) + float(r.w()) / 2.0f, cy = float(r.y0) + float(r.h()) / 2.0f;
    for (int y = 0; y < d; ++y) {
        const int yy = r.y0 + (r.h() - d) / 2 + y;
        const float dy = float(yy) + 0.5f - cy, h2 = rad * rad - dy * dy;
        if (h2 <= 0.0f) continue;
        const int hw = int(std::sqrt(h2));
        ui.fill(Rect{int(cx) - hw, yy, int(cx) + hw, yy + 1}, c, a);
    }
}

void ring(Ui& ui, const Rect& r, theme::Rgb c, int thick) {
    const int d = std::min(r.w(), r.h());
    const float rad = float(d) / 2.0f, inner = rad - float(thick), cx = float(r.x0) + float(r.w()) / 2.0f, cy = float(r.y0) + float(r.h()) / 2.0f;
    for (int y = 0; y < d; ++y) {
        const int yy = r.y0 + (r.h() - d) / 2 + y;
        const float dy = float(yy) + 0.5f - cy, h2 = rad * rad - dy * dy, i2 = inner * inner - dy * dy;
        if (h2 <= 0.0f) continue;
        const int hw = int(std::sqrt(h2));
        if (i2 <= 0.0f) {
            ui.fill(Rect{int(cx) - hw, yy, int(cx) + hw, yy + 1}, c, 255);
            continue;
        }
        const int iw = int(std::sqrt(i2));
        ui.fill(Rect{int(cx) - hw, yy, int(cx) - iw, yy + 1}, c, 255);
        ui.fill(Rect{int(cx) + iw, yy, int(cx) + hw, yy + 1}, c, 255);
    }
}

void row_box(Ui& ui, const Rect& r, bool dim) {
    ui.fill(r, dim ? theme::Rgb{5, 12, 28} : kNavy, 235);
    ui.edge(r, theme::Rgb{20, 50, 96}, 1.0f);
}

void retail_label(Ui& ui, ShellCtx& ctx, const Rect& r, const std::string& text, const char* style) {
    RetailGlue* rg = ctx.retail();
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!rg || !out) return;
    rg->draw_label(*out, ui.view_w(), ui.view_h(), r.x0, r.y0, r.x1, r.y1, text, style, RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH, ui::FrameLook{}, 1.0f);
}

void wrapped(Ui& ui, const std::string& text, const Rect& r, theme::Type role, theme::Rgb c, int max_lines, Align a, int line_h) {
    std::vector<std::string> lines;
    std::string cur;
    const int w = r.w();
    std::size_t i = 0;
    while (i < text.size()) {
        std::size_t j = text.find(' ', i);
        if (j == std::string::npos) j = text.size();
        const std::string word = text.substr(i, j - i);
        const std::string trial = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && ui.text_width(trial, role) > w) {
            lines.push_back(cur);
            cur = word;
        } else cur = trial;
        i = j + 1;
    }
    if (!cur.empty()) lines.push_back(cur);
    for (int n = 0; n < int(lines.size()) && n < max_lines; ++n) ui.text(Rect{r.x0, r.y0 + n * line_h, r.x1, r.y0 + (n + 1) * line_h}, lines[std::size_t(n)], role, c, a);
}

void gradient_tile(Ui& ui, const Rect& r, bool selected, bool hover, bool dim) {
    ui.fill(r, theme::Rgb{5, 13, 30}, 255);
    const int h = r.h();
    for (int i = 0; i < 6; ++i) {
        const Rect band{r.x0, r.y1 - h * (i + 1) / 6, r.x1, r.y1 - h * i / 6};
        ui.fill(band, theme::Rgb{std::uint8_t(10 + (dim ? 3 : 8) * (6 - i) / 2), std::uint8_t(26 + (dim ? 6 : 16) * (6 - i) / 2), std::uint8_t(54 + (dim ? 10 : 30) * (6 - i) / 2)}, 90);
    }
    ui.edge(r, selected ? theme::Rgb{120, 205, 255} : hover ? theme::Rgb{70, 140, 220} : kEdge, selected ? 2.0f : 1.0f);
}

void padlock(Ui& ui, ShellCtx& ctx, const Rect& r) {
    const int s = ui.px(rp(0, 0, 18, 0).w);
    ui.picture(Rect{r.x1 - s - ui.px(rp(0, 0, 6, 0).w), r.y0 + ui.px(rp(0, 0, 0, 6).h), r.x1 - ui.px(rp(0, 0, 6, 0).w), r.y0 + ui.px(rp(0, 0, 0, 6).h) + s},
               glue(ctx, "@UI/SC2_UI_Collection_Icon_Locked"), draw::Fit::Contain);
}

void equipped_corner(Ui& ui, ShellCtx& ctx, const Rect& r) {
    const int s = ui.px(rp(0, 0, 44, 0).w);
    const IconAtlas::Icon* ic = tex(ctx, "sc2_ui_collection_equipped_checkmark.dds");
    if (ic) ui.picture(Rect{r.x1 - s, r.y0, r.x1, r.y0 + s}, ic, draw::Fit::Contain);
}

void checkbox(Ui& ui, const std::string& id, const Rect& r, const std::string& label, bool& on) {
    Opts o;
    o.hint = "Hide the items you already have.";
    Ui::BareLook bl;
    if (ui.bare_button(id, r, label, o, &bl)) on = !on;
    const int s = ui.px(rp(0, 0, 18, 0).w);
    const Rect box{r.x0, r.y0 + (r.h() - s) / 2, r.x0 + s, r.y0 + (r.h() - s) / 2 + s};
    ui.fill(box, theme::Rgb{4, 14, 34}, 255);
    ui.edge(box, bl.hover > 0.5f ? theme::Rgb{120, 205, 255} : theme::Rgb{40, 100, 170}, 1.5f);
    if (on) ui.fill(box.inset(ui.px(rp(0, 0, 4, 0).w)), theme::Rgb{120, 205, 255}, 255);
    ui.text(Rect{box.x1 + ui.px(rp(0, 0, 10, 0).w), r.y0, r.x1, r.y1}, label, v2::kSmall, v2::kTextHi);
}

// Card shown beside the hovered tile: name, kind, then a longer text.
void tooltip_card(Ui& ui, const Rect& tile, const std::string& title, const std::string& kind, const std::string& body) {
    const int w = ui.px(rp(0, 0, 250, 0).w);
    const int pad = ui.px(rp(0, 0, 9, 0).w);
    const int line = ui.px(rp(0, 0, 0, 15).h);
    std::vector<std::string> lines;
    {
        std::string cur;
        std::size_t i = 0;
        while (i < body.size()) {
            std::size_t j = body.find(' ', i);
            if (j == std::string::npos) j = body.size();
            const std::string word = body.substr(i, j - i);
            const std::string trial = cur.empty() ? word : cur + " " + word;
            if (!cur.empty() && ui.text_width(trial, v2::kSmall) > w - 2 * pad) {
                lines.push_back(cur);
                cur = word;
            } else cur = trial;
            i = j + 1;
        }
        if (!cur.empty()) lines.push_back(cur);
    }
    const int head = ui.px(rp(0, 0, 0, 46).h);
    const int h = head + (lines.empty() ? 0 : pad + int(lines.size()) * line + pad);
    int x0 = tile.x1 + ui.px(rp(0, 0, 4, 0).w);
    if (x0 + w > int(ui.view_w()) - 4) x0 = tile.x0 - w - ui.px(rp(0, 0, 4, 0).w);
    int y0 = std::max(2, tile.y0 - ui.px(rp(0, 0, 0, 10).h));
    if (y0 + h > int(ui.view_h()) - 4) y0 = int(ui.view_h()) - 4 - h;
    const Rect r{x0, y0, x0 + w, y0 + h};
    ui.fill(r, theme::Rgb{6, 14, 30}, 245);
    ui.edge(r, theme::Rgb{30, 80, 140}, 1.0f);
    ui.text(Rect{r.x0 + pad, r.y0 + ui.px(rp(0, 0, 0, 4).h), r.x1 - pad, r.y0 + ui.px(rp(0, 0, 0, 26).h)}, upper(title), v2::kH3, v2::kTextHi);
    ui.text(Rect{r.x0 + pad, r.y0 + ui.px(rp(0, 0, 0, 25).h), r.x1 - pad, r.y0 + head}, kind, v2::kSmall, v2::kTextBody);
    if (!lines.empty()) {
        ui.fill(Rect{r.x0, r.y0 + head, r.x1, r.y0 + head + 1}, theme::Rgb{30, 80, 140}, 255);
        for (std::size_t n = 0; n < lines.size(); ++n)
            ui.text(Rect{r.x0 + pad, r.y0 + head + pad + int(n) * line, r.x1 - pad, r.y0 + head + pad + int(n + 1) * line}, lines[n], v2::kSmall, kPale);
    }
}

void page_title(Ui& ui, ShellCtx& ctx, const std::string& title, const std::string& sub) {
    retail_label(ui, ctx, ui.at(rp(82, 146, 900, 32)), upper(title), "BattlenetTitle");
    retail_label(ui, ctx, ui.at(rp(82, 178, 1000, 18)), sub, "BattlenetSubtitle");
}

// Equipped state stored in the client settings: key -> item id; empty means the default.
std::string equipped_id(ShellCtx& ctx, const std::string& key, const std::string& fallback) {
    const std::string v = ctx.settings.get(key);
    return v.empty() ? fallback : v;
}

void equip(ShellCtx& ctx, const std::string& key, const std::string& id) {
    if (!ctx.settings.set(key, id)) ctx.fx.toast(setting_trouble(), true);
}

const char* const kRaces[3] = {"TERRAN", "ZERG", "PROTOSS"};
const char kRaceLetter[3] = {'T', 'Z', 'P'};

bool race_tabs(Ui& ui, ShellCtx& ctx, int& race) {
    static const char* const kTpl[3] = {"StandardSmallButtonTemplates/StandardSmallTabButtonLeftTemplate", "StandardSmallButtonTemplates/StandardSmallTabButtonMiddleTemplate",
                                        "StandardSmallButtonTemplates/StandardSmallTabButtonRightTemplate"};
    static const float kX[3] = {95, 215, 340};
    static const float kW[3] = {125, 141, 114};
    bool changed = false;
    for (int i = 0; i < 3; ++i)
        if (tab_button(ui, ctx, std::string("collection/race/") + kRaces[i], kTpl[i], ui.at(rp(kX[i], 237, kW[i], 27)), kRaces[i], race == i, "Show this race.") && race != i) {
            race = i;
            changed = true;
        }
    return changed;
}

struct CollectionPages {
    struct Category {
        const char* label;
        int kind;
    };
    struct Tile {
        std::string id, name, kind;
        const IconAtlas::Icon* art = nullptr;
        bool owned = true;
    };

    Ui& ui;
    ShellCtx& ctx;
    UiState& st;
    int& tab;
    CollectionCatalog& cc;

    void info_row(float x, const std::string& text) const {
        template_at(ui, ctx, "CollectionTemplates/EquippedWarningContainerTemplate", ui.at(rp(x, 764, 440, 56)), {{"Title", text}, {"Label", text}}, ui::FrameLook{});
        const Rect ic = ui.at(rp(x, 771, 40, 40));
        ring(ui, ic, theme::Rgb{70, 170, 255}, std::max(2, ic.w() / 14));
        ui.text(ic, "i", v2::kH3, v2::kTextHi, Align::Centre);
        ui.publish_region("collection/equipped", ui.at(rp(x, 764, 440, 56)), text);
    }

    int sort_pulldown(float x) const {
        int& v = st.num["collection/sort"];
        ui.dropdown("collection/sort", ui.at(rp(x, 237, 136, 27)), {"Newest", "Name"}, v);
        return v;
    }

    void featured_page() const {
        const Rect card = ui.at(rp(95, 237, 402, 500));
        gradient_tile(ui, card, false, false, false);
        const std::vector<PageItem>& cmds = cc.pages(PageKind::Commanders);
        if (!cmds.empty()) {
            const PageItem& c = cmds.back();
            ui.picture(Rect{card.x0 + 2, card.y0 + 2, card.x1 - 2, card.y1 - 2}, tex(ctx, "sc2_ui_collection_featured_bundle_commander_" + lower(c.id == "Horner" ? "hanandhorner" : c.id) + ".dds"), draw::Fit::Cover);
            ui.text(ui.at(rp(112, 682, 380, 30)), upper(c.name) + " COMMANDER", theme::Type{20, 0.04f, theme::Face::HeaderExtended}, v2::kTextHi);
        }
        padlock(ui, ctx, card);
        ui.fill(ui.at(rp(510, 222, 697, 52)), theme::Rgb{12, 30, 62}, 255);
        ui.text(ui.at(rp(524, 238, 300, 24)), "Page 1 / 1", v2::kLabel, v2::kTextHi);
        static const struct {
            const char* art;
            const char* name;
            float x, y, w, h;
        } kCards[] = {{"large_whitera", "WHITE-RA ANNOUNCER", 522, 288, 328, 220},          {"medium_tyradorskins", "TERRAN TYRADOR UNITS BUNDLE", 861, 288, 157, 220},
                      {"medium_cerberusskins", "ZERG CERBERUS UNITS BUNDLE", 1030, 288, 157, 220}, {"medium_ihanriiskins", "PROTOSS IHAN-RII UNITS BUNDLE", 522, 518, 157, 220},
                      {"medium_novacovertops", "NOVA COVERT OPS CAMPAIGN", 692, 518, 157, 220},     {"medium_completecollectionstandard", "CAMPAIGN COLLECTION", 861, 518, 157, 220},
                      {"medium_completecollectiondeluxe", "CAMPAIGN COLLECTION DIGITAL DELUXE", 1030, 518, 157, 220}};
        for (const auto& c : kCards) {
            const Rect r = ui.at(rp(c.x, c.y, c.w, c.h));
            Opts o;
            o.hint = std::string(c.name) + (collection_free_only() ? std::string(". ") + collection_unavailable_text() : std::string(". Sold in the store, which needs a connection."));
            Ui::BareLook bl;
            ui.bare_button(std::string("collection/featured:") + c.art, r, c.name, o, &bl);
            gradient_tile(ui, r, false, bl.hover > 0.5f, false);
            ui.picture(Rect{r.x0 + 1, r.y0 + 1, r.x1 - 1, r.y1 - 1}, tex(ctx, std::string("sc2_ui_collection_featured_tileitem_") + c.art + ".dds"), draw::Fit::Cover);
            const Rect nm{r.x0 + 1, r.y1 - ui.px(rp(0, 0, 0, 44).h), r.x1 - 1, r.y1 - 1};
            ui.fill(nm, theme::Rgb{4, 10, 24}, 190);
            wrapped(ui, c.name, Rect{nm.x0 + ui.px(rp(0, 0, 8, 0).w), nm.y0 + ui.px(rp(0, 0, 0, 6).h), nm.x1 - ui.px(rp(0, 0, 8, 0).w), nm.y1}, v2::kSmall, v2::kTextHi, 2, Align::Left, ui.px(rp(0, 0, 0, 14).h));
            padlock(ui, ctx, r);
        }
        ui.text(ui.at(rp(524, 262, 660, 20)), collection_free_only() ? collection_unavailable_text() : "Sold in the store, which needs a connection.", v2::kSmall, kPale);
        padlock(ui, ctx, ui.at(rp(95, 237, 402, 500)));
    }

    void race_pages() const {
        int& race = st.num["collection/race" + std::to_string(tab)];
        if (race_tabs(ui, ctx, race)) {
            st.scroll_px["collection/list"] = 0;
            st.str["collection/sel" + std::to_string(tab)].clear();
        }
        sort_pulldown(479);
        if (tab != 1) {
            int& h = st.num["collection/hide" + std::to_string(tab)];
            bool on = h != 0;
            checkbox(ui, "collection/hide", ui.at(rp(635, 238, 130, 24)), "Hide Owned", on);
            h = on ? 1 : 0;
        }
        const char letter = kRaceLetter[race];
        const int sort = st.num["collection/sort"];
        std::string& sel = st.str["collection/sel" + std::to_string(tab)];
        if (tab == 1) skins_page(race, letter, sort, sel);
        else list_page(race, letter, sort, sel);
    }

    void unit_list(char letter, std::string& us) const {
        std::vector<std::pair<std::string, std::string>> units;
        for (const PageItem& it : cc.pages(PageKind::Skins))
            if (it.race == letter && std::none_of(units.begin(), units.end(), [&](const auto& u) { return u.second == it.unit; })) units.emplace_back(it.sub, it.unit);
        std::sort(units.begin(), units.end());
        if (std::none_of(units.begin(), units.end(), [&](const auto& u) { return u.second == us; })) us = units.empty() ? std::string() : units.front().second;
        const Rect vp = ui.at(rp(95, 287, 352, 346));
        int cur = -1;
        for (std::size_t i = 0; i < units.size(); ++i)
            if (units[i].second == us) cur = int(i);
        int moved = cur;
        const int pitch = ui.px(rp(0, 0, 0, 28.8f).h), item_h = ui.px(rp(0, 0, 0, 27).h);
        const Ui::Range rg = ui.list("collection/list", vp, int(units.size()), pitch, item_h, 1, moved);
        if (moved != cur && moved >= 0 && moved < int(units.size())) us = units[std::size_t(moved)].second;
        for (int i = rg.first; i < rg.first + rg.count; ++i) {
            const Rect r = ui.list_item_rect(i);
            Opts o;
            o.hint = units[std::size_t(i)].first;
            const bool on = units[std::size_t(i)].second == us;
            row_box(ui, r, false);
            if (ui.item("collection/unit:" + units[std::size_t(i)].second, r, on, "", o)) us = units[std::size_t(i)].second;
            ui.text(Rect{r.x0 + ui.px(rp(0, 0, 12, 0).w), r.y0, r.x1, r.y1}, upper(units[std::size_t(i)].first), v2::kLabel, on ? v2::kTextHi : v2::kTextBody);
        }
        ui.list_end();
        ui.scrollbar("collection/list", ui.at(rp(453, 287, 6, 346)));
        ui.fill(ui.at(rp(84, 643, 1122, 1)), kEdge, 255);
        ui.text(ui.at(rp(95, 652, 300, 20)), "LARGE FORMAT GAMES", v2::kLabel, v2::kTextHi);
        for (int i = 0; i < 4; ++i) {
            const Rect r = ui.at(rp(95.0f + 92.7f * float(i), 677, 83, 61));
            ui.fill(r, i == 0 ? theme::Rgb{12, 44, 96} : theme::Rgb{5, 12, 28}, 255);
            ui.edge(r, i == 0 ? theme::Rgb{70, 150, 230} : theme::Rgb{18, 44, 84}, i == 0 ? 1.5f : 1.0f);
            if (i == 0) ui.text(r, "+", v2::kH2, v2::kTextHi, Align::Centre);
        }
    }

    void skins_page(int race, char letter, int sort, std::string& sel) const {
        std::vector<const PageItem*> items;
        std::string& us = st.str["collection/unit" + std::to_string(race)];
        unit_list(letter, us);
        for (const PageItem& it : cc.pages(PageKind::Skins))
            if (it.unit == us && it.race == letter) items.push_back(&it);
        if (sort == 1) std::stable_sort(items.begin(), items.end(), [](const PageItem* a, const PageItem* b) { return a->is_default != b->is_default ? a->is_default : a->name < b->name; });
        else std::stable_sort(items.begin(), items.end(), [](const PageItem* a, const PageItem* b) { return a->is_default && !b->is_default; });
        const std::string cur_eq = equipped_id(ctx, "collection.skin." + us, items.empty() ? std::string() : items.front()->id);
        if (std::none_of(items.begin(), items.end(), [&](const PageItem* p) { return p->id == sel; })) sel = cur_eq;
        const IconAtlas::Icon* tip_art = nullptr;
        const PageItem* tip = nullptr;
        Rect tip_r{};
        for (std::size_t i = 0; i < items.size() && i < 6; ++i) {
            const PageItem& it = *items[i];
            const Rect r = ui.at(rp(479.0f + 240.0f * float(i % 3), 288.0f + 230.0f * float(i / 3), 228, 220));
            const bool on = it.id == sel, eq = it.id == cur_eq;
            Opts o;
            o.hint = it.name;
            Ui::BareLook bl;
            if (ui.bare_button("collection/skin:" + it.id, r, it.name, o, &bl)) sel = it.id;
            gradient_tile(ui, r, on, bl.hover > 0.5f, !it.owned);
            const std::string coll = lower(it.id.substr(std::min(it.id.size(), it.unit.size())));
            const IconAtlas::Icon* art = it.is_default ? tex(ctx, lower(it.unit) + "portrait_static.dds") : tex(ctx, lower(it.unit) + "_" + coll + "_portrait_static.dds");
            if (!art) art = tex(ctx, it.icon);
            const Rect pr{r.x0 + ui.px(rp(0, 0, 18, 0).w), r.y0 + ui.px(rp(0, 0, 0, 20).h), r.x1 - ui.px(rp(0, 0, 18, 0).w), r.y0 + ui.px(rp(0, 0, 0, 150).h)};
            ui.picture(pr, art, draw::Fit::Contain);
            ui.text(Rect{r.x0 + ui.px(rp(0, 0, 12, 0).w), r.y1 - ui.px(rp(0, 0, 0, 52).h), r.x1, r.y1 - ui.px(rp(0, 0, 0, 30).h)}, upper(it.name), v2::kLabel, it.owned ? v2::kTextHi : kMuted);
            const std::string status = eq ? "Equipped" : it.owned ? "Owned" : collection_free_only() ? std::string(collection_unavailable_text()) : std::string("Locked");
            ui.text(Rect{r.x0 + ui.px(rp(0, 0, 12, 0).w), r.y1 - ui.px(rp(0, 0, 0, 30).h), r.x1, r.y1 - ui.px(rp(0, 0, 0, 8).h)}, status, v2::kSmall, eq ? v2::kTextHi : kPale);
            if (!it.owned) padlock(ui, ctx, r);
            if (eq) equipped_corner(ui, ctx, r);
            if (bl.hover > 0.5f) {
                tip = &it;
                tip_r = r;
                tip_art = art;
            }
        }
        if (tip && !tip->info.empty()) tooltip_card(ui, tip_r, tip->name, tip->sub + " skin", tip->info);
        (void)tip_art;
        const PageItem* chosen = nullptr;
        for (const PageItem* p : items)
            if (p->id == sel) chosen = p;
        const bool eq_now = chosen && chosen->id == cur_eq;
        Opts eo;
        eo.enabled = chosen && chosen->owned && !eq_now;
        eo.hint = "Use the chosen skin for this unit.";
        if (ui.button("collection/equip", ui.at(rp(84, 772, 200, 42)), "EQUIP", ButtonKind::Primary, eo) && chosen) equip(ctx, "collection.skin." + us, chosen->id);
        Opts so;
        so.enabled = chosen && chosen->owned && !items.empty();
        so.hint = "Use the matching skin on every unit of this set.";
        if (ui.button("collection/equip_set", ui.at(rp(306, 772, 196, 42)), "EQUIP SET", ButtonKind::Normal, so) && chosen)
            for (const PageItem& it : cc.pages(PageKind::Skins))
                if (it.race == letter && it.owned && it.id.size() > it.unit.size() && it.id.substr(it.unit.size()) == chosen->id.substr(std::min(chosen->id.size(), chosen->unit.size())))
                    equip(ctx, "collection.skin." + it.unit, it.id);
        if (eq_now) info_row(525, "CURRENTLY EQUIPPED");
    }

    void announcer_preview(const PageItem* chosen) const {
        const Rect frame = ui.at(rp(480, 288, 352, 450));
        ui.fill(frame, theme::Rgb{5, 13, 30}, 255);
        ui.picture(frame, tex(ctx, chosen->large), draw::Fit::Cover);
        ui.edge(frame, kEdge, 1.0f);
        ui.text(ui.at(rp(855, 292, 330, 34)), upper(chosen->name), kBig, v2::kTextHi);
        if (!chosen->info.empty()) wrapped(ui, chosen->info, ui.at(rp(855, 344, 330, 120)), v2::kSmall, kPale, 8, Align::Left, ui.px(rp(0, 0, 0, 15).h));
        ui.text(ui.at(rp(855, 540, 330, 22)), "SOUND PREVIEW:", v2::kLabel, v2::kTextHi);
        for (std::size_t i = 0; i < chosen->rows.size(); ++i) {
            const Rect r = ui.at(rp(855, 568.0f + 36.0f * float(i), 327, 34));
            ui.fill(Rect{r.x0, r.y0, r.x1, r.y0 + 2}, theme::Rgb{20, 100, 200}, 255);
            ui.text(Rect{r.x0 + 2, r.y0 + 2, r.x1, r.y1}, chosen->rows[i].first, v2::kSmall, v2::kTextHi);
            Opts po;
            po.enabled = false;
            po.hint = "Sound previews are not part of this client yet.";
            ui.hotspot("collection/preview" + std::to_string(i), Rect{r.x1 - ui.px(rp(0, 0, 26, 0).w), r.y0 + 4, r.x1, r.y1}, "Play", po);
            ui.picture(Rect{r.x1 - ui.px(rp(0, 0, 26, 0).w), r.y0 + ui.px(rp(0, 0, 0, 4).h), r.x1, r.y1 - ui.px(rp(0, 0, 0, 2).h)}, glue(ctx, "@UI/Glues_Icons_PlayCircle"), draw::Fit::Contain);
        }
    }

    void console_preview(const PageItem* chosen, int race) const {
        const Rect frame = ui.at(rp(479, 288, 713, 450));
        ui.fill(frame, theme::Rgb{3, 8, 20}, 255);
        const char* const bg_race[3] = {"terran", "zerg", "protoss"};
        ui.picture(frame, tex(ctx, std::string("sc2_ui_collection_huds_background_") + bg_race[race] + ".dds"), draw::Fit::Cover);
        const IconAtlas::Icon* big = tex(ctx, chosen->large);
        if (!big) big = tex(ctx, chosen->thumb);
        ui.picture(frame, big, draw::Fit::Cover);
        ui.edge(frame, kEdge, 1.0f);
        ui.text(ui.at(rp(497, 300, 600, 34)), upper(chosen->name), kBig, v2::kTextHi);
        if (!chosen->info.empty()) wrapped(ui, chosen->info, ui.at(rp(497, 350, 340, 80)), v2::kSmall, kPale, 5, Align::Left, ui.px(rp(0, 0, 0, 15).h));
    }

    void list_page(int race, char letter, int sort, std::string& sel) const {
        std::vector<const PageItem*> items;
        const PageKind pk = tab == 2 ? PageKind::Announcers : PageKind::Consoles;
        for (const PageItem& it : cc.pages(pk)) {
            if (tab == 4 && it.race != 'G' && it.race != letter) continue;
            if (!it.is_default && !tex(ctx, it.thumb) && !tex(ctx, it.icon)) continue;
            items.push_back(&it);
        }
        if (sort == 1) std::stable_sort(items.begin(), items.end(), [](const PageItem* a, const PageItem* b) { return a->is_default != b->is_default ? a->is_default : a->name < b->name; });
        const std::string key = tab == 2 ? std::string("collection.equipped.announcer.") + letter : std::string("collection.equipped.console.") + letter;
        const std::string cur_eq = equipped_id(ctx, key, items.empty() ? std::string() : items.front()->id);
        const bool hide_owned = st.num["collection/hide" + std::to_string(tab)] != 0;
        std::vector<const PageItem*> shown;
        for (const PageItem* p : items)
            if (!hide_owned || !p->owned || p->id == cur_eq) shown.push_back(p);
        if (std::none_of(shown.begin(), shown.end(), [&](const PageItem* p) { return p->id == sel; })) sel = cur_eq;
        const Rect vp = ui.at(rp(95, 287, 352, 451));
        int cur = -1;
        for (std::size_t i = 0; i < shown.size(); ++i)
            if (shown[i]->id == sel) cur = int(i);
        int moved = cur;
        const int pitch = ui.px(rp(0, 0, 0, 50.3f).h), item_h = ui.px(rp(0, 0, 0, 48.5f).h);
        const Ui::Range rg = ui.list("collection/list", vp, int(shown.size()), pitch, item_h, 1, moved);
        if (moved != cur && moved >= 0 && moved < int(shown.size())) sel = shown[std::size_t(moved)]->id;
        const PageItem* tip = nullptr;
        Rect tip_r{};
        for (int i = rg.first; i < rg.first + rg.count; ++i) {
            const PageItem& it = *shown[std::size_t(i)];
            const Rect r = ui.list_item_rect(i);
            Opts o;
            o.hint = it.name;
            const bool on = it.id == sel, eq = it.id == cur_eq;
            Ui::BareLook bl;
            if (ui.bare_button("collection/row:" + it.id, r, it.name, o, &bl)) sel = it.id;
            row_box(ui, r, !it.owned && !eq);
            ui.item("collection/rowbg:" + it.id, r, on, "", Opts{});
            const IconAtlas::Icon* ic = tex(ctx, it.thumb);
            if (!ic) ic = tex(ctx, it.icon);
            const int isz = r.h();
            ui.picture(Rect{r.x0 + 1, r.y0 + 1, r.x0 + isz * 114 / 100, r.y1 - 1}, ic, draw::Fit::Cover);
            const int tx = r.x0 + isz * 114 / 100 + ui.px(rp(0, 0, 10, 0).w);
            const theme::Rgb nc = it.owned || eq ? v2::kTextHi : kMuted;
            ui.text(Rect{tx, r.y0 + ui.px(rp(0, 0, 0, 5).h), r.x1, r.y0 + ui.px(rp(0, 0, 0, 25).h)}, upper(it.name), v2::kLabel, nc);
            const std::string status = eq ? "Equipped" : it.owned ? "Owned" : collection_free_only() ? std::string(collection_unavailable_text()) : tab == 2 ? "Sold in the store" : "Locked";
            ui.text(Rect{tx, r.y0 + ui.px(rp(0, 0, 0, 24).h), r.x1, r.y1}, status, v2::kSmall, eq ? v2::kTextHi : kPale);
            if (!it.owned) padlock(ui, ctx, Rect{r.x1 - ui.px(rp(0, 0, 14, 0).w), r.y0 + ui.px(rp(0, 0, 0, 12).h), r.x1, r.y1});
            if (eq) equipped_corner(ui, ctx, r);
            if (bl.hover > 0.5f && !it.info.empty()) {
                tip = &it;
                tip_r = r;
            }
        }
        ui.list_end();
        ui.scrollbar("collection/list", ui.at(rp(453, 287, 6, 451)));
        const PageItem* chosen = nullptr;
        for (const PageItem* p : shown)
            if (p->id == sel) chosen = p;
        if (chosen) {
            if (tab == 2) announcer_preview(chosen);
            else console_preview(chosen, race);
            const bool eq_now = chosen->id == cur_eq;
            Opts eo;
            eo.enabled = chosen->owned && !eq_now;
            eo.hint = tab == 2 ? "Use this announcer for the chosen race." : "Use this console for the chosen race.";
            if (ui.button("collection/equip", ui.at(rp(84, 772, 200, 42)), tab == 2 ? std::string("EQUIP ") + kRaces[race] : std::string("EQUIP"), ButtonKind::Primary, eo))
                equip(ctx, key, chosen->id);
            if (tab == 2) {
                Opts ao;
                ao.enabled = chosen->owned;
                ao.hint = "Use this announcer for every race.";
                if (ui.button("collection/equip_all", ui.at(rp(306, 772, 196, 42)), "EQUIP ALL", ButtonKind::Normal, ao))
                    for (char l : kRaceLetter) equip(ctx, std::string("collection.equipped.announcer.") + l, chosen->id);
            }
            if (eq_now) info_row(tab == 2 ? 525.0f : 303.0f, "CURRENTLY EQUIPPED");
            else if (!chosen->owned) info_row(tab == 2 ? 525.0f : 303.0f, collection_free_only() ? collection_unavailable_text() : "SOLD IN THE STORE");
        }
        if (tip) tooltip_card(ui, tip_r, tip->name, tab == 2 ? "Announcer" : "Console", tip->info);
    }

    void emoticons_page() const {
        int& sort = st.num["collection/sort"];
        ui.dropdown("collection/sort", ui.at(rp(95, 237, 136, 27)), {"Newest", "Name"}, sort);
        bool on = st.num["collection/hide3"] != 0;
        checkbox(ui, "collection/hide", ui.at(rp(250, 238, 130, 24)), "Hide Owned", on);
        st.num["collection/hide3"] = on ? 1 : 0;
        std::vector<const PageItem*> shown;
        for (const PageItem& it : cc.pages(PageKind::Emoticons))
            if (!on || !it.owned) shown.push_back(&it);
        if (sort == 1) std::stable_sort(shown.begin(), shown.end(), [](const PageItem* a, const PageItem* b) { return a->is_default != b->is_default ? a->is_default : a->name < b->name; });
        std::string& sel = st.str["collection/sel3"];
        if (std::none_of(shown.begin(), shown.end(), [&](const PageItem* p) { return p->id == sel; })) sel = shown.empty() ? std::string() : shown.front()->id;
        const Rect vp = ui.at(rp(95, 287, 352, 451));
        int cur = -1;
        for (std::size_t i = 0; i < shown.size(); ++i)
            if (shown[i]->id == sel) cur = int(i);
        int moved = cur;
        const Ui::Range rg = ui.list("collection/list", vp, int(shown.size()), ui.px(rp(0, 0, 0, 50.3f).h), ui.px(rp(0, 0, 0, 48.5f).h), 1, moved);
        if (moved != cur && moved >= 0 && moved < int(shown.size())) sel = shown[std::size_t(moved)]->id;
        for (int i = rg.first; i < rg.first + rg.count; ++i) {
            const PageItem& it = *shown[std::size_t(i)];
            const Rect r = ui.list_item_rect(i);
            Opts o;
            o.hint = it.name;
            const bool is_sel = it.id == sel;
            row_box(ui, r, false);
            if (ui.item("collection/row:" + it.id, r, is_sel, "", o)) sel = it.id;
            const IconAtlas::Icon* ic = it.is_default ? tex(ctx, "sc2_ui_collection_emoticons_thumbnail_terranwarchest.dds") : nullptr;
            (void)ic;
            const int tx = r.x0 + ui.px(rp(0, 0, 66, 0).w);
            ui.text(Rect{tx, r.y0 + ui.px(rp(0, 0, 0, 5).h), r.x1, r.y0 + ui.px(rp(0, 0, 0, 25).h)}, upper(it.name), v2::kLabel, it.owned ? v2::kTextHi : kMuted);
            ui.text(Rect{tx, r.y0 + ui.px(rp(0, 0, 0, 24).h), r.x1, r.y1}, it.owned ? "Owned" : collection_free_only() ? collection_unavailable_text() : "Locked", v2::kSmall, kPale);
            if (!it.owned) padlock(ui, ctx, Rect{r.x1 - ui.px(rp(0, 0, 14, 0).w), r.y0 + ui.px(rp(0, 0, 0, 12).h), r.x1, r.y1});
        }
        ui.list_end();
        ui.scrollbar("collection/list", ui.at(rp(453, 287, 6, 451)));
        const PageItem* chosen = nullptr;
        for (const PageItem* p : shown)
            if (p->id == sel) chosen = p;
        if (chosen) {
            const Rect table = ui.at(rp(480, 288, 352, 450));
            ui.fill(table, theme::Rgb{5, 13, 30}, 255);
            ui.edge(table, kEdge, 1.0f);
            ui.fill(Rect{table.x0, table.y0, table.x1, table.y0 + ui.px(rp(0, 0, 0, 28).h)}, theme::Rgb{14, 34, 70}, 255);
            ui.text(ui.at(rp(532, 293, 120, 18)), "Name", v2::kLabel, v2::kTextHi);
            ui.text(ui.at(rp(674, 293, 120, 18)), "Command", v2::kLabel, v2::kTextHi);
            const Rect vp2 = ui.at(rp(482, 318, 340, 418));
            int sel2 = -1;
            const Ui::Range r2 = ui.list("collection/emotes", vp2, int(chosen->rows.size()), ui.px(rp(0, 0, 0, 28.8f).h), ui.px(rp(0, 0, 0, 28.8f).h), 1, sel2);
            for (int i = r2.first; i < r2.first + r2.count; ++i) {
                const Rect r = ui.list_item_rect(i);
                const int d = ui.px(rp(0, 0, 18, 0).w);
                const Rect face{r.x0 + ui.px(rp(0, 0, 10, 0).w), r.y0 + (r.h() - d) / 2, r.x0 + ui.px(rp(0, 0, 10, 0).w) + d, r.y0 + (r.h() - d) / 2 + d};
                disc(ui, face, theme::Rgb{236, 188, 40}, 255);
                ring(ui, face, theme::Rgb{150, 96, 20}, 1);
                ui.fill(Rect{face.x0 + face.w() * 3 / 10, face.y0 + face.h() * 3 / 10, face.x0 + face.w() * 4 / 10, face.y0 + face.h() * 5 / 10}, theme::Rgb{60, 36, 10}, 255);
                ui.fill(Rect{face.x0 + face.w() * 6 / 10, face.y0 + face.h() * 3 / 10, face.x0 + face.w() * 7 / 10, face.y0 + face.h() * 5 / 10}, theme::Rgb{60, 36, 10}, 255);
                ui.text(Rect{r.x0 + ui.px(rp(0, 0, 50, 0).w), r.y0, r.x1, r.y1}, chosen->rows[std::size_t(i)].first, v2::kSmall, v2::kTextHi);
                ui.text(Rect{r.x0 + ui.px(rp(0, 0, 192, 0).w), r.y0, r.x1, r.y1}, chosen->rows[std::size_t(i)].second, v2::kSmall, v2::kTextHi);
            }
            ui.list_end();
            ui.scrollbar("collection/emotes", ui.at(rp(824, 318, 6, 418)));
            ui.text(ui.at(rp(855, 292, 330, 34)), upper(chosen->name), kBig, v2::kTextHi);
            if (!chosen->info.empty()) wrapped(ui, chosen->info, ui.at(rp(855, 344, 330, 80)), v2::kSmall, kPale, 4, Align::Left, ui.px(rp(0, 0, 0, 15).h));
        }
    }

    void category_column(const std::vector<Category>& cats, int& cat, std::string& sel) const {
        for (std::size_t i = 0; i < cats.size(); ++i) {
            const Rect r = ui.at(rp(95, 287.0f + 28.8f * float(i), 358, 27));
            Opts o;
            o.hint = std::string("Show ") + cats[i].label + ".";
            const bool on = int(i) == cat;
            row_box(ui, r, false);
            if (ui.item("collection/cat/" + std::to_string(i), r, on, "", o) && !on) {
                cat = int(i);
                sel.clear();
                st.scroll_px["collection/grid"] = 0;
            }
            ui.text(Rect{r.x0 + ui.px(rp(0, 0, 12, 0).w), r.y0, r.x1, r.y1}, cats[i].label, v2::kLabel, on ? v2::kTextHi : v2::kTextBody);
        }
    }

    std::vector<Tile> augment_tiles(const Category& picked, int kind, bool portraits, int show, const std::string& needle) const {
        std::vector<Tile> tiles;
        if (portraits) {
            PortraitCatalog& pc = ctx.portraits();
            if (ui.input()) ctx.scan_portraits(6);
            for (const std::vector<PortraitCatalog::Entry>* list : {&pc.heroes(), &pc.units()})
                for (const PortraitCatalog::Entry& e : *list) {
                    Tile t;
                    t.id = e.ref.format();
                    t.name = e.name;
                    t.kind = "Portrait";
                    t.owned = collection_portrait_free(e.ref.kind == PortraitRef::Kind::Hero, e.ref.id);
                    if (!needle.empty() && lower(t.name).find(needle) == std::string::npos) continue;
                    if ((show == 1 && !t.owned) || (show == 2 && t.owned)) continue;
                    t.art = ctx.portrait_texture(e.texture);
                    tiles.push_back(std::move(t));
                }
            std::stable_partition(tiles.begin(), tiles.end(), [](const Tile& t) { return t.owned; });
        } else if (kind >= 0) {
            for (const CollectionItem& it : cc.items(CollectionKind(kind))) {
                Tile t;
                t.id = it.id;
                t.name = it.name;
                t.owned = it.owned;
                t.kind = picked.label;
                if (!needle.empty() && lower(t.name).find(needle) == std::string::npos) continue;
                if ((show == 1 && !t.owned) || (show == 2 && t.owned)) continue;
                tiles.push_back(std::move(t));
            }
        }
        return tiles;
    }

    int augment_grid(const Rect& vp, const std::vector<Tile>& tiles, int kind, bool wide, const std::string& needle, const std::string& equipped, std::string& sel, const Tile*& tip,
                     Rect& tip_r) const {
        int sel_index = -1;
        for (std::size_t i = 0; i < tiles.size(); ++i)
            if (tiles[i].id == sel) sel_index = int(i);
        if (tiles.empty()) {
            const char* line = kind == -2 ? "No animations in this install" : !needle.empty() ? "Nothing matches the filter" : "Nothing here yet";
            ui.text(Rect{vp.x0, vp.y0 + ui.px(rp(0, 0, 0, 190).h), vp.x1, vp.y0 + ui.px(rp(0, 0, 0, 220).h)}, line, v2::kH3, v2::kTextHi, Align::Centre);
        } else {
            const int cols = wide ? 2 : 7;
            const int pitch = ui.px(rp(0, 0, 0, wide ? 155.0f : 152.0f).h), item_h = ui.px(rp(0, 0, 0, wide ? 142.0f : 146.0f).h);
            int moved = sel_index;
            const Ui::Range rg = ui.list("collection/grid", vp, int(tiles.size()), pitch, item_h, cols, moved);
            if (moved != sel_index && moved >= 0 && moved < int(tiles.size())) {
                sel_index = moved;
                sel = tiles[std::size_t(moved)].id;
            }
            for (int i = rg.first; i < rg.first + rg.count; ++i) {
                const Tile& t = tiles[std::size_t(i)];
                const Rect r = ui.list_item_rect(i);
                Opts o;
                o.hint = t.name;
                Ui::BareLook bl;
                if (ui.bare_button("collection/item:" + t.id, r, t.name, o, &bl)) {
                    sel = t.id;
                    sel_index = i;
                }
                gradient_tile(ui, r, i == sel_index, bl.hover > 0.5f, !t.owned);
                const int name_h = ui.px(rp(0, 0, 0, wide ? 34.0f : 52.0f).h);
                const Rect art{r.x0 + 2, r.y0 + 2, r.x1 - 2, r.y1 - name_h};
                if (t.art) ui.picture(art, t.art, draw::Fit::Cover);
                if (tile_band_old()) {
                    ui.fill(Rect{r.x0 + 1, r.y1 - name_h, r.x1 - 1, r.y1 - 1}, theme::Rgb{8, 22, 48}, 235);
                    ui.fill(Rect{r.x0 + 1, r.y1 - name_h, r.x1 - 1, r.y1 - name_h + 1}, theme::Rgb{40, 110, 190}, 255);
                } else {
                    const int bh = std::max(1, name_h - 2);
                    constexpr int kSteps = 8;
                    for (int k = 0; k < kSteps; ++k) {
                        const int y0 = r.y1 - 1 - bh + bh * k / kSteps, y1 = r.y1 - 1 - bh + bh * (k + 1) / kSteps;
                        ui.fill(Rect{r.x0 + 1, y0, r.x1 - 1, y1}, theme::Rgb{std::uint8_t(14 + 4 * k / (kSteps - 1)), std::uint8_t(33 + 15 * k / (kSteps - 1)), std::uint8_t(55 + 27 * k / (kSteps - 1))}, 255);
                    }
                    ui.fill(Rect{r.x0 + 1, r.y1 - name_h, r.x1 - 1, r.y1 - name_h + 1}, theme::Rgb{40, 110, 190}, 255);
                    if (i != sel_index && bl.hover <= 0.5f) ui.edge(r, theme::Rgb{30, 87, 137}, 1.0f);
                }
                wrapped(ui, t.name, Rect{r.x0 + ui.px(3.0f), r.y1 - name_h + ui.px(wide ? 8.0f : 5.0f), r.x1 - ui.px(3.0f), r.y1}, v2::kSmall, t.owned ? v2::kTextHi : kMuted, wide ? 1 : 3,
                        Align::Centre, ui.px(rp(0, 0, 0, 14).h));
                if (!t.owned) padlock(ui, ctx, r);
                if (t.id == equipped) equipped_corner(ui, ctx, r);
                if (bl.hover > 0.5f) {
                    tip = &t;
                    tip_r = r;
                }
            }
            ui.list_end();
            ui.scrollbar("collection/grid", ui.at(rp(1196, 288, 6, 450)));
        }
        return sel_index;
    }

    void augments_page() const {
        const std::vector<Category> cats = {{"PORTRAITS", -1},
                                            {"SPRAYS", int(CollectionKind::Sprays)},
                                            {"TERRAN BANNERS", int(CollectionKind::TerranBanners)},
                                            {"ZERG BANNERS", int(CollectionKind::ZergBanners)},
                                            {"PROTOSS BANNERS", int(CollectionKind::ProtossBanners)},
                                            {"RANDOM BANNERS", int(CollectionKind::RandomBanners)},
                                            {"TERRAN DECALS", int(CollectionKind::TerranDecals)},
                                            {"ZERG DECALS", int(CollectionKind::ZergDecals)},
                                            {"PROTOSS DECALS", int(CollectionKind::ProtossDecals)},
                                            {"ANIMATIONS", -2}};
        int& cat = st.num["collection/cat"];
        cat = std::max(0, std::min(int(cats.size()) - 1, cat));
        std::string& sel = st.str["collection/sel"];
        std::string& search = st.str["collection/search"];
        const int kind = cats[std::size_t(cat)].kind;
        const bool portraits = kind == -1;
        const bool wide = kind == int(CollectionKind::TerranBanners) || kind == int(CollectionKind::ZergBanners) || kind == int(CollectionKind::ProtossBanners) ||
                          kind == int(CollectionKind::RandomBanners);
        std::string placeholder = std::string("Filter ") + (portraits ? "Portraits" : wide ? "Banners" : cats[std::size_t(cat)].label);
        for (std::size_t i = 1; i < placeholder.size(); ++i) placeholder[i] = char(std::tolower(static_cast<unsigned char>(placeholder[i])));
        Opts so;
        so.hint = "Type to filter by name.";
        ui.text_field("collection/search", ui.at(rp(95, 237, 358, 28)), search, 24, placeholder.c_str(), so);
        int& show = st.num["collection/show"];
        ui.dropdown("collection/show", ui.at(rp(479, 237, 136, 27)), {"All", "Owned", "Locked"}, show);
        if (portraits) {
            bool near_base = st.num["collection/near"] != 0;
            checkbox(ui, "collection/near", ui.at(rp(635, 238, 250, 24)), "Show Portrait Near Base", near_base);
            st.num["collection/near"] = near_base ? 1 : 0;
        }
        category_column(cats, cat, sel);
        const std::string needle = lower(search);
        const std::vector<Tile> tiles = augment_tiles(cats[std::size_t(cat)], kind, portraits, show, needle);
        const Rect vp = ui.at(rp(479, 288, 713, 450));
        const std::string equipped = portraits ? PortraitRef::parse(ctx.settings.profile_portrait()).format() : ctx.settings.get("collection.equipped." + std::to_string(kind));
        const Tile* tip = nullptr;
        Rect tip_r{};
        const int sel_index = augment_grid(vp, tiles, kind, wide, needle, equipped, sel, tip, tip_r);
        ui.publish_region("collection/tiles", vp, std::to_string(tiles.size()));
        const bool can = sel_index >= 0 && tiles[std::size_t(sel_index)].owned;
        const bool is_equipped = sel_index >= 0 && sel == equipped;
        Opts eo;
        eo.enabled = can && !is_equipped;
        eo.hint = "Use the chosen item.";
        if (ui.button("collection/equip", ui.at(rp(84, 772, 200, 42)), "EQUIP", ButtonKind::Primary, eo)) {
            const bool ok = portraits ? ctx.settings.set_profile_portrait(sel) : ctx.settings.set("collection.equipped." + std::to_string(kind), sel);
            if (!ok) ctx.fx.toast(setting_trouble(), true);
        }
        if (is_equipped) info_row(303, "CURRENTLY EQUIPPED");
        else if (sel_index >= 0 && !tiles[std::size_t(sel_index)].owned) info_row(303, collection_free_only() ? collection_unavailable_text() : "SOLD IN THE STORE");
        if (tip) tooltip_card(ui, tip_r, tip->name, tip->kind, tip->owned ? std::string("Equip it to use it on your profile.") : std::string(collection_free_only() ? collection_unavailable_text() : "Sold in the store, which needs a connection."));
    }
};

}

bool screen_collection_pages(Ui& ui, ShellCtx& ctx) {
    chrome(ui, ctx, "COLLECTION", menu_chrome_flags());
    UiState& st = ui.state();
    int& tab = st.num["collection/tab"];
    if (!st.num.count("collection/primed")) {
        st.num["collection/primed"] = 1;
        tab = 5;
        st.str["collection/sel"] = PortraitRef::parse(ctx.settings.profile_portrait()).format();
    }
    int& last_tab = st.num["collection/last_tab"];
    if (last_tab != tab) {
        last_tab = tab;
        st.num["collection/cat"] = 0;
        st.str["collection/search"].clear();
        st.scroll_px["collection/grid"] = 0;
        st.scroll_px["collection/list"] = 0;
    }
    static const char* const kTitles[6] = {"Featured", "Skins", "Announcers", "Emoticons", "Consoles", "Augments"};
    static const char* const kSub[6] = {"Browse new items and bundles available for purchase", "Browse and equip skins for your Multiplayer units",
                                        "Browse and customize your announcers for Multiplayer and Co-op", "Browse available emoticon packs to customize your chat",
                                        "Browse and equip consoles for Multiplayer", "Equip portraits, sprays and other items to personalize your identity"};
    page_title(ui, ctx, kTitles[tab], kSub[tab]);
    const Rect body = ui.at(rp(82, 222, 1126, 530));
    ui.panel(body);
    ui.fill(body.inset(2), kNavy, 150);
    ui.publish_region("collection/body", body);
    const CollectionPages pages{ui, ctx, st, tab, ctx.collection()};
    if (tab == 0) pages.featured_page();
    else if (tab == 1 || tab == 2 || tab == 4) pages.race_pages();
    else if (tab == 3) pages.emoticons_page();
    else pages.augments_page();
    toasts(ui, ctx);
    return true;
}

}  // namespace omc::app::shell
