#include "omc/app/graphics_locks.hpp"
#include "omc/app/shell_settings_touch.hpp"
#include "omc/app/shell_retail.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>

#include "omc/app/touch_controls.hpp"
#include "omc/app/ui_settings.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;
using omc::platform::ControlMode;
using omc::platform::TouchLayout;

FingerGrid FingerGrid::fit(Rect area, int row_h, int gap, int note_h) {
    FingerGrid g{area, row_h, gap, note_h, 1};
    g.per_page = std::max(1, (area.h() - note_h + gap) / std::max(1, row_h + gap));
    return g;
}

Rect FingerGrid::row(int slot, bool below_note) const {
    const int y = area.y0 + slot * (row_h + gap) + (below_note ? note_h : 0);
    return Rect{area.x0, y, area.x1, y + row_h};
}

Rect free_band(Rect area, const std::vector<Rect>& busy, int need) {
    std::vector<Rect> rows;
    for (const Rect& b : busy)
        if (!b.empty() && b.x1 > area.x0 && b.x0 < area.x1 && b.y1 > area.y0 && b.y0 < area.y1) rows.push_back(b);
    std::sort(rows.begin(), rows.end(), [](const Rect& a, const Rect& b) { return a.y0 < b.y0; });
    Rect out;
    int y = area.y0;
    for (const Rect& b : rows) {
        if (b.y0 - y >= need) out = Rect{area.x0, y, area.x1, y + need};
        y = std::max(y, b.y1);
    }
    if (area.y1 - y >= need) out = Rect{area.x0, y, area.x1, y + need};
    return out;
}

int finger_row_px(const Ui& ui) { return std::max(ui.px(64.0f / ui.zoom()), omc::platform::finger_px(float(ui.window().h()))); }

std::vector<std::string> touch_keys() { return {ShellSettings::kControlModeKey, ShellSettings::kTouchLayoutKey, ShellSettings::kTouchPickKey}; }

namespace {
constexpr int kMenuSizes[] = {100, 125, 150};

int touch_render_scale(int preset) {
    const std::vector<ShellSettings::Level>& levels = ShellSettings::render_scale_levels();
    const int want = preset == 0 ? 75 : 100;
    for (int i = 0; i < int(levels.size()); ++i)
        if (levels[std::size_t(i)].value == want) return i;
    return 0;
}
}

int touch_graphics_preset(const ShellSettings& settings) {
    const int p = graphics_preset(settings);
    return p >= 0 && settings.render_scale_level() == touch_render_scale(p) ? p : -1;
}

bool set_touch_graphics_preset(ShellSettings& settings, int preset) {
    const bool ok = set_graphics_preset(settings, preset);
    return settings.set_level(ShellSettings::kRenderScaleKey, ShellSettings::render_scale_levels(), touch_render_scale(preset)) && ok;
}

int menu_size_choice(const ShellSettings& settings) {
    if (!settings.has(kMenuSizeKey)) return 0;
    const int want = settings.get_int(kMenuSizeKey, kMenuSizes[0]);
    int best = 0;
    for (int i = 1; i < 3; ++i)
        if (std::abs(kMenuSizes[i] - want) < std::abs(kMenuSizes[best] - want)) best = i;
    return best + 1;
}

bool set_menu_size_choice(ShellSettings& settings, int choice) {
    return settings.set(kMenuSizeKey, choice <= 0 ? std::string() : std::to_string(kMenuSizes[std::min(choice, 3) - 1]));
}

