#include "omc/app/setting_trouble.hpp"
#include "omc/app/graphics_locks.hpp"
#include "omc/app/shell_settings_parts.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>

#include "omc/app/perf_overlay.hpp"
#include "omc/app/player_variables.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/shell_settings_touch.hpp"
#include "omc/app/ui_settings.hpp"
#include "omc/platform/display_control.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/gpu_name.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;
namespace L = layout::s60_settings;

namespace settings_ui {

const char* const kTabNames[kTabCount] = {"Gameplay", "Video", "Audio", "Performance", "Game data"};

std::vector<std::string> names_of(const std::vector<ShellSettings::Level>& levels) {
    std::vector<std::string> out;
    for (const ShellSettings::Level& l : levels) out.push_back(l.name);
    return out;
}

std::vector<std::string> wrap(const Ui& ui, const std::string& s, theme::Type role, int width) {
    std::vector<std::string> lines;
    std::string line, word;
    auto flush_word = [&]() {
        if (word.empty()) return;
        const std::string cand = line.empty() ? word : line + " " + word;
        if (!line.empty() && ui.text_width(cand, role) > width) {
            lines.push_back(line);
            line = word;
        } else {
            line = cand;
        }
        word.clear();
    };
    for (char c : s) {
        if (c == ' ') flush_word();
        else if (c == '\n') {
            flush_word();
            lines.push_back(line);
            line.clear();
        } else {
            word.push_back(c);
        }
    }
    flush_word();
    if (!line.empty()) lines.push_back(line);
    return lines;
}

void saved(ShellCtx& ctx, bool ok) {
    if (!ok) ctx.fx.toast(setting_trouble(), true);
}

void gameplay(Page& p, bool client_only) {
    ShellCtx& ctx = p.ctx;
    Ui& ui = p.ui;
    if (!client_only || !options_controls_old()) {
        const Rect c = p.row({"speed", "Game speed", "How fast a match runs. Ladder melee runs at Faster; the + and - keys change it in a match.",
                              "Faster", "Next match, at once in a match"});
        int v = int(ctx.settings.game_speed());
        Opts o;
        o.hint = "How fast a match runs.";
        if (ui.segmented("set/speed", c, {"Slower", "Slow", "Normal", "Fast", "Faster"}, v, o)) {
            saved(ctx, ctx.settings.set(ShellSettings::kGameSpeedKey, std::to_string(v)));
            p.changed("speed");
        }
    }
    {
        const Rect c = p.row({"ai", "A.I. difficulty", "The computer's tier: worker delay, actions a minute, when it retreats.", "Medium", "Next match"});
        int v = ctx.settings.ai_difficulty();
        Opts o;
        o.hint = "The computer's tier.";
        if (ui.stepper("set/ai", c, v, 1, 7, ShellSettings::difficulty_name(v), o)) {
            saved(ctx, ctx.settings.set(ShellSettings::kAiDifficultyKey, std::to_string(v)));
            p.changed("ai");
        }
    }
    if (!client_only) {
        const Rect c = p.row({"life_bars", "Unit life bars",
                              "When the bars over units show: Normal (Alt reveals them), Targeting, Selected, Damaged or Always.", "Normal", "At once"});
        int v = int(ctx.settings.unit_status_mode());
        std::vector<std::string> items;
        for (const char* n : ShellSettings::unit_status_names()) items.push_back(n);
        Opts o;
        o.hint = "When the bars over units show.";
        if (ui.dropdown("set/life_bars", c, items, v, o)) {
            saved(ctx, ctx.settings.set(ShellSettings::kUnitStatusKey, std::to_string(v)));
            p.changed("life_bars");
        }
    }
    {
        const Rect c = p.row({"badges", "Key badges on buttons", "Shows the hotkey letter on the menu buttons.", "On", "At once"});
        bool v = ctx.settings.hotkey_badges();
        Opts o;
        o.hint = "Shows the hotkey letter on the menu buttons.";
        if (ui.toggle("set/badges", Rect{c.x0, c.y0, c.x0 + ui.px(240.0f), c.y1}, v, o)) {
            saved(ctx, ctx.settings.set(ShellSettings::kHotkeyBadgesKey, v ? "1" : "0"));
            p.changed("badges");
        }
    }
    if (!client_only) {
        const RowInfo info{"control_mode", "Control mode", "What gives the orders in a match: keyboard and mouse, or touch.",
                           ShellSettings::control_mode_levels()[std::size_t(omc::platform::kDefaultControlMode)].name, "At once"};
        const Rect c = p.row(info);
        int v = int(ctx.settings.control_mode());
        Opts o;
        o.hint = info.help;
        if (ui.segmented("set/control_mode", c, names_of(ShellSettings::control_mode_levels()), v, o)) {
            saved(ctx, ctx.settings.set_control_mode(omc::platform::ControlMode(v)));
            p.changed("control_mode");
        }
    }
}

void video(Page& p) {
    ShellCtx& ctx = p.ctx;
    Ui& ui = p.ui;
    const Rect c = p.row({"bg_motion", "Background motion", "The slow moving lines behind the menus. Off draws a still background and costs less.",
                          "On", "At once"});
    bool v = ctx.settings.bg_motion();
    Opts o;
    o.hint = "The moving lines behind the menus.";
    if (ui.toggle("set/bg_motion", Rect{c.x0, c.y0, c.x0 + ui.px(240.0f), c.y1}, v, o)) {
        saved(ctx, ctx.settings.set(ShellSettings::kBgMotionKey, v ? "1" : "0"));
        p.changed("bg_motion");
    }
    static const bool scale_old = std::getenv("OMC_UI_SCALE_OLD") != nullptr;
    if (!scale_old) {
        const Rect cs = p.row({"ui_scale", "UI scale", "Size of the interface in a match, 75 % to 150 %. The shell screens keep their size.",
                               "100 %", "At once"});
        float f = (ctx.settings.ui_scale() - kUiScaleMin) / (kUiScaleMax - kUiScaleMin);
        const std::string text = std::to_string(int(std::lround(ctx.settings.ui_scale() * 100.0f))) + " %";
        Opts os;
        os.hint = "The size of the interface in a match.";
        if (ui.slider("set/ui_scale", cs, f, text, os)) {
            saved(ctx, ctx.settings.set_ui_scale(kUiScaleMin + f * (kUiScaleMax - kUiScaleMin)));
            p.changed("ui_scale");
        }
    }
}

void audio(Page& p) {
    ShellCtx& ctx = p.ctx;
    Ui& ui = p.ui;
    for (const ShellSettings::Bus& bus : ShellSettings::buses()) {
        const std::string id = bus.key;
        const Rect c = p.row({id, bus.label, std::string(bus.label) + " volume. Master scales every bus.", "100 %", "Next match, at once in a match"});
        float v = ctx.settings.bus_gain(bus);
        const std::string text = std::to_string(int(std::lround(v * 100.0f))) + " %";
        Opts o;
        o.hint = std::string(bus.label) + " volume.";
        if (ui.slider("set/" + id, c, v, text, o)) {
            saved(ctx, ctx.settings.set_bus_gain(bus, v));
            p.changed(id);
        }
    }
}

void performance(Page& p, bool client_only) {
    ShellCtx& ctx = p.ctx;
    Ui& ui = p.ui;
    struct Perf {
        const char* id;
        const char* name;
        const char* help;
        const char* key;
        const std::vector<ShellSettings::Level>& levels;
        int dflt;
        int value;
    };
    if (!client_only) {
        const ShellSettings::Preset& dp = ShellSettings::kPresets[ShellSettings::kDefaultPreset];
        const bool old = graphics_levels_old();
        std::vector<std::string> presets = ShellSettings::preset_names();
        if (!old) {
            const std::vector<const char*> levels = graphics_names("");
            presets.assign(levels.begin(), levels.end());
        }
        const Rect c = p.row({"preset", "Graphics quality",
                              old ? "Sets the five scene rows below at once. Ultra is the full look; High, Medium and Low trade detail for GPU time. "
                              "Change any row afterwards; no level is lit when the rows match no preset."
                                  : "Sets the detail of the scene, models, effects and shaders at once. Change any row afterwards; no level is lit when the rows match no preset.",
                              dp.name, "At once"});
        int v = old ? ctx.settings.quality_preset() : graphics_preset(ctx.settings);
        Opts o;
        o.hint = "Graphics quality";
        if (ui.segmented("set/preset", c, presets, v, o)) {
            saved(ctx, old ? ctx.settings.set_quality_preset(v) : set_graphics_preset(ctx.settings, v));
            p.changed("preset");
        }
    }
    const Perf perfs[] = {
        {"shadows", "Shadow quality",
         "Which models cast shadows. Units only skips the map's doodads, foliage and cliffs; Off skips the shadow pass. Saves GPU time on a phone.",
         ShellSettings::kShadowQualityKey, ShellSettings::shadow_quality_levels(), ShellSettings::kShadowQualityDefault,
         ctx.settings.shadow_quality_level()},
        {"shadow_map", "Shadow detail", "The size of the shadow map. 1024 and 512 draw softer, blockier shadow edges and cost less to draw and sample.",
         ShellSettings::kShadowMapKey, ShellSettings::shadow_map_levels(), ShellSettings::kShadowMapDefault, ctx.settings.shadow_map_level()},
        {"terrain", "Terrain quality",
         "How the ground textures blend. Medium blends at most three layers with less sharpening and filtering; Low blends two layers without "
         "surface relief. The largest GPU cost on integrated graphics.",
         ShellSettings::kTerrainQualityKey, ShellSettings::terrain_quality_levels(), ShellSettings::kTerrainQualityDefault,
         ctx.settings.terrain_quality_level()},
        {"doodads", "Doodad density",
         "Leaves out small decorative doodads: Medium the smallest, Low the small and mid-sized ones. Doodads that block paths or placement and "
         "doodads that cast light always stay.",
         ShellSettings::kDoodadDensityKey, ShellSettings::doodad_density_levels(), ShellSettings::kDoodadDensityDefault,
         ctx.settings.doodad_density_level()},
        {"render_scale", "Render resolution", "The 3D scene is drawn at this share of the screen size and scaled up; the HUD stays sharp. 75 % or 50 % saves GPU time.",
         ShellSettings::kRenderScaleKey, ShellSettings::render_scale_levels(), ShellSettings::kRenderScaleDefault,
         ctx.settings.render_scale_level()},
        {"portrait_tex", "Portrait texture quality",
         "The largest side of a texture on the talking portrait. 1024 or 512 uses less memory and uploads faster on a phone.",
         ShellSettings::kPortraitTextureKey, ShellSettings::portrait_texture_levels(), ShellSettings::kPortraitTextureDefault,
         ctx.settings.portrait_texture_level()},
        {"console_tex", "Console texture quality", "The console frame around the minimap, portrait and command card. Half draws it from half-size textures.",
         ShellSettings::kConsoleTextureKey, ShellSettings::console_texture_levels(), ShellSettings::kConsoleTextureDefault,
         ctx.settings.console_texture_level()},
        {"portrait_rate", "Portrait frame rate", "How often the talking portrait is drawn again. A lower rate frees the frame for the match.",
         ShellSettings::kPortraitRateKey, ShellSettings::portrait_rate_levels(), ShellSettings::kPortraitRateDefault,
         ctx.settings.portrait_rate_level()},
        {"frame_limit", "Frame limit", "The most pictures per second. Screen follows the monitor. A phone that runs hot is held at 30 until it has cooled down.",
         ShellSettings::kFrameLimitKey, ShellSettings::frame_limit_levels(), ShellSettings::kFrameLimitDefault, ctx.settings.frame_limit_level()},
    };
    for (const Perf& f : perfs) {
        if (client_only && (std::string(f.id) == "shadows" || std::string(f.id) == "terrain")) continue;
        if (render::graphics_rows_old() && std::string(f.id) == "frame_limit") continue;
        const Rect c = p.row({f.id, f.name, f.help, f.levels[std::size_t(f.dflt)].name, "At once"});
        int v = f.value;
        Opts o;
        o.hint = f.name;
        if (ui.segmented(std::string("set/") + f.id, c, names_of(f.levels), v, o)) {
            saved(ctx, ctx.settings.set_level(f.key, f.levels, v));
            p.changed(f.id);
        }
    }
    const Rect r = p.row_rect(int(p.rows.size()));
    ui.text(Rect{r.x0 + ui.px(kPad), r.y0, r.x1 - ui.px(kPad), r.y1}, "Lower these when a match stutters. Each change applies at once.", v2::kSmall,
            v2::kTextMuted);
}

void game_data(Page& p) {
    ShellCtx& ctx = p.ctx;
    Ui& ui = p.ui;
    const ShellCtx::GameData g = ctx.game_data();
    const std::string root = ctx.settings.get("install_root");
    const std::string maps = ctx.settings.get("maps_dir");
    const std::string replays = ctx.settings.get("replays_dir");
    const std::string build = g.version.empty() ? std::string("Unknown") : g.version + (g.verified ? "  -  verified" : "  -  unverified build");
    const RowInfo infos[] = {
        {"folder", "Game folder", "Where the client reads the game data from.", "Asked on the first start", "After restart"},
        {"build", "Game build", "The build of the game data in that folder.", "", ""},
        {"maps", "Maps folder", "A folder of your own maps; the install's maps are always listed.", "The game folder", "At once"},
        {"replays", "Replays folder", "Where the recordings of your matches are written.", "Beside the settings file", "At once"},
    };
    const std::string values[] = {root.empty() ? std::string("Not set") : root, build, maps.empty() ? std::string("The game folder") : maps,
                                  replays.empty() ? std::string("Beside the settings file") : replays};
    for (int i = 0; i < 4; ++i) {
        p.row(infos[i]);
        const Rect r = p.row_rect(i);
        const Rect v{r.x0 + ui.px(400.0f), r.y0, r.x1 - ui.px(kPad), r.y1};
        ui.text(v, values[i], v2::kBody, i == 1 && !g.verified ? v2::kWarn : v2::kTextBody, Align::Right);
    }
    if (ctx.router.edge_for("GameDataButton")) {
        const Rect r = p.row_rect(4);
        Opts o;
        o.trigger = "GameDataButton";
        o.hint = "Point the client at another game folder.";
        if (ui.button("GameDataButton", Rect{r.x0 + ui.px(kPad), r.y0, r.x0 + ui.px(kPad + 400.0f), r.y1}, "Change game folder", ButtonKind::Normal, o))
            ctx.router.follow("GameDataButton");
    }
}

bool overlay_widgets_old() {
    static const bool old = std::getenv("OMC_OVERLAY_WIDGETS_OLD") != nullptr;
    return old;
}

bool overlay_check(Ui& ui, RetailGlue& rg, Rect r, const std::string& id, const std::string& name, const std::string& hint, bool& v) {
    Opts o;
    o.hint = hint;
    Ui::BareLook bl;
    const bool hit = ui.bare_button(id, r, name, o, &bl);
    if (hit) v = !v;
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out) return hit;
    const float k = RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH;
    const ui::PaintImage box = rg.image(bl.hover > 0.5f || bl.focused ? "@@UI/StandardCheckBoxHover" : "@@UI/StandardCheckBox");
    ui::PaintTarget t;
    t.rgba = out;
    t.w = ui.view_w();
    t.h = ui.view_h();
    float right = float(r.x0);
    const float cy = float(r.y0 + r.y1) * 0.5f;
    if (box.ok()) {
        const float w = float(box.w) * k, h = float(box.h) * 0.5f * k;
        ui::blit_frame(t, r.x0, int(std::lround(cy - h * 0.5f)), int(std::lround(float(r.x0) + w)), int(std::lround(cy + h * 0.5f)), box, ui::SliceKind::Stretch, false, k,
                       255, 255, 255, 1.0f, false, 0, 2);
        const ui::PaintImage mark = rg.image("@@UI/StandardCheckBoxMark");
        if (v && mark.ok()) {
            const float mw = float(mark.w) * k, mh = float(mark.h) * k, cx = float(r.x0) + w * 0.5f;
            ui::blit_frame(t, int(std::lround(cx - mw * 0.5f)), int(std::lround(cy - mh * 0.5f)), int(std::lround(cx + mw * 0.5f)), int(std::lround(cy + mh * 0.5f)), mark,
                           ui::SliceKind::Stretch, false, k, 255, 255, 255, 1.0f, false);
        }
        right += w + 10.0f * k;
    }
    rg.draw_label(*out, t.w, t.h, int(right), r.y0, r.x1, r.y1, name, "@@OptionsLabelLeft", k, ui::FrameLook{}, 1.0f);
    return hit;
}

