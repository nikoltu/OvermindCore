#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/app/map_list.hpp"
#include "omc/app/shell_page.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;

bool custom_pages_old() {
    static const bool old = std::getenv("OMC_CUSTOM_PAGES_OLD") != nullptr;
    return old;
}

namespace {

enum class Tab { Lobbies, Melee, Arcade, Campaigns };

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

struct Geo {
    Px p;
    int W;
    Rect x(float x0, float y0, float x1, float y1) const { return p.r(x0, y0, x1, y1); }
    Rect right(float x0, float y0, float x1, float y1) const {
        const int shift = W - p(1538.0f);
        Rect r = p.r(x0, y0, x1, y1);
        r.x0 += shift;
        r.x1 += shift;
        return r;
    }
};

void container(Ui& ui, RetailGlue* rg, const Geo& g) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || !rg) return;
    Rect all = g.p.r(82.0f, 191.0f, 1455.0f, 720.0f);
    all.x1 += g.W - g.p(1538.0f);
    rg->paint_template_at("StandardBattlenetTemplates/BattlenetStandardContentContainerTemplate", to_ui(all), *out, ui.view_w(), ui.view_h(), "", ui::FrameLook{});
}

void empty_slot(Ui& ui, const Rect& r) {
    ui.fill(r, theme::Rgb{2, 10, 22}, 150);
    ui.edge(r, theme::Rgb{16, 40, 70}, 1.0f);
}

void details(Ui& ui, const Geo& g, const std::string& name, const std::string& sub, const std::string& info, const std::string& body,
             const IconAtlas::Icon* preview, bool bookmarks, bool lobby_teams) {
    const Px& p = g.p;
    int tab = int(ui.state().num["custom/info_tab"]);
    for (int t = 0; t < 2; ++t) {
        const Rect tr = g.right(857.0f + 120.0f * float(t), 206.0f, 977.0f + 118.0f * float(t), 231.0f);
        Opts to;
        to.hint = t == 0 ? "The map." : "The mod.";
        Ui::BareLook bl;
        if (ui.bare_button(std::string("custom/info_tab/") + (t == 0 ? "MAP" : "MOD"), tr, t == 0 ? "MAP" : "MOD", to, &bl)) tab = t;
        ui.fill(tr, t == tab ? theme::Rgb{58, 150, 230} : theme::Rgb{6, 28, 56});
        ui.text(tr, t == 0 ? "MAP" : "MOD", v2::kLabel, t == tab ? theme::Rgb{255, 255, 255} : v2::kTextBody, Align::Centre);
    }
    ui.state().num["custom/info_tab"] = tab;
    ui.text(g.right(856.0f, 238.0f, 1095.0f, 258.0f), name, v2::kBody, v2::kTextHi);
    ui.text(g.right(856.0f, 262.0f, 1095.0f, 278.0f), sub, v2::kSmall, v2::kTextBody);
    ui.text(g.right(856.0f, 284.0f, 1095.0f, 300.0f), info, v2::kSmall, v2::kTextMuted);
    if (!body.empty()) text_block(ui, g.right(856.0f, 312.0f, 1095.0f, 440.0f), body, v2::kSmall, v2::kTextMuted, p(14.0f));
    const Rect pv = g.right(1106.0f, 206.0f, 1442.0f, 457.0f);
    ui.fill(pv, theme::Rgb{0, 4, 10});
    ui.edge(pv, theme::Rgb{16, 40, 70}, 1.0f);
    if (preview) ui.image(pv.inset(p(2.0f)), preview, draw::Fit::Contain, "", 2.0f);
    if (lobby_teams) {
        ui.text(g.right(856.0f, 484.0f, 1100.0f, 506.0f), "LOBBY", v2::kLabel, v2::kTextHi);
        for (int t = 0; t < 4; ++t) {
            const float x0 = 857.0f + 145.0f * float(t);
            const Rect head = g.right(x0, 507.0f, x0 + 138.0f, 531.0f);
            ui.fill(head, theme::Rgb{4, 18, 34});
            ui.text(Rect{head.x0 + p(6.0f), head.y0, head.x1, head.y1}, "Team " + std::to_string(t + 1), v2::kSmall, v2::kTextHi);
            empty_slot(ui, g.right(x0, 531.0f, x0 + 138.0f, 707.0f));
        }
    }
    if (bookmarks) {
        ui.text(g.right(856.0f, 484.0f, 1100.0f, 506.0f), "BOOKMARKS", v2::kLabel, v2::kTextHi);
        ui.text(g.right(1240.0f, 486.0f, 1418.0f, 504.0f), "0 / 300 BOOKMARKS USED", v2::kSmall, v2::kTextMuted, Align::Right);
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 2; ++col) {
                const float x0 = 857.0f + 288.0f * float(col);
                const float y0 = 507.0f + 29.0f * float(row);
                empty_slot(ui, g.right(x0, y0, x0 + 285.0f, y0 + 26.0f));
            }
    }
}

}

