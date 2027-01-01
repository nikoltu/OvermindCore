#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

#include "omc/app/setting_trouble.hpp"
#include "omc/app/portrait_catalog.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/shell_screens.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;

namespace {

bool collection_ui_old() {
    static const bool old = std::getenv("OMC_COLLECTION_UI_OLD") != nullptr;
    return old;
}

bool coop_ui_old() {
    static const bool old = std::getenv("OMC_COOP_UI_OLD") != nullptr;
    return old;
}

layout::R rp(float x, float y, float w, float h) {
    constexpr float k = 2136.0f / 1538.0f;
    return layout::R{x * k, (y - 31.0f) * k, w * k, h * k};
}

const theme::Rgb kNavy{8, 15, 30};
const theme::Rgb kEdge{22, 58, 108};
const theme::Rgb kPale{140, 200, 255};
const theme::Type kTitle{44, 0.06f, theme::Face::HeaderExtended};
const theme::Type kTab{14, 0.08f, theme::Face::HeaderExtended};
const theme::Type kRow{17, 0.06f, theme::Face::HeaderExtended};

std::string upper(std::string s) {
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

struct Category {
    const char* label;
    int kind;
};

struct Tile {
    std::string id, name, note;
    const IconAtlas::Icon* art = nullptr;
    bool owned = true;
};

void wrapped(Ui& ui, const std::string& text, const Rect& r, theme::Type role, theme::Rgb c, int max_lines, Align a) {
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
    const int lh = ui.px(rp(0, 0, 0, 14).h);
    for (int n = 0; n < int(lines.size()) && n < max_lines; ++n) ui.text(Rect{r.x0, r.y0 + n * lh, r.x1, r.y0 + (n + 1) * lh}, lines[std::size_t(n)], role, c, a);
}

void tile_frame(Ui& ui, ShellCtx& ctx, const Rect& r, bool selected, bool owned) {
    ui.fill(r, theme::Rgb{6, 16, 36}, 255);
    ui.edge(r, selected ? theme::Rgb{120, 200, 255} : kEdge, selected ? 2.0f : 1.0f);
    if (!owned) ui.picture(Rect{r.x1 - ui.px(rp(0, 0, 18, 0).w), r.y0 + ui.px(rp(0, 0, 0, 4).h), r.x1 - ui.px(rp(0, 0, 4, 0).w), r.y0 + ui.px(rp(0, 0, 0, 18).h)}, ctx.glue_image("@UI/SC2_UI_Collection_Icon_Locked"), draw::Fit::Contain);
    (void)ctx;
}

}  // namespace

bool screen_collection(Ui& ui, ShellCtx& ctx) {
    if (collection_ui_old()) return screen_portraits(ui, ctx);
    if (!collection_pages_old()) return screen_collection_pages(ui, ctx);
    chrome(ui, ctx, "COLLECTION", menu_chrome_flags());
    UiState& st = ui.state();
    int& tab = st.num["collection/tab"];
    int& cat = st.num["collection/cat"];
    std::string& sel = st.str["collection/sel"];
    std::string& search = st.str["collection/search"];
    static const char* const kTabs[6] = {"FEATURED", "SKINS", "ANNOUNCERS", "EMOTICONS", "CONSOLES", "AUGMENTS"};
    static const float kTabX[6] = {82, 192, 267, 406, 527, 639};
    static const float kTabW[6] = {90, 62, 118, 104, 98, 100};
    if (!st.num.count("collection/primed")) {
        st.num["collection/primed"] = 1;
        tab = 5;
        sel = PortraitRef::parse(ctx.settings.profile_portrait()).format();
    }
    CollectionCatalog& cc = ctx.collection();
    for (int i = 0; i < 6; ++i) {
        const Rect r = ui.at(rp(kTabX[i] - 8, 90, kTabW[i] + 16, 20));
        Opts o;
        o.hint = std::string("Show ") + kTabs[i] + ".";
        Ui::BareLook bl;
        if (ui.bare_button(std::string("collection/tab/") + std::to_string(i), r, kTabs[i], o, &bl) && tab != i) {
            tab = i;
            cat = 0;
            sel.clear();
            search.clear();
        }
        ui.text(r, kTabs[i], kTab, i == tab ? v2::kTextHi : (bl.hover ? kPale : theme::Rgb{90, 150, 220}), Align::Centre);
    }
    ui.publish_region("collection/tabs", ui.at(rp(70, 86, 700, 28)));

    static const char* const kTitles[6] = {"FEATURED", "SKINS", "ANNOUNCERS", "EMOTICONS", "CONSOLES", "AUGMENTS"};
    static const char* const kSub[6] = {"Discover what is new and what the community has made.", "Change how your units look in a match.",
                                        "Pick the voice that calls out your game.", "Choose the emoticons you can use in chat.",
                                        "Pick the frame around the in-game interface.", "Equip portraits, sprays and other items to personalize your identity"};
    ui.text(ui.at(rp(82, 148, 700, 40)), kTitles[tab], kTitle, v2::kTextHi);
    ui.text(ui.at(rp(82, 182, 900, 20)), kSub[tab], v2::kSmall, kPale);

    std::vector<Category> cats;
    const auto add_cat = [&cats](const char* label, int k) { cats.push_back(Category{label, k}); };
    if (tab == 5) {
        add_cat("PORTRAITS", -1);
        add_cat("SPRAYS", int(CollectionKind::Sprays));
        add_cat("TERRAN BANNERS", int(CollectionKind::TerranBanners));
        add_cat("ZERG BANNERS", int(CollectionKind::ZergBanners));
        add_cat("PROTOSS BANNERS", int(CollectionKind::ProtossBanners));
        add_cat("RANDOM BANNERS", int(CollectionKind::RandomBanners));
        add_cat("TERRAN DECALS", int(CollectionKind::TerranDecals));
        add_cat("ZERG DECALS", int(CollectionKind::ZergDecals));
        add_cat("PROTOSS DECALS", int(CollectionKind::ProtossDecals));
        add_cat("ANIMATIONS", -2);
    } else if (tab == 1) add_cat("UNIT SKINS", int(CollectionKind::Skins));
    else if (tab == 2) add_cat("ANNOUNCERS", int(CollectionKind::Announcers));
    else if (tab == 3) add_cat("EMOTICON PACKS", int(CollectionKind::Emoticons));
    else if (tab == 4) add_cat("CONSOLES", int(CollectionKind::Consoles));
    else add_cat("WHAT IS NEW", -3);
    cat = std::max(0, std::min(int(cats.size()) - 1, cat));

    const std::string needle = lower(search);
    std::vector<Tile> tiles;
    const int kind = cats[std::size_t(cat)].kind;
    bool portraits = false;
    if (kind == -1) {
        portraits = true;
        PortraitCatalog& pc = ctx.portraits();
        if (ui.input()) ctx.scan_portraits(6);
        for (const std::vector<PortraitCatalog::Entry>* list : {&pc.heroes(), &pc.units()})
            for (const PortraitCatalog::Entry& e : *list) {
                Tile t;
                t.id = e.ref.format();
                t.name = e.name;
                t.owned = collection_portrait_free(e.ref.kind == PortraitRef::Kind::Hero, e.ref.id);
                if (!needle.empty() && lower(t.name).find(needle) == std::string::npos) continue;
                t.art = ctx.portrait_texture(e.texture);
                tiles.push_back(std::move(t));
            }
        std::stable_partition(tiles.begin(), tiles.end(), [](const Tile& t) { return t.owned; });
    } else if (kind >= 0) {
        for (const CollectionItem& it : cc.items(CollectionKind(kind))) {
            Tile t;
            t.id = it.id;
            t.name = it.name;
            t.note = it.note;
            t.owned = it.owned;
            if (!needle.empty() && lower(t.name).find(needle) == std::string::npos) continue;
            tiles.push_back(std::move(t));
        }
    }

    const Rect body = ui.at(rp(82, 222, 1126, 530));
    ui.fill(body, kNavy, 255);
    ui.edge(body, kEdge, 1.0f);
    ui.publish_region("collection/body", body);
    ui.fill(ui.at(rp(466, 223, 1, 528)), kEdge, 255);

    Opts so;
    so.hint = "Type to filter by name.";
    ui.text_field("collection/search", ui.at(rp(94, 237, 360, 28)), search, 24, "Filter", so);
    for (std::size_t i = 0; i < cats.size(); ++i) {
        const Rect r = ui.at(rp(94, 287.0f + 28.8f * float(i), 360, 27));
        Opts o;
        o.hint = std::string("Show ") + cats[i].label + ".";
        Ui::BareLook bl;
        if (ui.bare_button("collection/cat/" + std::to_string(i), r, cats[i].label, o, &bl) && int(i) != cat) {
            cat = int(i);
            sel.clear();
            st.scroll_px["collection/grid"] = 0;
        }
        ui.fill(r, int(i) == cat ? theme::Rgb{10, 40, 96} : theme::Rgb{6, 18, 42}, 255);
        ui.edge(r, int(i) == cat ? theme::Rgb{120, 200, 255} : kEdge, int(i) == cat ? 2.0f : 1.0f);
        ui.text(Rect{r.x0 + ui.px(rp(0, 0, 12, 0).w), r.y0, r.x1, r.y1}, cats[i].label, kRow, int(i) == cat ? v2::kTextHi : v2::kTextBody);
    }

    const bool wide = kind == int(CollectionKind::TerranBanners) || kind == int(CollectionKind::ZergBanners) || kind == int(CollectionKind::ProtossBanners) ||
                      kind == int(CollectionKind::RandomBanners) || kind == int(CollectionKind::Consoles) || kind == int(CollectionKind::Announcers);
    const Rect vp = ui.at(rp(478, 237, 716, 505));
    int sel_index = -1;
    for (std::size_t i = 0; i < tiles.size(); ++i)
        if (tiles[i].id == sel) sel_index = int(i);
    if (tiles.empty()) {
        const char* line = kind == -2 ? "No animations in this install" : kind == -3 ? "Nothing new to show while offline" : !needle.empty() ? "Nothing matches the filter" : "Nothing here yet";
        ui.text(Rect{vp.x0, vp.y0 + ui.px(rp(0, 0, 0, 200).h), vp.x1, vp.y0 + ui.px(rp(0, 0, 0, 230).h)}, line, v2::kH3, v2::kTextHi, Align::Centre);
    } else {
        const int cols = wide ? 2 : 7;
        const int pitch = ui.px(rp(0, 0, 0, wide ? 78.0f : 152.0f).h), item_h = ui.px(rp(0, 0, 0, wide ? 70.0f : 146.0f).h);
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
            if (ui.item("collection/item:" + t.id, r, i == sel_index, "", o)) {
                sel = t.id;
                sel_index = i;
            }
            tile_frame(ui, ctx, r, i == sel_index, t.owned);
            const int name_h = ui.px(rp(0, 0, 0, wide ? 70.0f : 44.0f).h);
            if (!wide) {
                if (t.art) ui.picture(Rect{r.x0 + ui.px(2.0f), r.y0 + ui.px(2.0f), r.x1 - ui.px(2.0f), r.y1 - name_h}, t.art, draw::Fit::Contain);
                wrapped(ui, t.name, Rect{r.x0 + ui.px(3.0f), r.y1 - name_h + ui.px(4.0f), r.x1 - ui.px(3.0f), r.y1}, v2::kSmall, t.owned ? v2::kTextHi : theme::Rgb{90, 120, 160}, 3, Align::Centre);
            } else {
                wrapped(ui, t.name, Rect{r.x0 + ui.px(12.0f), r.y0 + ui.px(8.0f), r.x1 - ui.px(24.0f), r.y1}, v2::kBody, t.owned ? v2::kTextHi : theme::Rgb{90, 120, 160}, 2, Align::Left);
                if (!t.note.empty()) ui.text(Rect{r.x0 + ui.px(12.0f), r.y1 - ui.px(26.0f), r.x1, r.y1}, t.note, v2::kSmall, theme::Rgb{90, 130, 180});
            }
        }
        ui.list_end();
        ui.scrollbar("collection/grid", ui.at(rp(1196, 237, 6, 505)));
    }
    ui.publish_region("collection/tiles", vp, std::to_string(tiles.size()));