void overlay_page(Page& p) {
    ShellCtx& ctx = p.ctx;
    Ui& ui = p.ui;
    const auto get = [&ctx](const std::string& k) { return ctx.settings.get(k); };
    const auto cell = [&ui](int col, int line) {
        return ui.at(kRowX + kRowW * 0.5f * float(col) + 4.0f, kRowY + kRowPitch * float(line), kRowW * 0.5f - 8.0f, kRowH);
    };
    RetailGlue* rg = ctx.retail();
    const bool game = !overlay_widgets_old() && rg && rg->ready();
    const auto check = [&](int col, int line, const std::string& id, const std::string& name, const std::string& hint, bool& v) {
        const Rect r = cell(col, line);
        if (game) {
            ui.publish_region("settings/row/" + id, r, name);
            return overlay_check(ui, *rg, r, "set/" + id, name, hint, v);
        }
        ui.text(Rect{r.x0 + ui.px(kPad), r.y0, r.x1 - ui.px(210.0f), r.y1}, name, v2::kBody, v2::kTextHi);
        ui.fill(Rect{r.x0, r.y1 + ui.px(4.0f), r.x1, r.y1 + ui.px(4.0f) + p.line}, v2::kLine1);
        ui.publish_region("settings/row/" + id, r, name);
        Opts o;
        o.hint = hint;
        return ui.toggle("set/" + id, Rect{r.x1 - ui.px(200.0f), r.y0, r.x1 - ui.px(kPad), r.y1}, v, o);
    };
    bool on = ctx.settings.get_bool(kPerfOverlayKey, false);
    if (check(0, 0, "overlay", "Performance overlay", "Shows the values chosen below in the upper left corner.", on)) saved(ctx, ctx.settings.set(kPerfOverlayKey, on ? "1" : "0"));
    int at = 0;
    for (const PerfMetricInfo& m : perf_metrics()) {
        if (!m.available) continue;
        bool v = perf_metric_on(get, m);
        if (check(at % 2, 1 + at / 2, std::string("overlay_") + m.id, m.name, m.hint, v)) saved(ctx, ctx.settings.set(m.key, v ? "1" : "0"));
        ++at;
    }
    const Rect presets = cell(0, 1 + (at + 1) / 2);
    for (const bool all : {true, false}) {
        const int mid = (presets.x0 + presets.x1) / 2;
        const Rect r{all ? presets.x0 + ui.px(kPad) : mid + ui.px(8.0f), presets.y0, all ? mid - ui.px(8.0f) : presets.x1 - ui.px(kPad), presets.y1};
        Opts o;
        o.hint = all ? "Chooses every value." : "Chooses no value.";
        const char* id = all ? "set/overlay_all" : "set/overlay_none";
        bool picked = false;
        if (game) {
            Ui::BareLook bl;
            picked = ui.bare_button(id, r, all ? "All" : "None", o, &bl);
            ui::FrameLook lk;
            lk.hover = bl.focused ? 1.0f : bl.hover;
            lk.pressed = bl.pressed;
            if (std::vector<std::uint8_t>* out = ui.canvas())
                rg->paint_template_at("StandardTemplates/StandardButtonTemplate", ui::Rect{float(r.x0), float(r.y0), float(r.x1 - r.x0), float(r.y1 - r.y0)}, *out,
                                      ui.view_w(), ui.view_h(), all ? "All" : "None", lk);
        } else {
            picked = ui.button(id, r, all ? "All" : "None", ButtonKind::Normal, o);
        }
        if (picked) {
            bool ok = true;
            for (const PerfMetricInfo& m : perf_metrics())
                if (m.available) ok = ctx.settings.set(m.key, all ? "1" : "0") && ok;
            saved(ctx, ok);
        }
    }
}