namespace {

std::vector<std::string> names_of(const std::vector<ShellSettings::Level>& levels) {
    std::vector<std::string> out;
    for (const ShellSettings::Level& l : levels) out.push_back(l.name);
    return out;
}

struct TouchRow {
    std::string id, name, help;
    std::vector<std::string> items;
    int value = 0;
    std::function<bool(int)> pick;
    float level = 0.0f;
    std::string shown;
    std::function<bool(float)> slide;
    std::string note;
    std::function<std::string()> press;
    std::uint32_t locked = 0;
};

struct Tab {
    const char* name;
    std::vector<TouchRow> rows;
    std::vector<std::string> keys;
};

TouchRow choice(std::string id, std::string name, std::string help, std::vector<std::string> items, int value, std::function<bool(int)> pick) {
    TouchRow r;
    r.id = std::move(id);
    r.name = std::move(name);
    r.help = std::move(help);
    r.items = std::move(items);
    r.value = value;
    r.pick = std::move(pick);
    return r;
}

TouchRow slide(std::string id, std::string name, std::string help, float level, std::string shown, std::function<bool(float)> set) {
    TouchRow r;
    r.id = std::move(id);
    r.name = std::move(name);
    r.help = std::move(help);
    r.level = level;
    r.shown = std::move(shown);
    r.slide = std::move(set);
    return r;
}

TouchRow on_off(ShellSettings& st, const char* id, const char* name, const char* help, const char* key, bool on) {
    return choice(id, name, help, {"Off", "On"}, on ? 1 : 0, [&st, key](int v) { return st.set(key, v ? "1" : "0"); });
}

TouchRow levels(ShellSettings& st, const char* id, const char* name, const char* help, const char* key, const std::vector<ShellSettings::Level>& lv, int value) {
    return choice(id, name, help, names_of(lv), value, [&st, key, &lv](int v) { return st.set_level(key, lv, v); });
}

Tab controls_tab(ShellCtx& ctx) {
    ShellSettings& st = ctx.settings;
    Tab t{"Controls", {}, touch_keys()};
    t.rows.push_back(levels(st, "control_mode", "Control mode", "What gives the orders in a match.", ShellSettings::kControlModeKey, ShellSettings::control_mode_levels(),
                            int(st.control_mode())));
    if (st.control_mode() != ControlMode::Touch) return t;
    t.rows.push_back(levels(st, "touch_layout", "Touch layout", "What a finger does on the battlefield.", ShellSettings::kTouchLayoutKey, ShellSettings::touch_layout_levels(),
                            int(st.touch_layout())));
    t.rows.back().note = touch_layout_help(st.touch_layout());
    const int dp = st.touch_pick_dp();
    t.rows.push_back(slide("touch_pick", "Pick size", "How far from a unit a tap still finds it.", float(dp) / float(omc::platform::kTouchPickMax), std::to_string(dp) + " dp",
                           [&st, dp](float v) {
                               const int want = int(std::lround(v * float(omc::platform::kTouchPickMax)));
                               return want == dp || st.set_touch_pick_dp(want);
                           }));
    return t;
}

TouchRow graphics(ShellSettings& st, const char* id, const char* name, const char* help) {
    const std::vector<const char*> names = graphics_names(id);
    TouchRow r = choice(id, name, help, {names.begin(), names.end()}, graphics_level(st, id), [&st, id](int v) { return set_graphics_level(st, id, v); });
    r.locked = graphics_locks(id, graphics_level(st, "shaders"));
    return r;
}

TouchRow shadow_row(ShellSettings& st) {
    if (touch_shadow_row_old()) {
        TouchRow r = levels(st, "shadows", "Shadow quality", "Which models cast shadows.", ShellSettings::kShadowQualityKey, ShellSettings::shadow_quality_levels(), st.shadow_quality_level());
        if (graphics_locks("shadows", graphics_level(st, "shaders")) & 2u) r.locked = 3u;
        return r;
    }
    std::vector<std::string> names{"Off"};
    for (const char* name : graphics_names("shadows")) names.push_back(name);
    TouchRow r = choice("shadows", "Shadow quality", "Which models cast shadows.", names, shadow_choice(st), [&st](int v) { return set_shadow_choice(st, v); });
    r.locked = shadow_choice_locks(st);
    return r;
}

Tab gameplay_tab(ShellCtx& ctx) {
    ShellSettings& st = ctx.settings;
    Tab t{"Gameplay", {}, {ShellSettings::kGameSpeedKey, ShellSettings::kAiDifficultyKey, ShellSettings::kUnitStatusKey, ShellSettings::kHotkeyBadgesKey}};
    std::vector<std::string> speeds, tiers, bars;
    for (int i = 0; i < 5; ++i) speeds.push_back(ShellSettings::speed_name(GameClock::Speed(i)));
    for (int i = 1; i <= 7; ++i) tiers.push_back(ShellSettings::difficulty_name(i));
    for (const char* n : ShellSettings::unit_status_names()) bars.push_back(n);
    t.rows.push_back(choice("speed", "Game speed", "How fast a match runs.", speeds, int(st.game_speed()), [&st](int v) { return st.set(ShellSettings::kGameSpeedKey, std::to_string(v)); }));
    t.rows.push_back(choice("ai", "A.I. difficulty", "The computer's tier in the next match.", tiers, st.ai_difficulty() - 1,
                            [&st](int v) { return st.set(ShellSettings::kAiDifficultyKey, std::to_string(v + 1)); }));
    t.rows.push_back(choice("life_bars", "Unit life bars", "When the bars over units show.", bars, int(st.unit_status_mode()),
                            [&st](int v) { return st.set(ShellSettings::kUnitStatusKey, std::to_string(v)); }));
    if (!FlyerHelper::old()) {
        t.keys.push_back(ShellSettings::kFlyerHelperKey);
        t.rows.push_back(choice("flyer_helper", "Flyer helper", "When a flying unit shows its place on the ground.", {FlyerHelper::names().begin(), FlyerHelper::names().end()},
                                int(st.flyer_helper()), [&st](int v) { return st.set(ShellSettings::kFlyerHelperKey, std::to_string(v)); }));
    }
    t.rows.push_back(on_off(st, "badges", "Key badges on buttons", "Hotkey letters in the menus.", ShellSettings::kHotkeyBadgesKey, st.hotkey_badges()));
    return t;
}

Tab video_tab(ShellCtx& ctx) {
    ShellSettings& st = ctx.settings;
    Tab t{"Video",
          {},
          {kDisplayVsyncKey, ShellSettings::kBgMotionKey, kUiScaleKey, kMenuSizeKey, ShellSettings::kShadowQualityKey, ShellSettings::kShadowMapKey, ShellSettings::kTerrainQualityKey,
           ShellSettings::kDoodadDensityKey, ShellSettings::kRenderScaleKey, ShellSettings::kPortraitTextureKey, ShellSettings::kConsoleTextureKey, ShellSettings::kPortraitRateKey, ShellSettings::kFrameLimitKey}};
    for (const std::string& k : graphics_keys()) t.keys.push_back(k);
    const std::vector<const char*> presets = graphics_names("");
    t.rows.push_back(choice("preset", "Graphics quality", "Sets the detail rows below at once.", {presets.begin(), presets.end()}, touch_graphics_preset(st),
                            [&st](int v) { return set_touch_graphics_preset(st, v); }));
    const bool all = !render::graphics_rows_old();
    if (all) t.rows.push_back(graphics(st, "texture", "Texture quality", "Low and Medium leave out the largest pictures."));
    t.rows.push_back(graphics(st, "models", "Model quality", "Also sets the doodad density."));
    t.rows.push_back(graphics(st, "effects", "Effects quality", "How much detail effects show."));
    t.rows.push_back(graphics(st, "shaders", "Shader quality", all ? "How surfaces are lit. Models change with the next match." : "How surfaces are lit."));
    if (all) {
        t.rows.push_back(graphics(st, "lighting", "Lighting quality", "How many lamps shine at once."));
        t.rows.push_back(graphics(st, "post", "Post-processing", "Glow, colour and depth of field."));
        t.rows.push_back(graphics(st, "reflections", "Reflections", "Mirrored surroundings on surfaces."));
        t.rows.push_back(graphics(st, "ssao", "Indirect shadows", "Soft shade in corners."));
        t.rows.push_back(graphics(st, "portraits", "Unit portraits", "Off, a still picture or moving."));
        t.rows.push_back(graphics(st, "movies", "Movie quality", "Size and rate of films."));
    }
    t.rows.push_back(shadow_row(st));
    t.rows.push_back(levels(st, "shadow_map", "Shadow detail", "Less detail draws softer edges.", ShellSettings::kShadowMapKey, ShellSettings::shadow_map_levels(), st.shadow_map_level()));
    t.rows.push_back(levels(st, "terrain", "Terrain quality", "How the ground textures blend.", ShellSettings::kTerrainQualityKey, ShellSettings::terrain_quality_levels(), st.terrain_quality_level()));
    t.rows.push_back(levels(st, "doodads", "Doodad density", "Leaves out small decoration.", ShellSettings::kDoodadDensityKey, ShellSettings::doodad_density_levels(), st.doodad_density_level()));
    t.rows.push_back(levels(st, "render_scale", "Render resolution", "The scene's share of the screen size.", ShellSettings::kRenderScaleKey, ShellSettings::render_scale_levels(), st.render_scale_level()));
    t.rows.push_back(levels(st, "portrait_tex", "Portrait texture quality", "Smaller uses less memory.", ShellSettings::kPortraitTextureKey, ShellSettings::portrait_texture_levels(), st.portrait_texture_level()));
    t.rows.push_back(levels(st, "console_tex", "Console texture quality", "The frame around the command card.", ShellSettings::kConsoleTextureKey, ShellSettings::console_texture_levels(), st.console_texture_level()));
    t.rows.push_back(levels(st, "portrait_rate", "Portrait frame rate", "How often the portrait is drawn.", ShellSettings::kPortraitRateKey, ShellSettings::portrait_rate_levels(), st.portrait_rate_level()));
    if (all) t.rows.push_back(levels(st, "frame_limit", "Frame limit", "A hot phone is held at 30 until it cools.", ShellSettings::kFrameLimitKey, ShellSettings::frame_limit_levels(), st.frame_limit_level()));
    t.rows.push_back(choice("menu_size", "Menu size", "Size of the menus.", {"Automatic", "100 %", "125 %", "150 %"}, menu_size_choice(st),
                            [&st](int v) { return set_menu_size_choice(st, v); }));
    t.rows.push_back(slide("ui_scale", "UI scale", "Size of the interface in a match.", (st.ui_scale() - kUiScaleMin) / (kUiScaleMax - kUiScaleMin),
                           std::to_string(int(std::lround(st.ui_scale() * 100.0f))) + " %", [&st](float v) { return st.set_ui_scale(kUiScaleMin + v * (kUiScaleMax - kUiScaleMin)); }));
    t.rows.push_back(on_off(st, "bg_motion", "Background motion", "The moving lines behind the menus.", ShellSettings::kBgMotionKey, st.bg_motion()));
    t.rows.push_back(on_off(st, "vsync", "Vertical sync", "Waits for the screen refresh.", kDisplayVsyncKey, st.vsync()));
    return t;
}

Tab sound_tab(ShellCtx& ctx) {
    ShellSettings& st = ctx.settings;
    Tab t{"Sound", {}, {}};
    for (const ShellSettings::Bus& b : ShellSettings::buses()) {
        const float v = st.bus_gain(b);
        t.rows.push_back(slide(b.key, b.label, "Volume.", v, std::to_string(int(std::lround(v * 100.0f))) + " %", [&st, &b](float g) { return st.set_bus_gain(b, g); }));
        t.keys.push_back(b.key);
    }
    return t;
}

Tab data_tab(ShellCtx& ctx) {
    Tab t{"Game data", {}, {}};
    const auto folder = [&](const char* id, const char* name, const char* key, const char* unset, std::function<std::string()> press) {
        TouchRow r;
        r.id = id;
        r.name = name;
        r.help = ctx.settings.get(key);
        if (r.help.empty()) r.help = unset;
        r.press = std::move(press);
        t.rows.push_back(std::move(r));
    };
    if (ctx.has_game_folder_picker()) folder("game_folder", "Game folder", "install_root", "Not set", [&ctx] { return ctx.pick_game_folder(); });
    if (ctx.has_replays_folder_picker()) folder("replays_folder", "Replays folder", "replays_dir", "Beside the settings file", [&ctx] { return ctx.pick_replays_folder(); });
    return t;
}

void draw_row(Ui& ui, ShellCtx& ctx, const TouchRow& r, Rect at) {
    const int pad = ui.px(24.0f), split = at.x0 + at.w() * 32 / 100, mid = (at.y0 + at.y1) / 2;
    const Rect control{split, at.y0, at.x1 - (r.slide ? pad : 0), at.y1};
    ui.publish_region("settings/row/" + r.id, at, r.name);
    ui.fill(at, v2::kSurface1);
    ui.text(Rect{at.x0 + pad, at.y0, split - pad, mid + ui.px(6.0f)}, r.name, v2::kBody, v2::kTextHi);
    ui.text(Rect{at.x0 + pad, mid, split - pad, at.y1}, r.help, v2::kSmall, v2::kTextMuted);
    Opts o;
    o.hint = r.help;
    bool changed = false;
    if (r.press) {
        if (ui.button("set/" + r.id, Rect{at.x1 - at.w() / 4, at.y0, at.x1, at.y1}, "Change...", ButtonKind::Normal, o)) {
            const std::string said = r.press();
            if (!said.empty()) ctx.fx.toast(said, false);
        }
    } else if (r.slide) {
        float v = r.level;
        if (ui.slider("set/" + r.id, control, v, r.shown, o)) {
            settings_saved(ctx, r.slide(v));
            changed = true;
        }
    } else {
        int v = r.value;
        o.locked = r.locked;
        if (ui.segmented("set/" + r.id, control, r.items, v, o)) {
            settings_saved(ctx, r.pick(v));
            changed = true;
        }
    }
    if (changed) ctx.apply_settings();
}

}