    const std::string equipped = portraits ? PortraitRef::parse(ctx.settings.profile_portrait()).format() : ctx.settings.get("collection.equipped." + std::to_string(kind));
    const bool can = sel_index >= 0 && tiles[std::size_t(sel_index)].owned;
    const bool is_equipped = sel_index >= 0 && sel == equipped;
    Opts eo;
    eo.enabled = can && !is_equipped;
    eo.hint = "Use the chosen item.";
    if (ui.button("collection/equip", ui.at(rp(84, 772, 198, 42)), "EQUIP", ButtonKind::Primary, eo)) {
        const bool ok = portraits ? ctx.settings.set_profile_portrait(sel) : ctx.settings.set("collection.equipped." + std::to_string(kind), sel);
        if (!ok) ctx.fx.toast(setting_trouble(), true);
    }
    if (is_equipped) ui.text(ui.at(rp(310, 780, 300, 26)), "CURRENTLY EQUIPPED", v2::kH3, v2::kTextHi);
    else if (sel_index >= 0 && !tiles[std::size_t(sel_index)].owned) ui.text(ui.at(rp(310, 780, 520, 26)), collection_free_only() ? collection_unavailable_text() : "Sold in the store, which needs a connection", v2::kSmall, kPale);
    if (sel_index >= 0) {
        const Tile& t = tiles[std::size_t(sel_index)];
        ui.text(ui.at(rp(310, 750, 600, 22)), t.name, v2::kBody, v2::kTextBody);
    }
    toasts(ui, ctx);
    return true;
}