std::vector<std::string> tab_keys(int tab) {
    switch (tab) {
        case kGameplay:
            return {ShellSettings::kGameSpeedKey, ShellSettings::kAiDifficultyKey, ShellSettings::kUnitStatusKey, ShellSettings::kHotkeyBadgesKey, ShellSettings::kControlModeKey};
        case kVideo: return {ShellSettings::kBgMotionKey, kUiScaleKey};
        case kAudio: {
            std::vector<std::string> k;
            for (const ShellSettings::Bus& b : ShellSettings::buses()) k.push_back(b.key);
            return k;
        }
        case kPerformance: {
            std::vector<std::string> k = {ShellSettings::kPortraitTextureKey, ShellSettings::kConsoleTextureKey, ShellSettings::kPortraitRateKey, ShellSettings::kShadowQualityKey,
                                          ShellSettings::kRenderScaleKey,     ShellSettings::kShadowMapKey,      ShellSettings::kTerrainQualityKey, ShellSettings::kDoodadDensityKey,
                                          ShellSettings::kFrameLimitKey};
            if (!graphics_levels_old())
                for (const std::string& g : gfx_keys()) k.push_back(g);
            return k;
        }
        default: return {};
    }
}

void help_pane(Ui& ui, const Page& p) {
    const Rect pane = ui.at(L::kHelpPane);
    ui.panel(pane, "Help");
    if (p.rows.empty()) return;
    const UiState& st = ui.state();
    const RowInfo* pick = nullptr;
    for (const std::string* probe : {&st.hot, &st.focus}) {
        for (const RowInfo& r : p.rows) {
            const std::string pre = "set/" + r.id;
            if (probe->compare(0, pre.size(), pre) == 0 && (probe->size() == pre.size() || (*probe)[pre.size()] == '/')) pick = &r;
            if (*probe == "settings/row/" + r.id) pick = &r;
        }
        if (pick) break;
    }
    if (!pick) {
        const auto it = st.str.find("settings/help");
        if (it != st.str.end())
            for (const RowInfo& r : p.rows)
                if (r.id == it->second) pick = &r;
    }
    if (!pick) pick = &p.rows.front();
    const int pad = ui.px(kPad);
    int y = pane.y0 + ui.px(64.0f);
    ui.text(Rect{pane.x0 + pad, y, pane.x1 - pad, y + ui.px(40.0f)}, pick->name, v2::kH3, v2::kTextHi);
    y += ui.px(56.0f);
    const int lh = ui.px(32.0f);
    for (const std::string& l : wrap(ui, pick->help, v2::kBody, pane.w() - pad * 2)) {
        ui.text(Rect{pane.x0 + pad, y, pane.x1 - pad, y + lh}, l, v2::kBody, v2::kTextBody);
        y += lh;
    }
    y += ui.px(24.0f);
    const int kw = ui.px(160.0f);
    if (!pick->dflt.empty()) {
        ui.text(Rect{pane.x0 + pad, y, pane.x0 + pad + kw, y + lh}, "DEFAULT", v2::kLabel, v2::kTextMuted);
        ui.text(Rect{pane.x0 + pad + kw, y, pane.x1 - pad, y + lh}, pick->dflt, v2::kBody, v2::kTextBody);
        y += lh + ui.px(8.0f);
    }
    if (!pick->applies.empty()) {
        ui.text(Rect{pane.x0 + pad, y, pane.x0 + pad + kw, y + lh}, "APPLIES", v2::kLabel, v2::kTextMuted);
        ui.text(Rect{pane.x0 + pad + kw, y, pane.x1 - pad, y + lh}, pick->applies, v2::kBody, v2::kTextBody);
    }
    ui.publish_region("settings/help", pane, pick->name);
}