namespace {

struct MapFilter {
    const std::string& search;
    int kind = 0, sort = 0;
    bool enabled = true;
};

struct MapDetails {
    std::string name, sub, info, body;
    const IconAtlas::Icon* preview = nullptr;
};

constexpr MapKind kKinds[] = {MapKind::Melee, MapKind::Ladder, MapKind::Custom, MapKind::Ums, MapKind::Arcade, MapKind::Campaign};

void page_head(Ui& ui, RetailGlue* rg, Tab tab) {
    static const char* title_key[4] = {"@UI/ScreenCustomGames/Lobbies/Title", "@UI/ScreenCustomGames/Melee/Title", "@UI/ScreenCustomGames/Arcade/Title",
                                       "@UI/ScreenCustomGames/CustomCampaigns/Title"};
    static const char* sub_key[4] = {"@UI/ScreenCustomGames/Lobbies/Subtitle", "@UI/ScreenCustomGames/Melee/Subtitle", "@UI/ScreenCustomGames/Arcade/Subtitle",
                                     "@UI/ScreenCustomGames/CustomCampaigns/Subtitle"};
    static const char* title_fb[4] = {"OPEN LOBBIES", "MELEE", "ARCADE", "CUSTOM CAMPAIGNS"};
    static const char* sub_fb[4] = {"Browse currently open game lobbies to join", "Create a new lobby on a Melee map", "Create a new lobby on an Arcade map",
                                    "Create a new lobby on a Custom Campaign map"};
    const int ti = int(tab);
    page_title(ui, rg, keyed(rg, title_key[ti], title_fb[ti]), keyed(rg, sub_key[ti], sub_fb[ti]));
}

void search_field(Ui& ui, const Geo& g, Tab tab, std::string& search, bool enabled_ui) {
    static const char* search_hint[4] = {"Filter All Open Lobbies", "Search All Melee Maps", "Search All Arcade Games", "Search All Custom Campaigns"};
    UiState& st = ui.state();
    const int ti = int(tab);
    Opts o;
    o.enabled = enabled_ui;
    o.hint = tab == Tab::Melee ? "Type to filter the maps by name." : "Needs the online service.";
    const float right = tab == Tab::Lobbies ? 648.0f : (tab == Tab::Campaigns ? 683.0f : (tab == Tab::Melee && !map_kinds_old() ? 385.0f : 532.0f));
    if (ui.text_field(std::string("custom/search") + std::to_string(ti), g.x(95.0f, 207.0f, right, 231.0f), search, 40, search_hint[ti], o)) st.scroll_px["custom/maps"] = 0;
}

int kind_field(Ui& ui, ShellCtx& ctx, const Geo& g, bool enabled_ui) {
    UiState& st = ui.state();
    std::vector<std::string> names = {"All kinds"};
    for (const MapKind k : kKinds) names.push_back(map_kind_label(k));
    Opts o;
    o.enabled = enabled_ui;
    o.hint = "Show one kind of map. The first use reads the maps, so the list fills up over a moment.";
    int kind = std::clamp(st.num["custom/kind"], 0, int(names.size()) - 1);
    if (ui.dropdown("custom/kind", g.x(396.0f, 207.0f, 534.0f, 231.0f), names, kind, o)) {
        st.num["custom/kind"] = kind;
        st.scroll_px["custom/maps"] = 0;
    }
    if (kind > 0 && ui.input()) ctx.warm_map_kinds(1);
    return kind;
}

int order_field(Ui& ui, const Geo& g, bool enabled_ui) {
    UiState& st = ui.state();
    int sort = int(st.num["custom/sort"]);
    Opts o;
    o.hint = "Every listed map plays in the current expansion.";
    int exp = 0;
    ui.dropdown("custom/expansion", g.x(545.0f, 207.0f, 683.0f, 231.0f), {"Legacy of the Void"}, exp, o);
    Opts so;
    so.enabled = enabled_ui;
    so.hint = "Order of the list.";
    if (ui.dropdown("custom/sort", g.x(694.0f, 207.0f, 831.0f, 231.0f), {"Top Played", "Name"}, sort, so)) st.num["custom/sort"] = sort;
    return sort;
}

void online_fields(Ui& ui, const Geo& g, Tab tab) {
    Opts o;
    o.hint = "Needs the online service.";
    int v = 0;
    if (tab == Tab::Lobbies) {
        ui.dropdown("custom/type", g.x(657.0f, 207.0f, 795.0f, 231.0f), {"All"}, v, o);
        ui.button("custom/refresh", g.x(807.0f, 207.0f, 832.0f, 231.0f), "", ButtonKind::Normal, o);
    } else if (tab == Tab::Arcade) {
        ui.dropdown("custom/genre", g.x(545.0f, 207.0f, 683.0f, 231.0f), {"All Genres"}, v, o);
        ui.dropdown("custom/sort", g.x(694.0f, 207.0f, 831.0f, 231.0f), {"Top Played"}, v, o);
    } else {
        ui.dropdown("custom/sort", g.x(694.0f, 207.0f, 831.0f, 231.0f), {"Top Played"}, v, o);
    }
}

std::vector<int> listed_maps(ShellCtx& ctx, const MapFilter& f) {
    const std::vector<platform::MapEntry>& maps = ctx.maps();
    std::vector<int> order;
    const std::string needle = lower(f.search);
    for (std::size_t i = 0; i < maps.size(); ++i)
        if (!maps[i].path.empty() && (f.kind == 0 || (ctx.map_kind_known(int(i)) && ctx.map_kind(int(i)) == kKinds[f.kind - 1])) && (needle.empty() || lower(maps[i].name).find(needle) != std::string::npos)) order.push_back(int(i));
    if (f.sort == 1) std::sort(order.begin(), order.end(), [&maps](int a, int b) { return lower(maps[std::size_t(a)].name) < lower(maps[std::size_t(b)].name); });
    for (std::size_t i = 0; i < maps.size(); ++i)
        if (f.kind == 0 && maps[i].path.empty() && ctx.has_arena() && (needle.empty() || std::string("test arena (built-in)").find(needle) != std::string::npos)) order.push_back(int(i));
    return order;
}

void map_row(Ui& ui, ShellCtx& ctx, const Geo& g, const Rect& r, int mi, bool arena, const std::string& shown, bool chosen) {
    const Px& p = g.p;
    const int starts = ctx.map_start_count(mi);
    ui.text(Rect{r.x0 + p(10.0f), r.y0, r.x0 + p(48.0f), r.y1}, std::to_string(starts), v2::kSmall, v2::kTextHi, Align::Centre);
    ui.text(Rect{r.x0 + p(50.0f), r.y0, r.x0 + p(590.0f), r.y1}, arena ? shown : ctx.map_display_name(mi), v2::kSmall, chosen ? v2::kTextHi : v2::kTextBody);
    ui.text(Rect{r.x0 + p(598.0f), r.y0, r.x1 - p(6.0f), r.y1}, arena ? std::string("Built in") : ctx.map_doc_info(mi, "Author"), v2::kSmall,
            v2::kTextMuted);
}

void map_list(Ui& ui, ShellCtx& ctx, const Geo& g, const MapFilter& f, bool lobby_open, int& selected) {
    const Px& p = g.p;
    const std::vector<platform::MapEntry>& maps = ctx.maps();
    if (ui.input()) ctx.warm_map_thumbs(1);
    const std::vector<int> order = listed_maps(ctx, f);
    ui.text(g.x(145.0f, 252.0f, 400.0f, 270.0f), "MAP", v2::kLabel, v2::kTextHi);
    ui.text(g.x(693.0f, 252.0f, 820.0f, 270.0f), "AUTHOR", v2::kLabel, v2::kTextHi);
    const Rect vp = g.x(95.0f, 278.0f, 827.0f, 713.0f);
    const int row_h = ui.touch_row(p(26.0f)), pitch = p(29.0f) + row_h - p(26.0f);
    const int filled = row_h == p(26.0f) ? 15 : (vp.h() + pitch - row_h) / pitch;
    int sel_row = -1;
    for (std::size_t i = 0; i < order.size(); ++i)
        if (order[i] == selected) sel_row = int(i);
    int moved = sel_row;
    const Ui::Range rgn = ui.list("custom/maps", vp, std::max(int(order.size()), filled), pitch, row_h, 1, moved);
    if (lobby_open) moved = sel_row;
    if (moved != sel_row && moved >= 0 && moved < int(order.size())) {
        sel_row = moved;
        ctx.select_map(order[std::size_t(moved)]);
        selected = ctx.selected_map();
    }
    for (int i = rgn.first; i < rgn.first + rgn.count; ++i) {
        const Rect r = ui.list_item_rect(i);
        if (i >= int(order.size())) {
            empty_slot(ui, r);
            continue;
        }
        const int mi = order[std::size_t(i)];
        const platform::MapEntry& e = maps[std::size_t(mi)];
        const bool arena = e.path.empty();
        const std::string shown = arena ? std::string("TEST ARENA (built-in)") : e.name;
        Opts o;
        o.enabled = f.enabled;
        o.hint = arena ? "The built-in flat arena: 72 x 72, no cliffs." : (e.casc ? "An installed map." : "A map from your maps folder.");
        if (ui.item(shown, r, i == sel_row, "", o)) {
            ctx.select_map(mi);
            selected = mi;
            sel_row = i;
            if (ui.double_clicked()) ctx.set_custom_lobby_open(true);
        }
        map_row(ui, ctx, g, r, mi, arena, shown, i == sel_row);
    }
    ui.list_end();
    ui.scrollbar("custom/maps", g.x(829.0f, 278.0f, 836.0f, 713.0f));
}

MapDetails map_details(ShellCtx& ctx, int selected) {
    const std::vector<platform::MapEntry>& maps = ctx.maps();
    MapDetails out;
    const platform::MapEntry& e = maps[std::size_t(selected)];
    out.name = e.path.empty() ? std::string("Test arena") : ctx.map_display_name(selected);
    out.sub = e.path.empty() ? std::string("Built in") : ctx.map_doc_info(selected, "Author");
    out.info = std::to_string(ctx.map_start_count(selected)) + " players | " + (map_kinds_old() || e.path.empty() ? "Melee" : map_kind_label(ctx.map_kind(selected)));
    out.body = ctx.map_doc_info(selected, "DescLong");
    if (out.body.empty()) out.body = ctx.map_doc_info(selected, "DescShort");
    out.preview = ctx.map_preview(selected);
    return out;
}

void lobby_list(Ui& ui, const Geo& g) {
    ui.text(g.x(96.0f, 252.0f, 300.0f, 270.0f), "MAP", v2::kLabel, v2::kTextHi);
    ui.text(g.x(364.0f, 252.0f, 560.0f, 270.0f), "LOBBY", v2::kLabel, v2::kTextHi);
    ui.text(g.x(573.0f, 252.0f, 660.0f, 270.0f), "MODE", v2::kLabel, v2::kTextHi);
    ui.text(g.x(710.0f, 252.0f, 820.0f, 270.0f), "HOST", v2::kLabel, v2::kTextHi);
    for (int row = 0; row < 15; ++row) empty_slot(ui, g.x(95.0f, 278.0f + 29.0f * float(row), 827.0f, 304.0f + 29.0f * float(row)));
    ui.text(g.x(95.0f, 440.0f, 827.0f, 470.0f), "Not connected", v2::kBody, v2::kTextMuted, Align::Centre);
}

void game_tiles(Ui& ui, const Geo& g) {
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 5; ++col) {
            const float x0 = 95.0f + 148.0f * float(col);
            const float y0 = 257.0f + 153.0f * float(row);
            empty_slot(ui, g.x(x0, y0, x0 + 140.0f, y0 + 150.0f));
        }
    ui.text(g.x(95.0f, 440.0f, 827.0f, 470.0f), "Not connected", v2::kBody, v2::kTextMuted, Align::Centre);
}