bool screen_coop(Ui& ui, ShellCtx& ctx) {
    if (!coop_pages_old()) return screen_coop_pages(ui, ctx);
    chrome(ui, ctx, "CO-OP", menu_chrome_flags());
    if (coop_ui_old()) return true;
    UiState& st = ui.state();
    int& mode = st.num["coop/mode"];
    std::string& sel = st.str["coop/sel"];
    CollectionCatalog& cc = ctx.collection();
    static const char* const kModes[3] = {"COMMANDERS", "MISSIONS", "MUTATORS"};
    ui.text(ui.at(rp(82, 100, 700, 40)), "WEEKLY MUTATION", kTitle, v2::kTextHi);
    ui.text(ui.at(rp(82, 142, 900, 20)), "Co-op play needs a connection to the online service.", v2::kSmall, kPale);
    for (int i = 0; i < 3; ++i) {
        const Rect r = ui.at(rp(82.0f + 150.0f * float(i), 176, 142, 30));
        Opts o;
        o.hint = std::string("Show ") + kModes[i] + ".";
        Ui::BareLook mbl;
        if (ui.bare_button(std::string("coop/mode/") + std::to_string(i), r, kModes[i], o, &mbl) && mode != i) {
            mode = i;
            sel.clear();
        }
        ui.fill(r, i == mode ? theme::Rgb{10, 40, 96} : theme::Rgb{6, 18, 42}, 255);
        ui.edge(r, i == mode ? theme::Rgb{120, 200, 255} : kEdge, i == mode ? 2.0f : 1.0f);
        ui.text(r, kModes[i], kRow, i == mode ? v2::kTextHi : v2::kTextBody, Align::Centre);
    }
    const Rect body = ui.at(rp(82, 222, 1126, 530));
    ui.fill(body, kNavy, 255);
    ui.edge(body, kEdge, 1.0f);
    ui.publish_region("coop/body", body);
    std::string detail_title, detail_text;
    if (mode == 0) {
        const std::vector<CollectionItem>& list = cc.items(CollectionKind::CoopCommanders);
        if (sel.empty() && !list.empty()) sel = list.front().id;
        int slot = 0;
        for (std::size_t i = 0; i < list.size(); ++i) {
            std::string file = lower(list[i].id);
            if (file == "horner") file = "hanandhorner";
            const IconAtlas::Icon* art = ctx.data_image("Assets/Textures/sc2_ui_userprofile_summary_commander_" + file + ".dds");
            if (!art) continue;
            const Rect r = ui.at(rp(94.0f + 66.0f * float(slot++ % 16), 236.0f, 60, 60));
            Opts o;
            o.hint = list[i].name;
            if (ui.item("coop/commander:" + list[i].id, r, list[i].id == sel, "", o)) sel = list[i].id;
            ui.fill(r, theme::Rgb{6, 16, 36}, 255);
            ui.picture(r, art, draw::Fit::Cover);
            ui.edge(r, list[i].id == sel ? theme::Rgb{120, 200, 255} : kEdge, list[i].id == sel ? 2.0f : 1.0f);
            if (list[i].id == sel) {
                detail_title = list[i].name;
                detail_text = list[i].note;
            }
        }
    } else if (mode == 1) {
        const std::vector<CollectionItem>& list = cc.items(CollectionKind::CoopMissions);
        if (sel.empty() && !list.empty()) sel = list.front().id;
        for (std::size_t i = 0; i < list.size(); ++i) {
            const Rect r = ui.at(rp(94.0f + 360.0f * float(i % 3), 236.0f + 44.0f * float(i / 3), 350, 38));
            Opts o;
            o.hint = list[i].name;
            if (ui.item("coop/mission:" + list[i].id, r, list[i].id == sel, "", o)) sel = list[i].id;
            ui.fill(r, list[i].id == sel ? theme::Rgb{10, 40, 96} : theme::Rgb{6, 18, 42}, 255);
            ui.edge(r, list[i].id == sel ? theme::Rgb{120, 200, 255} : kEdge, 1.0f);
            ui.text(Rect{r.x0 + ui.px(rp(0, 0, 10, 0).w), r.y0, r.x1, r.y1}, list[i].name, kRow, v2::kTextHi);
            if (list[i].id == sel) detail_title = list[i].name;
        }
    } else {
        ui.text(Rect{body.x0, body.y0 + ui.px(rp(0, 0, 0, 200).h), body.x1, body.y0 + ui.px(rp(0, 0, 0, 230).h)}, "Mutators come with the weekly mutation", v2::kH3, v2::kTextHi, Align::Centre);
        ui.text(Rect{body.x0, body.y0 + ui.px(rp(0, 0, 0, 236).h), body.x1, body.y0 + ui.px(rp(0, 0, 0, 260).h)}, "They need a connection to the online service.", v2::kSmall, kPale, Align::Centre);
    }
    if (!detail_title.empty()) {
        ui.text(ui.at(rp(94, 330, 700, 40)), upper(detail_title), kTitle, v2::kTextHi);
        wrapped(ui, detail_text, ui.at(rp(94, 380, 700, 120)), v2::kBody, v2::kTextBody, 5, Align::Left);
    }
    Opts po;
    po.enabled = false;
    po.hint = "Co-op play needs the online service.";
    ui.button("coop/play", ui.at(rp(84, 772, 260, 42)), mode == 2 ? "PLAY MUTATION" : "PLAY", ButtonKind::Primary, po);
    toasts(ui, ctx);
    return true;
}

}  // namespace omc::app::shell