std::vector<std::string> all_tab_keys() {
    std::vector<std::string> out;
    for (int t = 0; t < kTabCount; ++t)
        for (const std::string& k : tab_keys(t)) out.push_back(k);
    return out;
}

struct LevelRow {
    const char* id;
    const char* hint;
    const char* key;
    const std::vector<ShellSettings::Level>& (*levels)();
    int dflt;
};

const LevelRow kLevelRows[] = {
    {"shadows", "Shadow quality", ShellSettings::kShadowQualityKey, &ShellSettings::shadow_quality_levels, ShellSettings::kShadowQualityDefault},
    {"terrain", "Terrain quality", ShellSettings::kTerrainQualityKey, &ShellSettings::terrain_quality_levels, ShellSettings::kTerrainQualityDefault},
    {"render_scale", "Render resolution", ShellSettings::kRenderScaleKey, &ShellSettings::render_scale_levels, ShellSettings::kRenderScaleDefault},
    {"shadow_map", "Shadow detail", ShellSettings::kShadowMapKey, &ShellSettings::shadow_map_levels, ShellSettings::kShadowMapDefault},
    {"doodads", "Doodad density", ShellSettings::kDoodadDensityKey, &ShellSettings::doodad_density_levels, ShellSettings::kDoodadDensityDefault},
    {"portrait_tex", "Portrait texture quality", ShellSettings::kPortraitTextureKey, &ShellSettings::portrait_texture_levels, ShellSettings::kPortraitTextureDefault},
    {"console_tex", "Console texture quality", ShellSettings::kConsoleTextureKey, &ShellSettings::console_texture_levels, ShellSettings::kConsoleTextureDefault},
    {"portrait_rate", "Portrait frame rate", ShellSettings::kPortraitRateKey, &ShellSettings::portrait_rate_levels, ShellSettings::kPortraitRateDefault},
};

const LevelRow* level_row(const std::string& id) {
    for (const LevelRow& r : kLevelRows)
        if (id == r.id) return &r;
    return nullptr;
}

bool graphics_levels_old() {
    static const bool old = std::getenv("OMC_GRAPHICS_LEVELS_OLD") != nullptr;
    return old;
}

struct GfxRow {
    const char* id;
    const char* frame;
    const char* var;
    const char* hint;
    std::vector<const char*> refs;
    std::vector<const char*> plain;
};

enum GfxIndex { kGfxTexture, kGfxShaders, kGfxLighting, kGfxShadows, kGfxTerrain, kGfxReflections, kGfxEffects, kGfxPost, kGfxPhysics, kGfxModels, kGfxPortraits,
                kGfxMovies, kGfxSsao, kGfxRows };

const std::vector<const char*> kRefLmhu = {"@UI/GraphicsLevel/Low", "@UI/GraphicsLevel/Medium", "@UI/GraphicsLevel/High", "@UI/GraphicsLevel/Ultra"};
const std::vector<const char*> kPlainLmhu = {"Low", "Medium", "High", "Ultra"};

const std::vector<GfxRow>& gfx_rows() {
    static const std::vector<GfxRow> k = {
        {"texture", "TextureQualityPulldown", "GraphicsOptionTextureQuality[2]", "Texture quality", kRefLmhu, kPlainLmhu},
        {"shaders", "ShaderDetailPulldown", "GraphicsOptionShaderDetail", "Shader quality", kRefLmhu, kPlainLmhu},
        {"lighting", "LightingQualityPulldown", "GraphicsOptionLightingQuality", "Lighting quality", kRefLmhu, kPlainLmhu},
        {"shadows", "ShadowQualityPulldown", "GraphicsOptionShadowQuality", "Shadow quality", kRefLmhu, kPlainLmhu},
        {"terrain", "TerrainQualityPulldown", "GraphicsOptionTerrainQuality", "Terrain quality", kRefLmhu, kPlainLmhu},
        {"reflections", "ReflectionQualityPulldown", "GraphicsOptionReflections", "Reflections", {"@UI/Off", "@UI/On"}, {"Off", "On"}},
        {"effects", "EffectsQualityPulldown", "GraphicsOptionEffectsDetail", "Effects quality", kRefLmhu, kPlainLmhu},
        {"post", "PostProcessingQualityPulldown", "GraphicsOptionPostProcessing", "Post-processing quality", kRefLmhu, kPlainLmhu},
        {"physics", "PhysicsQualityPulldown", "GraphicsOptionPhysicsQuality", "Physics quality",
         {"@UI/GraphicsLevel/Low", "@UI/GraphicsLevel/Medium", "@UI/GraphicsLevel/High", "@UI/GraphicsLevel/Ultra", "@UI/GraphicsLevel/Extreme"},
         {"Low", "Medium", "High", "Ultra", "Extreme"}},
        {"models", "ModelPulldown", "GraphicsOptionModelQuality", "Model quality", {"@UI/GraphicsLevel/Low", "@UI/GraphicsLevel/Medium", "@UI/GraphicsLevel/High"},
         {"Low", "Medium", "High"}},
        {"portraits", "PortraitsPulldown", "GraphicsOptionPortraits", "Unit portraits", {"@UI/Off", "@UI/2D", "@UI/3D"}, {"Off", "2D", "3D"}},
        {"movies", "MoviesPulldown", "GraphicsOptionMovies", "Movie quality", {"@UI/Off", "@UI/GraphicsLevel/Low", "@UI/GraphicsLevel/Medium", "@UI/GraphicsLevel/High"},
         {"Off", "Low", "Medium", "High"}},
        {"ssao", "SSAOPulldown", "GraphicsOptionSSAO", "Indirect shadows", {"@UI/Off", "@UI/GraphicsLevel/Low", "@UI/GraphicsLevel/Medium", "@UI/GraphicsLevel/High"},
         {"Off", "Low", "Medium", "High"}},
    };
    return k;
}

constexpr int kGfxPresetCount = 5;
constexpr int kGfxDefaultPreset = 2;
const int kGfxPreset[kGfxRows][kGfxPresetCount] = {
    {0, 1, 2, 3, 3}, {0, 1, 2, 3, 3}, {0, 1, 2, 3, 3}, {0, 1, 2, 3, 3}, {0, 1, 2, 3, 3}, {0, 1, 1, 1, 1}, {0, 1, 2, 3, 3},
    {0, 1, 2, 3, 3}, {0, 1, 2, 3, 4}, {0, 1, 2, 2, 2}, {1, 1, 2, 2, 2}, {1, 2, 3, 3, 3}, {0, 0, 0, 0, 0}};

struct GfxDrive {
    int row;
    const char* key;
    const std::vector<ShellSettings::Level>& (*levels)();
    int to[5];
};