bool control_mode_choice(Ui& ui, ShellCtx& ctx, Rect r) {
    static const bool row_old = std::getenv("OMC_CONTROL_MODE_ROW_OLD") != nullptr;
    const int split = r.x0 + r.w() * 32 / 100;
    ui.publish_region("settings/row/control_mode", r, "Control mode");
    int v = int(ctx.settings.control_mode());
    Opts o;
    o.hint = "What gives the orders in a match.";
    RetailGlue* rg = row_old ? nullptr : ctx.retail();
    if (rg) {
        const float k = RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH;
        static const bool low = std::getenv("OMC_CONTROL_MODE_LOW_OLD") != nullptr;
        const int finger = low ? 0 : std::min(r.h(), omc::platform::finger_px(float(ui.view_h())));
        const int h = std::max(int(std::lround(42.0f * k)), finger), y = (r.y0 + r.y1 - h) / 2;
        if (std::vector<std::uint8_t>* out = ui.canvas())
            rg->draw_label(*out, ui.view_w(), ui.view_h(), r.x0, y, split, y + h, "Control mode:", "@@OptionsLabelLeft", k, ui::FrameLook{}, 1.0f);
        const std::string prev = ui.pulldown_template();
        ui.set_pulldown_template("StandardTemplates/StandardPulldownTemplate");
        ui.set_drop_row(finger);
        const bool picked = ui.dropdown("set/control_mode", Rect{split, y, split + int(std::lround(245.0f * k)), y + h}, names_of(ShellSettings::control_mode_levels()), v, o);
        ui.set_drop_row(0);
        ui.set_pulldown_template(prev);
        if (!picked) return false;
    } else {
        ui.text(Rect{r.x0, r.y0, split, r.y1}, "Control mode", v2::kBody, v2::kTextHi);
        if (!ui.segmented("set/control_mode", Rect{split, r.y0, r.x1, r.y1}, names_of(ShellSettings::control_mode_levels()), v, o)) return false;
    }
    settings_saved(ctx, ctx.settings.set_control_mode(ControlMode(v)));
    ctx.apply_settings();
    return true;
}