void melee_buttons(Ui& ui, ShellCtx& ctx, const Geo& g, bool enabled_ui, bool have_sel) {
    Opts mi;
    mi.enabled = enabled_ui && have_sel;
    mi.trigger = "MapInfoButton";
    mi.hint = "Details of the selected map.";
    mi.why_disabled = "Pick a map first.";
    Opts c;
    c.enabled = enabled_ui && have_sel;
    c.hint = "Open a lobby on the selected map.";
    c.why_disabled = "Pick a map first.";
    if (ui.button("custom/create_lobby", g.x(82.0f, 740.0f, 284.0f, 782.0f), "CREATE LOBBY", ButtonKind::Primary, c) && c.enabled) ctx.set_custom_lobby_open(true);
    Opts m;
    m.enabled = false;
    m.why_disabled = "Mods are not part of this client yet.";
    ui.button("custom/create_mod", g.x(306.0f, 740.0f, 505.0f, 782.0f), "CREATE WITH MOD", ButtonKind::Normal, m);
    if (ui.button("custom/map_info", g.x(527.0f, 740.0f, 725.0f, 782.0f), "MAP INFO", ButtonKind::Normal, mi) && mi.enabled) ctx.router.follow("MapInfoButton");
    if (!map_kinds_old() && ctx.can_import_maps()) {
        Opts im;
        im.enabled = enabled_ui;
        im.hint = "Copy maps of other players from a folder into this client's own map folder.";
        if (ui.button("custom/import", g.x(747.0f, 740.0f, 845.0f, 782.0f), "IMPORT", ButtonKind::Normal, im) && im.enabled) ctx.import_maps();
    }
}