const std::vector<GfxDrive> kGfxDriveOld = {
    {kGfxLighting, ShellSettings::kShadowMapKey, &ShellSettings::shadow_map_levels, {2, 1, 0, 0, 0}},
    {kGfxShadows, ShellSettings::kShadowQualityKey, &ShellSettings::shadow_quality_levels, {2, 1, 0, 0, 0}},
    {kGfxTerrain, ShellSettings::kTerrainQualityKey, &ShellSettings::terrain_quality_levels, {2, 1, 0, 0, 0}},
    {kGfxModels, ShellSettings::kDoodadDensityKey, &ShellSettings::doodad_density_levels, {2, 1, 0, 0, 0}},
    {kGfxPortraits, ShellSettings::kPortraitTextureKey, &ShellSettings::portrait_texture_levels, {2, 1, 0, 0, 0}},
    {kGfxMovies, ShellSettings::kPortraitRateKey, &ShellSettings::portrait_rate_levels, {2, 2, 1, 0, 0}},
    {kGfxTexture, ShellSettings::kConsoleTextureKey, &ShellSettings::console_texture_levels, {1, 1, 0, 0, 0}},
};

const std::vector<GfxDrive> kGfxDriveRows = {
    {kGfxShadows, ShellSettings::kShadowQualityKey, &ShellSettings::shadow_quality_levels, {2, 1, 0, 0, 0}},
    {kGfxShadows, ShellSettings::kShadowMapKey, &ShellSettings::shadow_map_levels, {2, 1, 0, 0, 0}},
    {kGfxTerrain, ShellSettings::kTerrainQualityKey, &ShellSettings::terrain_quality_levels, {2, 1, 0, 0, 0}},
    {kGfxModels, ShellSettings::kDoodadDensityKey, &ShellSettings::doodad_density_levels, {2, 1, 0, 0, 0}},
    {kGfxPortraits, ShellSettings::kPortraitTextureKey, &ShellSettings::portrait_texture_levels, {2, 1, 0, 0, 0}},
    {kGfxPortraits, ShellSettings::kPortraitRateKey, &ShellSettings::portrait_rate_levels, {2, 2, 0, 0, 0}},
    {kGfxTexture, ShellSettings::kConsoleTextureKey, &ShellSettings::console_texture_levels, {1, 1, 0, 0, 0}},
};

const std::vector<GfxDrive>& gfx_drives() { return render::graphics_rows_old() ? kGfxDriveOld : kGfxDriveRows; }

bool gfx_row_available(int row) { return row != kGfxPhysics || render::graphics_rows_old(); }

const char* gfx_hint(const GfxRow& r) {
    if (render::graphics_rows_old() || std::string(r.id) != "shaders") return r.hint;
    return "Shader quality. The surfaces of models change with the next match.";
}

int gfx_preset_level(int row, int preset) { return graphics_allowed(gfx_rows()[std::size_t(row)].id, kGfxPreset[row][preset], kGfxPreset[kGfxShaders][preset]); }

bool gfx_drives_match(const ShellSettings& st, int p) {
    for (const GfxDrive& d : gfx_drives())
        if (st.has(d.key) && st.level(d.key, d.levels(), 0) != d.to[gfx_preset_level(d.row, p)]) return false;
    return true;
}

std::string gfx_key(const GfxRow& r) { return std::string("gfx.") + r.id; }

std::vector<std::string> gfx_keys() {
    std::vector<std::string> out;
    for (const GfxRow& r : gfx_rows()) out.push_back(gfx_key(r));
    return out;
}

int gfx_file_level(int row) {
    if (row == kGfxSsao && !render::graphics_rows_old()) return -1;
    return PlayerVariables::get_int(gfx_rows()[std::size_t(row)].var, -1);
}

bool shadows_off(const ShellSettings& st) {
    if (touch_shadow_row_old() || st.shadow_quality_level() != kNoShadows) return false;
    const std::string v = st.get("gfx.shadows");
    if (!v.empty()) return std::atoi(v.c_str()) != 0;
    return (gfx_file_level(kGfxShadows) >= 0 ? gfx_file_level(kGfxShadows) : kGfxPreset[kGfxShadows][kGfxDefaultPreset]) != 0;
}

int gfx_level(const ShellSettings& st, int row) {
    const GfxRow& r = gfx_rows()[std::size_t(row)];
    const int n = int(r.refs.size());
    if (row == kGfxShadows && shadows_off(st)) return 0;
    const std::string v = st.get(gfx_key(r));
    if (!v.empty()) return std::clamp(std::atoi(v.c_str()), 0, n - 1);
    const int x = gfx_file_level(row);
    if (x >= 0) return std::min(x, n - 1);
    return std::min(kGfxPreset[row][kGfxDefaultPreset], n - 1);
}

bool gfx_store(ShellSettings& st, int row, int level) {
    bool ok = st.set(gfx_key(gfx_rows()[std::size_t(row)]), std::to_string(level));
    for (const GfxDrive& d : gfx_drives())
        if (d.row == row) ok = st.set_level(d.key, d.levels(), d.to[std::min(level, 4)]) && ok;
    return ok;
}

int gfx_open(const ShellSettings& st, int row, int level) { return graphics_allowed(gfx_rows()[std::size_t(row)].id, level, gfx_level(st, kGfxShaders)); }

bool gfx_pull(ShellSettings& st) {
    bool ok = true;
    for (int row = 0; row < kGfxRows; ++row) {
        if (row == kGfxShadows && shadows_off(st)) continue;
        const int now = gfx_level(st, row), open = gfx_open(st, row, now);
        if (open == now) continue;
        const std::string key = gfx_key(gfx_rows()[std::size_t(row)]);
        if (!st.stored(key).empty()) {
            ok = gfx_store(st, row, open) && ok;
            continue;
        }
        st.set_default(key, std::to_string(open));
        for (const GfxDrive& d : gfx_drives())
            if (d.row == row) st.set_default(d.key, d.levels()[std::size_t(d.to[std::min(open, 4)])].token);
    }
    return ok;
}

bool gfx_set(ShellSettings& st, int row, int level) {
    level = std::clamp(level, 0, int(gfx_rows()[std::size_t(row)].refs.size()) - 1);
    const bool ok = gfx_store(st, row, row == kGfxShaders ? level : gfx_open(st, row, level));
    return row == kGfxShaders ? gfx_pull(st) && ok : ok;
}


int gfx_preset_of(const ShellSettings& st) {
    const bool old = render::graphics_rows_old();
    bool own = false;
    for (const std::string& k : gfx_keys()) own = own || !(old ? st.get(k) : st.stored(k)).empty();
    if (!old)
        for (const GfxDrive& d : gfx_drives()) own = own || !st.stored(d.key).empty();
    if (!own) {
        const int overall = PlayerVariables::get_int("GraphicsOptionOverallQualityVer7[21]", -1);
        if (overall >= 0) return std::min(overall, kGfxPresetCount);
    }
    for (int p = 0; p < kGfxPresetCount; ++p) {
        bool same = !shadows_off(st);
        for (int row = 0; row < kGfxRows && same; ++row) same = gfx_level(st, row) == std::min(gfx_preset_level(row, p), int(gfx_rows()[std::size_t(row)].refs.size()) - 1);
        if (same && (old || gfx_drives_match(st, p))) return p;
    }
    return kGfxPresetCount;
}

bool gfx_set_preset(ShellSettings& st, int p) {
    bool ok = true;
    for (int row = 0; row < kGfxRows; ++row) ok = gfx_set(st, row, std::min(gfx_preset_level(row, std::clamp(p, 0, kGfxPresetCount - 1)), int(gfx_rows()[std::size_t(row)].refs.size()) - 1)) && ok;
    return ok;
}

