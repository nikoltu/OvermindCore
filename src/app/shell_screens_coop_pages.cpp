#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

#include "omc/app/front_end.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/shell_screens.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;

bool coop_pages_old() { return std::getenv("OMC_COOP_PAGES_OLD") != nullptr || std::getenv("OMC_COOP_UI_OLD") != nullptr; }

namespace {

layout::R rp(float x, float y, float w, float h) {
    constexpr float k = 2136.0f / 1538.0f;
    return layout::R{x * k, (y - 31.0f) * k, w * k, h * k};
}

ui::Rect to_ui(const Rect& r) { return ui::Rect{float(r.x0), float(r.y0), float(r.w()), float(r.h())}; }

const theme::Rgb kEdge{22, 58, 108};
const theme::Rgb kPale{140, 200, 255};
const theme::Rgb kMuted{92, 118, 150};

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

void retail_label(Ui& ui, ShellCtx& ctx, const Rect& r, const std::string& text, const char* style, float scale = 1.0f) {
    RetailGlue* rg = ctx.retail();
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!rg || !out) return;
    rg->draw_label(*out, ui.view_w(), ui.view_h(), r.x0, r.y0, r.x1, r.y1, text, style, scale * RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH, ui::FrameLook{}, 1.0f);
}

const char* unit_race_word(char r) { return r == 'T' ? "terran" : r == 'Z' ? "zerg" : "protoss"; }

// "MarineACGluescreenDummy"-style unit names are shown by display name; their button icons follow btn-unit-<race>-<name>.dds.
std::string unit_icon_file(char race, const std::string& display) {
    std::string n;
    for (char c : display)
        if (std::isalnum(static_cast<unsigned char>(c))) n += char(std::tolower(static_cast<unsigned char>(c)));
    return std::string("btn-unit-") + unit_race_word(race) + "-" + n + ".dds";
}

}  // namespace