void lobby_buttons(Ui& ui, const Geo& g) {
    Opts j;
    j.enabled = false;
    j.why_disabled = "Needs the online service.";
    ui.button("custom/join", g.x(82.0f, 740.0f, 284.0f, 782.0f), "JOIN LOBBY", ButtonKind::Primary, j);
    Opts m = j;
    ui.button("custom/map_info", g.x(306.0f, 740.0f, 505.0f, 782.0f), "MAP INFO", ButtonKind::Normal, m);
}

void online_buttons(Ui& ui, const Geo& g, Tab tab) {
    Opts j;
    j.enabled = false;
    j.why_disabled = "Needs the online service.";
    ui.button("custom/create_lobby", g.x(82.0f, 740.0f, 262.0f, 782.0f), "CREATE LOBBY", ButtonKind::Primary, j);
    if (tab == Tab::Arcade) {
        ui.button("custom/auto_join", g.x(278.0f, 740.0f, 456.0f, 782.0f), "AUTO JOIN", ButtonKind::Normal, j);
        int v = 0;
        ui.dropdown("custom/auto_mode", g.x(471.0f, 740.0f, 650.0f, 782.0f), {"3V3"}, v, j);
        ui.button("custom/map_info", g.x(664.0f, 740.0f, 840.0f, 782.0f), "MAP INFO", ButtonKind::Normal, j);
    } else {
        int v = 0;
        ui.dropdown("custom/auto_mode", g.x(278.0f, 740.0f, 456.0f, 782.0f), {"Standard"}, v, j);
        ui.button("custom/map_info", g.x(471.0f, 740.0f, 650.0f, 782.0f), "MAP INFO", ButtonKind::Normal, j);
    }
}