int gfx_recommended(const std::string& id) {
    static const std::map<std::string, int> m = [] {
        std::map<std::string, int> out;
        const char* env = std::getenv("OMC_GFX_RECOMMENDED");
        std::string s = env ? env : "";
        for (std::size_t at = 0; at < s.size();) {
            std::size_t end = s.find(',', at);
            if (end == std::string::npos) end = s.size();
            const std::string kv = s.substr(at, end - at);
            const std::size_t eq = kv.find('=');
            if (eq != std::string::npos) out[kv.substr(0, eq)] = std::atoi(kv.c_str() + eq + 1);
            at = end + 1;
        }
        return out;
    }();
    auto it = m.find(id);
    return it == m.end() ? -1 : it->second;
}

std::string gfx_name(RetailGlue& rg, const GfxRow& r, std::size_t i) {
    const std::string t = rg.text(r.refs[i]);
    return t.empty() ? std::string(r.plain[i]) : t;
}

std::vector<std::string> all_glue_keys() {
    std::vector<std::string> out = all_tab_keys();
    for (const std::string& k : gfx_keys()) out.push_back(k);
    out.push_back(kDisplayModeKey);
    for (const char* k : {kDisplayWidthKey, kDisplayHeightKey, kDisplayRefreshKey, kDisplayWindowWidthKey, kDisplayWindowHeightKey}) out.push_back(k);
    out.push_back(kDisplayVsyncKey);
    for (const std::string& k : perf_overlay_keys()) out.push_back(k);
    return out;
}

std::string size_text(const omc::platform::ScreenMode& m) { return std::to_string(m.w) + "x" + std::to_string(m.h); }

std::string rate_text(int mhz) { return mhz > 0 ? std::to_string((mhz + 500) / 1000) + " Hz" : std::string(); }

template <class Pull>
void screen_rows(ShellCtx& ctx, const omc::platform::DisplayInfo& info, int mode, const Pull& pull) {
    const bool full = mode == omc::platform::kDisplayExclusive;
    omc::platform::DisplayWish wish = ctx.display_wish();
    wish.mode = mode;
    const omc::platform::ScreenMode now = full && wish.screen.w > 0 ? omc::platform::fitting_mode(info, wish.screen) : info.desktop;
    int picked = 0;
    if (mode != omc::platform::kDisplayBorderless) {
        const std::vector<omc::platform::ScreenMode> sizes = full ? omc::platform::screen_sizes(info) : omc::platform::window_sizes(info);
        const omc::platform::ScreenMode cur = full ? omc::platform::ScreenMode{now.w, now.h, 0} : omc::platform::ScreenMode{info.client_w, info.client_h, 0};
        std::vector<std::string> names;
        for (const omc::platform::ScreenMode& m : sizes) names.push_back(size_text(m));
        const auto at = std::find(sizes.begin(), sizes.end(), cur);
        if (pull("resolution", names, at == sizes.end() ? 0 : int(at - sizes.begin()), std::string(full ? "Size of the picture on the monitor" : "Size of the window") + (render::graphics_rows_old() ? "" : ". To draw only the scene smaller: Performance, Render resolution"), !sizes.empty(),
                 false, picked)) {
            const omc::platform::ScreenMode& m = sizes[std::size_t(std::clamp(picked, 0, int(sizes.size()) - 1))];
            omc::platform::DisplayWish w = wish;
            if (full) w.screen = omc::platform::fitting_mode(info, {m.w, m.h, now.mhz});
            else w.window_w = m.w, w.window_h = m.h, ++w.window_pick;
            ctx.pick_display(w);
        }
    }
    const std::vector<int> rates = full ? omc::platform::screen_rates(info, now.w, now.h) : std::vector<int>{info.desktop.mhz};
    std::vector<std::string> names;
    for (const int r : rates) names.push_back(rate_text(r));
    const auto at = std::find(rates.begin(), rates.end(), now.mhz);
    if (pull("refresh", names, at == rates.end() ? 0 : int(at - rates.begin()), full ? "Pictures per second of the monitor" : "Set by the desktop; choose Fullscreen to change it",
             full && !rates.empty(), false, picked)) {
        omc::platform::DisplayWish w = wish;
        w.screen = {now.w, now.h, rates[std::size_t(std::clamp(picked, 0, int(rates.size()) - 1))]};
        ctx.pick_display(w);
    }
}

int gfx_display_mode(const ShellSettings& st) {
    if (st.has(kDisplayModeKey)) return st.display_mode();
    static const bool apply_old = std::getenv("OMC_DISPLAY_APPLY_OLD") != nullptr;
    if (!apply_old) return st.display_mode();
    const int v = PlayerVariables::get_int("displaymode", -1);
    return v >= 0 && v <= 2 ? v : st.display_mode();
}

std::vector<GameRow> graphics_rows(bool gfx_new) {
    std::vector<GameRow> kGraphicsRows = {{"GraphicsQualityPulldown", "preset"}, {"ShadowQualityPulldown", "shadows"}, {"TerrainQualityPulldown", "terrain"}};
    if (gfx_new) {
        kGraphicsRows = {{"GraphicsQualityPulldown", "preset"}, {"DisplayModePulldown", "display_mode"}, {"ResolutionPulldown", "resolution"}};
        for (const GfxRow& g : gfx_rows()) kGraphicsRows.push_back({g.frame, g.id});
    } else if (!options_sidebar_old())
        for (const GameRow& g : {GameRow{"ResolutionPulldown", "render_scale"}, GameRow{"LightingQualityPulldown", "shadow_map"}, GameRow{"ModelPulldown", "doodads"},
                                 GameRow{"PortraitsPulldown", "portrait_tex"}, GameRow{"MoviesPulldown", "portrait_rate"}, GameRow{"TextureQualityPulldown", "console_tex"}})
            kGraphicsRows.push_back(g);
    return kGraphicsRows;
}

struct GraphicsPage {
    Ui& ui;
    ShellCtx& ctx;
    RetailGlue* rg;
    const std::vector<GameRow>& kGraphicsRows;
    const std::map<std::string, Rect>& bound;
    bool changed = false;
    int picked = 0;

    bool pull(const std::string& id, std::vector<std::string> items, int cur, const std::string& hint, bool enabled, bool warn, int& picked, std::uint32_t locked = 0) const {
        auto it = bound.find(id);
        if (it == bound.end()) return false;
        Opts o;
        o.hint = hint;
        o.enabled = enabled;
        if (!enabled && !render::graphics_rows_old()) o.why_disabled = hint;
        o.warn = warn;
        o.locked = locked;
        int v = cur;
        if (warn) ui.publish_region("set/" + id + "/over", it->second, "Above the recommended level");
        const bool hit = ui.dropdown("set/" + id, it->second, items, v, o);
        picked = v;
        return hit;
    }

    std::vector<std::string> names(int row) const {
        std::vector<std::string> out;
        const GfxRow& r = gfx_rows()[std::size_t(row)];
        for (std::size_t i = 0; i < r.refs.size(); ++i) out.push_back(gfx_name(*rg, r, i));
        return out;
    }

    void preset_row() {
        const int pr = gfx_preset_of(ctx.settings);
        std::vector<std::string> items;
        const GfxRow& tmpl = gfx_rows()[kGfxPhysics];
        for (std::size_t i = 0; i < tmpl.refs.size(); ++i) items.push_back(gfx_name(*rg, tmpl, i));
        if (pr == kGfxPresetCount) {
            const std::string c = rg->text("@UI/Custom");
            items.push_back(c.empty() ? std::string("Custom") : c);
        }
        if (pull("preset", items, pr, "Graphics quality", true, false, picked) && picked < kGfxPresetCount) {
            saved(ctx, gfx_set_preset(ctx.settings, picked));
            changed = true;
        }
    }