bool settings_touch(Ui& ui, ShellCtx& ctx) {
    if (!omc::platform::touch_mode_on()) return false;
    const bool in_match = ctx.in_match();
    settings_opened(ctx);
    chrome(ui, ctx, "", kChromeBare | kChromeNoHint);
    UiState& st = ui.state();

    std::vector<Tab> tabs = {controls_tab(ctx), gameplay_tab(ctx), video_tab(ctx), sound_tab(ctx)};
    if (!in_match) tabs.push_back(data_tab(ctx));
    const bool hotkeys = ctx.router.edge_for("HotkeysButton") != nullptr;
    int& tab = st.num["settings/touch_tab"];
    int& page = st.num["settings/touch_page"];
    tab = std::clamp(tab, 0, int(tabs.size()) - 1);

    const int margin = ui.px(24.0f), gap = ui.px(8.0f), line_h = ui.px(36.0f), row_h = finger_row_px(ui);
    const Rect box{margin, margin, int(ui.view_w()) - margin, int(ui.view_h()) - margin};
    ui.publish_region("settings/touch", box, "SETTINGS");
    const auto cell = [&](int y, int i, int n) {
        return Rect{box.x0 + int(std::int64_t(box.w() + gap) * i / n), y, box.x0 + int(std::int64_t(box.w() + gap) * (i + 1) / n) - gap, y + row_h};
    };

    const int heads = int(tabs.size()) + (hotkeys ? 1 : 0);
    const int shown = tab;
    for (int i = 0; i < int(tabs.size()); ++i) {
        const Rect r = cell(box.y0, i, heads);
        if (ui.button(std::string("settings/tabs/") + tabs[std::size_t(i)].name, r, tabs[std::size_t(i)].name) && tab != i) {
            tab = i;
            page = 0;
        }
        if (i == shown) ui.edge(r, ui.accent(), 4.0f);
    }
    if (hotkeys) {
        Opts o;
        o.trigger = "HotkeysButton";
        if (ui.button("HotkeysButton", cell(box.y0, heads - 1, heads), "Hotkeys...", ButtonKind::Normal, o)) ctx.router.follow("HotkeysButton");
    }

    const Tab& t = tabs[std::size_t(shown)];
    const FingerGrid grid = FingerGrid::fit(Rect{box.x0, box.y0 + row_h + gap * 2, box.x1, box.y1 - row_h - gap * 2}, row_h, gap, line_h);
    const int rows = int(t.rows.size()), pages = grid.pages(rows);
    const int now = shown == tab ? std::clamp(page, 0, pages - 1) : 0;
    bool noted = false;
    for (int i = now * grid.per_page; i < std::min(rows, (now + 1) * grid.per_page); ++i) {
        const TouchRow& r = t.rows[std::size_t(i)];
        const Rect at = grid.row(i - now * grid.per_page, noted);
        draw_row(ui, ctx, r, at);
        if (r.note.empty()) continue;
        noted = true;
        const Rect n{at.x0 + ui.px(24.0f), at.y1, at.x1, at.y1 + line_h};
        ui.publish_region("settings/note/" + r.id, n, r.note);
        ui.text(n, r.note, v2::kSmall, v2::kTextBody);
    }

    const int foot = box.y1 - row_h;
    bool leave = false, cancel = false;
    if (!t.keys.empty()) {
        Opts o;
        o.hint = "Puts every row on this tab back to its default.";
        if (ui.button("settings/restore", cell(foot, 0, 6), "Restore defaults", ButtonKind::Normal, o)) {
            bool ok = true;
            for (const std::string& k : t.keys) ok = ctx.settings.set(k, "") && ok;
            settings_saved(ctx, ok);
            ctx.apply_settings();
        }
    }
    if (pages > 1) {
        Opts prev, next;
        prev.enabled = now > 0;
        next.enabled = now + 1 < pages;
        if (ui.button("settings/page/prev", cell(foot, 1, 6), "Previous", ButtonKind::Normal, prev)) page = now - 1;
        ui.text(cell(foot, 2, 6), std::to_string(now + 1) + " / " + std::to_string(pages), v2::kBody, v2::kTextBody, Align::Centre);
        if (ui.button("settings/page/next", cell(foot, 3, 6), "Next", ButtonKind::Normal, next)) page = now + 1;
    }
    {
        Opts o;
        o.hint = "Put back the values from when the options opened and close (Esc).";
        if (ui.button("settings/cancel", cell(foot, 4, 6), "Cancel", ButtonKind::Normal, o)) leave = cancel = true;
        o.hint = "Keep the changes and close (Enter).";
        if (ui.button("settings/ok", cell(foot, 5, 6), "OK", ButtonKind::Primary, o)) {
            leave = true;
            cancel = false;
        }
    }
    if (!leave && ui.escape_pending()) {
        ui.use_escape();
        leave = cancel = true;
    }
    if (leave) {
        tab = page = 0;
        st.num["settings/glue_open"] = 0;
        settings_leave(ctx, cancel);
    }
    toasts(ui, ctx);
    return true;
}

}