bool custom_page(Ui& ui, ShellCtx& ctx, Tab tab) {
    chrome(ui, ctx, "CUSTOM", menu_chrome_flags(), "");
    RetailGlue* rg = ctx.retail();
    const Geo g{page_px(ui), int(ui.view_w())};
    UiState& st = ui.state();
    const bool lobby_open = tab == Tab::Melee && ctx.custom_lobby_open();

    page_head(ui, rg, tab);
    container(ui, rg, g);
    ui.fill(g.right(845.0f, 192.0f, 846.0f, 719.0f), theme::Rgb{10, 30, 56});

    std::string& search = st.str[std::string("custom/search") + std::to_string(int(tab))];
    const bool enabled_ui = !lobby_open;
    if (!lobby_open) st.num["custom/lobby_teams_for"] = 0;
    search_field(ui, g, tab, search, enabled_ui);
    MapFilter filter{search};
    filter.enabled = enabled_ui;
    if (tab == Tab::Melee && !map_kinds_old()) filter.kind = kind_field(ui, ctx, g, enabled_ui);
    if (tab == Tab::Melee) filter.sort = order_field(ui, g, enabled_ui);
    else online_fields(ui, g, tab);

    MapDetails shown;
    int selected = ctx.selected_map();
    bool have_sel = false;
    if (tab == Tab::Melee) {
        map_list(ui, ctx, g, filter, lobby_open, selected);
        have_sel = selected >= 0 && selected < int(ctx.maps().size());
        if (have_sel) shown = map_details(ctx, selected);
    } else if (tab == Tab::Lobbies) {
        lobby_list(ui, g);
    } else {
        game_tiles(ui, g);
    }
    details(ui, g, shown.name, shown.sub, shown.info, shown.body, shown.preview, tab != Tab::Lobbies, tab == Tab::Lobbies);

    if (tab == Tab::Melee) melee_buttons(ui, ctx, g, enabled_ui, have_sel);
    else if (tab == Tab::Lobbies) lobby_buttons(ui, g);
    else online_buttons(ui, g, tab);
    if (lobby_open) lobby_window(ui, ctx);
    toasts(ui, ctx);
    return true;
}

}

bool screen_custom_melee(Ui& ui, ShellCtx& ctx) { return custom_page(ui, ctx, Tab::Melee); }
bool screen_custom_lobbies(Ui& ui, ShellCtx& ctx) { return custom_page(ui, ctx, Tab::Lobbies); }
bool screen_custom_arcade(Ui& ui, ShellCtx& ctx) { return custom_page(ui, ctx, Tab::Arcade); }
bool screen_custom_campaigns(Ui& ui, ShellCtx& ctx) { return custom_page(ui, ctx, Tab::Campaigns); }

}