    void display_rows() {
        const omc::platform::DisplayInfo screen = omc::platform::display_control().info();
        const bool screen_modes = !omc::platform::display_modes_old() && !screen.modes.empty();
        const int dm = gfx_display_mode(ctx.settings);
        const char* kTokens[] = {"windowed", "borderless", "exclusive"};
        const char* kRef[] = {"@UI/Windowed", "@UI/WindowedFullscreen", "@UI/Fullscreen"};
        const char* kPlain[] = {"Windowed", "Windowed (Fullscreen)", "Fullscreen"};
        std::vector<std::string> items;
        for (int i = 0; i < 3; ++i) {
            const std::string t = rg->text(kRef[i]);
            items.push_back(t.empty() ? std::string(kPlain[i]) : t);
        }
        if (pull("display_mode", items, dm, "Display mode", true, false, picked)) {
            if (screen_modes) {
                omc::platform::DisplayWish w = ctx.display_wish();
                w.mode = std::clamp(picked, 0, 2);
                ctx.pick_display(w);
            } else {
                saved(ctx, ctx.settings.set(kDisplayModeKey, kTokens[std::clamp(picked, 0, 2)]));
                changed = true;
            }
        }
        const bool windowed = dm == 0;
        const auto pull_row = [this](const std::string& id, std::vector<std::string> items, int cur, const std::string& hint, bool enabled, bool warn, int& picked) {
            return pull(id, std::move(items), cur, hint, enabled, warn, picked);
        };
        if (screen_modes) screen_rows(ctx, screen, dm, pull_row);
        int nw = PlayerVariables::get_int("width", 0), nh = PlayerVariables::get_int("height", 0);
        if (nw <= 0 || nh <= 0) {
            nw = int(ui.view_w());
            nh = int(ui.view_h());
        }
        if (!render::graphics_rows_old()) {
            if (screen_modes && dm != omc::platform::kDisplayBorderless) return;
            std::vector<std::string> shares;
            for (const ShellSettings::Level& lv : ShellSettings::render_scale_levels()) shares.push_back(size_text({nw * lv.value / 100 / 2 * 2, nh * lv.value / 100 / 2 * 2, 0}));
            if (pull("resolution", shares, ctx.settings.render_scale_level(), "Size the scene is drawn at; the interface stays sharp. Also under Performance, Render resolution", true, false, picked)) {
                saved(ctx, ctx.settings.set_level(ShellSettings::kRenderScaleKey, ShellSettings::render_scale_levels(), picked));
                changed = true;
            }
            return;
        }
        std::vector<std::string> sizes;
        if (windowed) {
            sizes.push_back(std::string());
        } else {
            for (const ShellSettings::Level& lv : ShellSettings::render_scale_levels())
                sizes.push_back(std::to_string(nw * lv.value / 100 / 2 * 2) + "x" + std::to_string(nh * lv.value / 100 / 2 * 2));
        }
        if ((!screen_modes || dm == omc::platform::kDisplayBorderless) && pull("resolution", sizes, windowed ? 0 : ctx.settings.render_scale_level(), "Resolution", !windowed, false, picked) && !windowed) {
            saved(ctx, ctx.settings.set_level(ShellSettings::kRenderScaleKey, ShellSettings::render_scale_levels(), picked));
            changed = true;
        }
    }

    void level_rows() {
        for (int row = 0; row < kGfxRows; ++row) {
            const GfxRow& r = gfx_rows()[std::size_t(row)];
            const int cur = gfx_level(ctx.settings, row);
            const int rec = gfx_recommended(r.id);
            const bool open = gfx_row_available(row);
            if (pull(r.id, names(row), cur, open ? gfx_hint(r) : "Not part of this client yet.", open, open && rec >= 0 && cur > rec, picked, graphics_locks(r.id, gfx_level(ctx.settings, kGfxShaders)))) {
                saved(ctx, gfx_set(ctx.settings, row, picked));
                changed = true;
            }
        }
    }

    void old_rows() {
        for (const GameRow& g : kGraphicsRows) {
            auto it = bound.find(g.id);
            if (it == bound.end()) continue;
            const std::string id = g.id;
            Opts o;
            const LevelRow* lr = level_row(id);
            o.hint = lr ? lr->hint : "Graphics quality";
            if (!lr) {
                int v = ctx.settings.quality_preset();
                if (ui.dropdown("set/preset", it->second, ShellSettings::preset_names(), v, o)) {
                    saved(ctx, ctx.settings.set_quality_preset(v));
                    changed = true;
                }
            } else {
                const std::vector<ShellSettings::Level>& lv = lr->levels();
                int v = ctx.settings.level(lr->key, lv, lr->dflt);
                if (ui.dropdown("set/" + id, it->second, names_of(lv), v, o)) {
                    saved(ctx, ctx.settings.set_level(lr->key, lv, v));
                    changed = true;
                }
            }
        }
    }
};

std::vector<std::string> graphics_page(Ui& ui, ShellCtx& ctx, RetailGlue& rg, const std::vector<GameRow>& rows, const std::map<std::string, Rect>& bound, bool gfx_new) {
    const std::string prev_tpl = ui.pulldown_template();
    ui.set_pulldown_template("StandardTemplates/StandardPulldownTemplate");
    GraphicsPage g{ui, ctx, &rg, rows, bound};
    if (gfx_new) {
        g.preset_row();
        g.display_rows();
        g.level_rows();
    } else {
        g.old_rows();
    }
    ui.set_pulldown_template(prev_tpl);
    std::vector<std::string> keys = {ShellSettings::kShadowQualityKey, ShellSettings::kTerrainQualityKey, ShellSettings::kShadowMapKey, ShellSettings::kDoodadDensityKey,
            ShellSettings::kRenderScaleKey};
    if (gfx_new) {
        for (const std::string& k : gfx_keys()) keys.push_back(k);
        keys.push_back(kDisplayModeKey);
    }
    if (!options_sidebar_old()) {
        keys.push_back(ShellSettings::kPortraitTextureKey);
        keys.push_back(ShellSettings::kConsoleTextureKey);
        keys.push_back(ShellSettings::kPortraitRateKey);
    }
    if (g.changed) ctx.apply_settings();
    return keys;
}


}

using namespace settings_ui;

namespace {

int graphics_row(const std::string& id) {
    for (int row = 0; row < kGfxRows; ++row)
        if (id == gfx_rows()[std::size_t(row)].id) return row;
    return -1;
}

}

std::vector<std::string> graphics_keys() { return gfx_keys(); }

std::vector<const char*> graphics_names(const std::string& id) {
    const int row = graphics_row(id);
    return gfx_rows()[std::size_t(row < 0 ? int(kGfxPhysics) : row)].plain;
}

int graphics_level(const ShellSettings& settings, const std::string& id) {
    const int row = graphics_row(id);
    return row < 0 ? -1 : gfx_level(settings, row);
}

bool set_graphics_level(ShellSettings& settings, const std::string& id, int level) {
    const int row = graphics_row(id);
    return row >= 0 && gfx_set(settings, row, level);
}

int shadow_choice(const ShellSettings& settings) { return shadows_off(settings) ? 0 : graphics_level(settings, "shadows") + 1; }

std::uint32_t shadow_choice_locks(const ShellSettings& settings) { return graphics_locks("shadows", graphics_level(settings, "shaders")) << 1; }

bool set_shadow_choice(ShellSettings& settings, int choice) {
    if (choice > 0) return set_graphics_level(settings, "shadows", choice - 1);
    return settings.set("gfx.shadows", "-1") && settings.set_level(ShellSettings::kShadowQualityKey, ShellSettings::shadow_quality_levels(), kNoShadows);
}