bool screen_coop_pages(Ui& ui, ShellCtx& ctx) {
    UiState& st = ui.state();
    if (!st.num.count("coop/mode")) st.num["coop/mode"] = 1;
    int& mode = st.num["coop/mode"];
    mode = std::max(0, std::min(2, mode));
    static const char* const kCutscenes[3] = {"Cutscenes/UI_Screens_AlliedCommander_Background.SC2Cutscene", "Cutscenes/UI_Screens_AlliedCommander_Mutators_Background.SC2Cutscene",
                                              "Cutscenes/UI_Screens_AlliedCommander_CustomMutators_Background.SC2Cutscene"};
    std::string& sel = st.str["coop/sel"];
    int& tab = st.num["coop/info_tab"];
    int& diff = st.num["coop/difficulty"];
    if (!st.num.count("coop/diff_primed")) {
        st.num["coop/diff_primed"] = 1;
        diff = 1;
    }
    CollectionCatalog& cc = ctx.collection();
    const std::vector<PageItem>& cmds = cc.pages(PageKind::Commanders);
    const bool free_only = collection_free_only();
    if (free_only) {
        const auto it = std::find_if(cmds.begin(), cmds.end(), [&](const PageItem& c) { return c.id == sel && c.owned; });
        if (it == cmds.end()) {
            const auto f = std::find_if(cmds.begin(), cmds.end(), [](const PageItem& c) { return c.owned; });
            sel = f == cmds.end() ? std::string() : f->id;
        }
    }
    if (sel.empty() && !cmds.empty() && !free_only) sel = cmds.front().id;
    const PageItem* cur = nullptr;
    for (const PageItem& c : cmds)
        if (c.id == sel) cur = &c;
    static const bool backdrop_old = std::getenv("OMC_COOP_BACKDROP_OLD") != nullptr;
    static const bool mode_light_old = std::getenv("OMC_COOP_MODE_LIGHT_OLD") != nullptr;
    static const char* const kModeFilter[3] = {"Standard", "Mutator", "CustomMutator"};
    const std::string with_commander = backdrop_old || !cur ? std::string() : coop_backdrop_path(cur->id, mode_light_old ? "Standard" : kModeFilter[mode]);
    const std::size_t bar = with_commander.find('|');
    ctx.fe.set_backdrop_cutscene(bar == std::string::npos ? std::string(kCutscenes[mode]) : std::string(kCutscenes[mode]) + with_commander.substr(bar));
    chrome(ui, ctx, "CO-OP", menu_chrome_flags());

    static const char* const kTitle[3] = {"Co-op Missions", "Weekly Mutation", "Custom Mutators"};
    static const char* const kSub[3] = {"Play cooperative objective based missions with an ally", "Play a new challenge on a weekly basis", "Create your own mutator challenges"};
    retail_label(ui, ctx, ui.at(rp(82, 146, 900, 32)), upper(kTitle[mode]), "BattlenetTitle");
    retail_label(ui, ctx, ui.at(rp(82, 178, 1000, 18)), kSub[mode], "BattlenetSubtitle");

    // Commander grid: ten per row, a level badge in the corner of each portrait.
    for (std::size_t i = 0; i <= cmds.size(); ++i) {
        const bool dice = i == cmds.size();
        const Rect r = ui.at(rp(82.0f + 57.4f * float(i % 10), 225.0f + 82.0f * float(i / 10), 52, 66));
        const std::string id = dice ? std::string("random") : cmds[i].id;
        Opts o;
        const bool locked = free_only && !dice && !cmds[i].owned;
        o.hint = dice ? "A random commander." : locked ? cmds[i].name + ". " + collection_unavailable_text() : cmds[i].name;
        o.enabled = !locked;
        Ui::BareLook bl;
        if (ui.bare_button("coop/commander:" + id, r, dice ? "Random" : cmds[i].name, o, &bl) && !dice && !locked) sel = id;
        ui.fill(r, theme::Rgb{6, 16, 36}, 255);
        ui.picture(r, dice ? tex(ctx, "sc2_ui_coop_icon_random.dds") : tex(ctx, cmds[i].icon), draw::Fit::Cover);
        const bool on = id == sel;
        ui.edge(r, on ? theme::Rgb{140, 215, 255} : bl.hover > 0.5f ? theme::Rgb{70, 140, 220} : kEdge, on ? 2.5f : 1.0f);
        if (locked) {
            ui.fill(r, theme::Rgb{4, 10, 24}, 170);
            ui.text(Rect{r.x0, r.y0 + ui.px(rp(0, 0, 0, 16).h), r.x1, r.y1}, "NOT", theme::Type{9, 0.0f}, kPale, Align::Centre);
            ui.text(Rect{r.x0, r.y0 + ui.px(rp(0, 0, 0, 29).h), r.x1, r.y1}, "AVAILABLE", theme::Type{9, 0.0f}, kPale, Align::Centre);
        } else if (!dice) ui.text(Rect{r.x0 + ui.px(rp(0, 0, 5, 0).w), r.y1 - ui.px(rp(0, 0, 0, 18).h), r.x1, r.y1}, "1", v2::kSmall, v2::kTextHi);
    }

    if (cur) {
        retail_label(ui, ctx, ui.at(rp(82, 402, 560, 46)), upper(cur->name), "BattlenetTitle", 1.9f);
        static const char* const kTabTpl[3] = {"StandardSmallButtonTemplates/StandardSmallTabButtonLeftTemplate", "StandardSmallButtonTemplates/StandardSmallTabButtonMiddleTemplate",
                                               "StandardSmallButtonTemplates/StandardSmallTabButtonRightTemplate"};
        static const char* const kTabs[3] = {"INFO", "UNITS", "UPGRADES"};
        static const float kTabX[3] = {82, 166, 253};
        static const float kTabW[3] = {90, 99, 133};
        for (int i = 0; i < 3; ++i)
            if (tab_button(ui, ctx, std::string("coop/tab/") + kTabs[i], kTabTpl[i], ui.at(rp(kTabX[i], 474, kTabW[i], 27)), kTabs[i], tab == i, "Show this part of the commander.")) tab = i;
        if (mode == 1) {
            Opts mo;
            mo.hint = "The weekly mutation.";
            mo.enabled = true;
            ui.button("coop/mutation", ui.at(rp(515, 474, 136, 27)), "MUTATION", ButtonKind::Normal, mo);
        }
        // Info card: the commander's picture and level at the left, the details at the right.
        const Rect card = ui.at(rp(82, 512, 570, 205));
        ui.fill(card, theme::Rgb{7, 18, 40}, 190);
        ui.edge(card, kEdge, 1.0f);
        const Rect left = ui.at(rp(83, 513, 167, 203));
        ui.fill(left, theme::Rgb{4, 10, 24}, 255);
        ui.picture(left, tex(ctx, std::string("sc2_ui_coop_detail_background_") + (mode == 1 ? std::string("mutation") : lower(cur->id == "Horner" ? "hanandhorner" : cur->id)) + ".dds"), draw::Fit::Cover);
        const int rd = ui.px(rp(0, 0, 112, 0).w);
        const Rect rr{left.x0 + (left.w() - rd) / 2, left.y0 + ui.px(rp(0, 0, 0, 26).h), left.x0 + (left.w() - rd) / 2 + rd, left.y0 + ui.px(rp(0, 0, 0, 26).h) + rd};
        ui.picture(rr, tex(ctx, "sc2_ui_coop_circularprogress_basic_base.dds"), draw::Fit::Contain);
        ui.text(rr, "1", theme::Type{54, 0.0f, theme::Face::HeaderExtended}, v2::kTextHi, Align::Centre);
        Opts co;
        co.hint = "Pick the commander's looks. Not part of this client yet.";
        co.enabled = false;
        ui.hotspot("coop/customize", ui.at(rp(94, 672, 144, 26)), "CUSTOMIZE", co);
        ui.fill(ui.at(rp(94, 672, 144, 26)), theme::Rgb{12, 28, 54}, 255);
        ui.edge(ui.at(rp(94, 672, 144, 26)), theme::Rgb{40, 100, 170}, 1.0f);
        ui.fill(ui.at(rp(94, 672, 28, 26)), theme::Rgb{230, 120, 20}, 255);
        ui.text(ui.at(rp(94, 672, 28, 26)), "0", v2::kSmall, v2::kTextHi, Align::Centre);
        ui.text(ui.at(rp(126, 672, 112, 26)), "CUSTOMIZE", v2::kSmall, v2::kTextHi, Align::Centre);
        const int tx = ui.at(rp(266, 0, 0, 0)).x0;
        if (tab == 0) {
            const std::string race = cur->race == 'T' ? "Terran" : cur->race == 'Z' ? "Zerg" : "Protoss";
            ui.text(Rect{tx, ui.at(rp(0, 524, 0, 22)).y0, card.x1, ui.at(rp(0, 546, 0, 0)).y0}, cur->sub.empty() ? race + " Commander" : cur->sub, v2::kH3, v2::kTextHi);
            std::vector<std::string> lines;
            if (!cur->info.empty()) {
                std::size_t p = 0;
                while ((p = cur->info.find("<li>", p)) != std::string::npos) {
                    const std::size_t e = cur->info.find("</li>", p);
                    if (e == std::string::npos) break;
                    lines.push_back(cur->info.substr(p + 4, e - p - 4));
                    p = e;
                }
            }
            if (lines.empty()) {
                std::string u;
                for (std::size_t i = 0; i < cur->units.size() && i < 4; ++i) u += (i ? ", " : "") + cur->units[i];
                if (!u.empty()) lines.push_back("Commands " + u);
                if (!cur->talents.empty()) lines.push_back(std::to_string(cur->talents.size()) + " talents unlock as the commander levels up");
            }
            for (std::size_t i = 0; i < lines.size() && i < 3; ++i) {
                const Rect lr = ui.at(rp(280, 556.0f + 16.0f * float(i), 360, 16));
                ui.fill(Rect{lr.x0 - ui.px(rp(0, 0, 10, 0).w), lr.y0 + lr.h() / 2 - 1, lr.x0 - ui.px(rp(0, 0, 6, 0).w), lr.y0 + lr.h() / 2 + 2}, theme::Rgb{70, 150, 230}, 255);
                ui.text(lr, lines[i], v2::kSmall, kPale);
            }
            Opts po;
            po.enabled = false;
            po.hint = "Previews are not part of this client yet.";
            ui.hotspot("coop/preview", ui.at(rp(266, 668, 180, 32)), "PLAY PREVIEW", po);
            {
                const Rect pc = ui.at(rp(266, 672, 28, 28));
                ring(ui, pc, theme::Rgb{70, 150, 230}, std::max(2, pc.w() / 12));
                const int cx = (pc.x0 + pc.x1) / 2 - pc.w() / 12, cy = (pc.y0 + pc.y1) / 2, h = pc.h() / 4;
                for (int y = -h; y <= h; ++y) ui.fill(Rect{cx - h / 2, cy + y, cx - h / 2 + (h - std::abs(y)) * 3 / 2 + 1, cy + y + 1}, v2::kTextHi, 255);
            }
            ui.text(ui.at(rp(302, 670, 180, 32)), "PLAY PREVIEW", v2::kLabel, v2::kTextHi);
        } else if (tab == 1) {
            for (std::size_t i = 0; i < cur->units.size() && i < 18; ++i) {
                const Rect r = ui.at(rp(262.0f + 65.0f * float(i % 6), 522.0f + 64.0f * float(i / 6), 58, 58));
                ui.fill(r, theme::Rgb{4, 12, 30}, 255);
                ui.picture(r, tex(ctx, unit_icon_file(cur->race, cur->units[i])), draw::Fit::Contain);
                ui.edge(r, kEdge, 1.0f);
                Opts o;
                o.hint = cur->units[i];
                ui.hotspot("coop/unit:" + std::to_string(i), r, cur->units[i], o);
            }
        } else {
            for (int i = 0; i < 15; ++i) {
                const Rect r = ui.at(rp(262.0f + 65.0f * float(i % 6), 522.0f + 64.0f * float(i / 6), 58, 58));
                ui.fill(r, i == 0 ? theme::Rgb{10, 30, 66} : theme::Rgb{4, 12, 30}, 255);
                ui.edge(r, i == 0 ? theme::Rgb{70, 150, 230} : kEdge, 1.0f);
                ui.text(Rect{r.x0 + ui.px(rp(0, 0, 5, 0).w), r.y1 - ui.px(rp(0, 0, 0, 18).h), r.x1, r.y1}, std::to_string(i + 1), v2::kSmall, i == 0 ? v2::kTextHi : kMuted);
                Opts o;
                o.hint = "Level " + std::to_string(i + 1) + ": unlocks as the commander levels up.";
                ui.hotspot("coop/talent:" + std::to_string(i), r, "Level " + std::to_string(i + 1), o);
            }
        }
    }

    // Bottom row. Playing needs the online service, so the buttons keep their look and answer with a short note.
    const auto inert = [&](const char* id, Rect r, const char* label, ButtonKind kind, bool enabled) {
        Opts o;
        o.enabled = enabled;
        o.hint = "Co-op play needs the online service.";
        if (ui.button(id, r, label, kind, o)) ctx.fx.toast("Co-op play needs the online service", false);
    };
    const auto bonus = [&](float cx, const char* text) { ui.text(ui.at(rp(cx - 80, 816, 160, 20)), text, v2::kSmall, v2::kTextHi, Align::Centre); };
    const std::vector<std::string> levels = {"CASUAL", "NORMAL", "HARD", "BRUTAL"};
    if (mode == 1) {
        inert("coop/play", ui.at(rp(84, 772, 178, 42)), "PLAY MUTATION", ButtonKind::Primary, true);
        inert("coop/lock", ui.at(rp(277, 772, 178, 42)), "LOCK & LOAD", ButtonKind::Normal, false);
        ui.dropdown("coop/difficulty", ui.at(rp(471, 772, 178, 42)), levels, diff);
        bonus(558, "BONUS XP 20%");
    } else if (mode == 0) {
        inert("coop/play", ui.at(rp(84, 772, 178, 42)), "READY", ButtonKind::Primary, true);
        inert("coop/random", ui.at(rp(277, 772, 178, 42)), "RANDOM MISSION", ButtonKind::Normal, true);
        ui.dropdown("coop/difficulty", ui.at(rp(471, 772, 178, 42)), levels, diff);
        bonus(366, "BONUS XP 25%");
        bonus(558, "BONUS XP 20%");
    } else {
        inert("coop/play", ui.at(rp(84, 772, 178, 42)), "READY", ButtonKind::Primary, false);
        if (!free_only) inert("coop/buy", ui.at(rp(277, 772, 178, 42)), "PURCHASE", ButtonKind::Normal, true);
        inert("coop/random", ui.at(rp(471, 772, 178, 42)), "RANDOM MISSION", ButtonKind::Normal, true);
        ui.dropdown("coop/difficulty", ui.at(rp(663, 772, 178, 42)), levels, diff);
        bonus(558, "BONUS XP 25%");
        bonus(750, "BONUS XP 20%");
    }
    toasts(ui, ctx);
    return true;
}

}  // namespace omc::app::shell