int graphics_preset(const ShellSettings& settings) {
    const int p = gfx_preset_of(settings);
    return p >= kGfxPresetCount || !gfx_drives_match(settings, p) ? -1 : p;
}

bool set_graphics_preset(ShellSettings& settings, int preset) { return gfx_set_preset(settings, preset); }

bool graphics_available(const std::string& id) {
    const int row = graphics_row(id);
    return row >= 0 && gfx_row_available(row);
}

std::string graphics_hint(const std::string& id) {
    const int row = graphics_row(id);
    return row < 0 ? std::string() : gfx_hint(gfx_rows()[std::size_t(row)]);
}

void settings_saved(ShellCtx& ctx, bool ok) {
    if (!ok) ctx.fx.toast(setting_trouble(), true);
}

void settings_opened(ShellCtx& ctx) {
    if (!ctx.settings.snapshot().open()) ctx.settings.snapshot().take(ctx.settings, settings_keys());
}

void settings_leave(ShellCtx& ctx, bool cancel) {
    if (cancel) {
        settings_saved(ctx, ctx.settings.snapshot().restore(ctx.settings));
        ctx.apply_settings();
    }
    ctx.settings.snapshot().close();
    ctx.router.cancel();
}

bool options_chrome_old() {
    static const bool old = std::getenv("OMC_OPTIONS_CHROME_OLD") != nullptr;
    return old;
}

bool options_glue_old() {
    static const bool old = std::getenv("OMC_OPTIONS_GLUE_OLD") != nullptr;
    return old;
}

constexpr int kFullTextureLevel = 2;

static bool first_level_defaults(ShellSettings& st) {
    const std::string kept = st.stored(ShellSettings::kFirstLevelKey);
    const std::size_t cut = kept.find(':');
    if (render::graphics_rows_old() || cut == std::string::npos) return false;
    const int preset = std::clamp(std::atoi(kept.c_str()), 0, kGfxPresetCount - 1);
    const std::size_t more = kept.find(':', cut + 1);
    const auto level_of = [&](int row) {
        const int level = gfx_preset_level(row, preset);
        return row == kGfxTexture && more != std::string::npos ? std::max(level, kFullTextureLevel) : level;
    };
    for (int row = 0; row < kGfxRows; ++row) st.set_default(gfx_key(gfx_rows()[std::size_t(row)]), std::to_string(level_of(row)));
    for (const GfxDrive& d : gfx_drives()) st.set_default(d.key, d.levels()[std::size_t(d.to[level_of(d.row)])].token);
    st.set_default(ShellSettings::kRenderScaleKey, kept.substr(cut + 1, more == std::string::npos ? more : more - cut - 1));
    return true;
}

int first_start_graphics(ShellSettings& st, const render::FirstLevel& pick) {
    if (render::graphics_rows_old() || st.stored(ShellSettings::kFirstLevelKey) != ShellSettings::kFirstLevelWaits) return -1;
    for (const std::string& k : gfx_keys())
        if (!st.stored(k).empty()) return -1;
    for (const LevelRow& r : kLevelRows)
        if (!st.stored(r.key).empty()) return -1;
    if (PlayerVariables::get_int("GraphicsOptionOverallQualityVer7[21]", -1) >= 0) return -1;
    for (int row = 0; row < kGfxRows; ++row)
        if (gfx_file_level(row) >= 0) return -1;
    if (!st.set(ShellSettings::kFirstLevelKey, std::to_string(pick.preset) + ":" + std::to_string(pick.scale_pct) + (pick.full_textures ? ":full" : ""))) return -1;
    return first_level_defaults(st) ? pick.preset : -1;
}

static void graphics_defaults(ShellSettings& st) {
    first_level_defaults(st);
    static const bool old = std::getenv("OMC_GFX_APPLY_OLD") != nullptr;
    if (old) return;
    if (!render::graphics_rows_old())
        for (int row = 0; row < kGfxRows; ++row) {
            const GfxRow& r = gfx_rows()[std::size_t(row)];
            const int level = gfx_file_level(row);
            if (level >= 0) st.set_default(gfx_key(r), std::to_string(std::min(level, int(r.refs.size()) - 1)));
        }
    for (const GfxDrive& d : gfx_drives()) {
        const GfxRow& r = gfx_rows()[std::size_t(d.row)];
        const int level = PlayerVariables::get_int(r.var, -1);
        if (level < 0) continue;
        const std::vector<ShellSettings::Level>& levels = d.levels();
        st.set_default(d.key, levels[std::size_t(d.to[std::min(std::min(level, int(r.refs.size()) - 1), 4)])].token);
    }
}

void apply_variables_graphics(ShellSettings& st) {
    graphics_defaults(st);
    gfx_pull(st);
}

bool screen_settings(Ui& ui, ShellCtx& ctx) {
    UiState& st = ui.state();
    if (st.num["settings/authored"]) return false;
    if (settings_touch(ui, ctx)) {
        if (ctx.retail()) {
            st.num["settings/tab"] = kTabInput;
            st.num["settings/glue_tab_set"] = 1;
        }
        return true;
    }
    if (!options_glue_old() && settings_glue(ui, ctx)) return true;
    const bool in_match = ctx.in_match();
    chrome(ui, ctx, "SETTINGS", kChromeBack | (in_match ? 0u : unsigned(kChromePlate)), "H Hotkeys   A Authored panels   ESC Back");
    ui.fluid({FluidSpan{L::kTabPage.x, L::kTabPage.x + L::kTabPage.w, 1.0f}});

    std::vector<std::string> names;
    const int tab_count = in_match ? kGameData : kTabCount;
    for (int i = 0; i < tab_count; ++i) names.push_back(kTabNames[i]);
    int& tab = st.num["settings/tab"];
    tab = std::max(0, std::min(tab_count - 1, tab));
    if (ui.tabs("settings/tabs", ui.at(L::kGameplay.x, L::kGameplay.y, L::kTabPage.w, L::kGameplay.h), names, tab)) st.str["settings/help"].clear();

    if (ctx.router.edge_for("HotkeysButton")) {
        Opts o;
        o.trigger = "HotkeysButton";
        o.hotkey = 'H';
        o.hint = "The hotkey editor.";
        if (ui.button("HotkeysButton", ui.at(L::kAuthoredPanels.x - 336.0f, L::kAuthoredPanels.y, L::kAuthoredPanels.w, L::kAuthoredPanels.h), "Hotkeys...",
                      ButtonKind::Ghost, o))
            ctx.router.follow("HotkeysButton");
    }
    {
        Opts o;
        o.hotkey = 'A';
        o.hint = "The install's own option panels, as the game draws them.";
        if (ui.button("settings/authored", ui.at(L::kAuthoredPanels), "Authored panels...", ButtonKind::Ghost, o)) {
            st.num["settings/authored"] = 1;
            return false;
        }
    }

    ui.panel(ui.at(L::kTabPage));
    Page page{ui, ctx, {}, std::max(1, ui.px(v2::kLineW))};
    switch (tab) {
        case kGameplay: gameplay(page); break;
        case kVideo: video(page); break;
        case kAudio: audio(page); break;
        case kPerformance: performance(page); break;
        default: game_data(page); break;
    }
    const std::vector<std::string> keys = tab_keys(tab);
    if (!keys.empty()) {
        Opts o;
        o.hint = "Puts every row on this tab back to its default.";
        if (ui.button("settings/restore", ui.at(L::kRestoreDefaults), "Restore defaults", ButtonKind::Normal, o)) {
            bool ok = true;
            for (const std::string& k : keys) ok = ctx.settings.set(k, "") && ok;
            saved(ctx, ok);
            ctx.apply_settings();
        }
    }
    help_pane(ui, page);
    toasts(ui, ctx);
    return true;
}

}
