#include "omc/app/shell_screens.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>

#include "omc/app/perf_overlay.hpp"
#include "omc/app/player_variables.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/shell_settings_touch.hpp"
#include "omc/app/ui_settings.hpp"
#include "omc/render/frame_prof.hpp"
#include "omc/render/gpu_name.hpp"

namespace omc::app::shell {

namespace v2 = theme::v2;
namespace L = layout::s60_settings;

namespace {

enum Tab { kGameplay, kVideo, kAudio, kPerformance, kGameData, kTabCount };
const char* const kTabNames[kTabCount] = {"Gameplay", "Video", "Audio", "Performance", "Game data"};

struct RowInfo {
    std::string id;
    std::string name;
    std::string help;
    std::string dflt;
    std::string applies;
};

constexpr float kRowX = 88.0f;
constexpr float kRowW = 1301.0f;
constexpr float kRowY = 232.0f;
constexpr float kRowPitch = 72.0f;
constexpr float kRowH = 64.0f;
constexpr float kControlW = 560.0f;
constexpr float kPad = 24.0f;
constexpr float kGlueControlW = 700.0f;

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

struct Page {
    Ui& ui;
    ShellCtx& ctx;
    std::vector<RowInfo> rows;
    int line = 1;
    float control_w = kControlW;

    Rect row_rect(int i) const { return ui.at(kRowX, kRowY + kRowPitch * float(i), kRowW, kRowH); }
    Rect control_rect(int i) const { return ui.at(kRowX + kRowW - control_w - kPad, kRowY + kRowPitch * float(i), control_w, kRowH); }

    Rect row(const RowInfo& info) {
        const int i = int(rows.size());
        rows.push_back(info);
        const Rect r = row_rect(i);
        const Rect c = control_rect(i);
        ui.text(Rect{r.x0 + ui.px(kPad), r.y0, c.x0 - ui.px(kPad), r.y1}, info.name, v2::kBody, v2::kTextHi);
        ui.fill(Rect{r.x0, r.y1 + ui.px(4.0f), r.x1, r.y1 + ui.px(4.0f) + line}, v2::kLine1);
        ui.publish_region("settings/row/" + info.id, r, info.name);
        return c;
    }

    void changed(const std::string& id) {
        ui.state().str["settings/help"] = id;
        ctx.apply_settings();
    }
};

bool options_controls_old();
bool options_labels_old();
bool graphics_levels_old();
std::vector<std::string> gfx_keys();

void saved(ShellCtx& ctx, bool ok) {
    if (!ok) ctx.fx.toast("Setting could not be saved", true);
}

void gameplay(Page& p, bool client_only = false) {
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

void performance(Page& p, bool client_only = false) {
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
    };
    for (const Perf& f : perfs) {
        if (client_only && (std::string(f.id) == "shadows" || std::string(f.id) == "terrain")) continue;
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

void overlay_page(Page& p) {
    ShellCtx& ctx = p.ctx;
    Ui& ui = p.ui;
    const auto get = [&ctx](const std::string& k) { return ctx.settings.get(k); };
    const auto cell = [&ui](int col, int line) {
        return ui.at(kRowX + kRowW * 0.5f * float(col) + 4.0f, kRowY + kRowPitch * float(line), kRowW * 0.5f - 8.0f, kRowH);
    };
    const auto check = [&](int col, int line, const std::string& id, const std::string& name, const std::string& hint, bool& v) {
        const Rect r = cell(col, line);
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
        if (ui.button(all ? "set/overlay_all" : "set/overlay_none", r, all ? "All" : "None", ButtonKind::Normal, o)) {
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
                                          ShellSettings::kRenderScaleKey,     ShellSettings::kShadowMapKey,      ShellSettings::kTerrainQualityKey, ShellSettings::kDoodadDensityKey};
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

struct GlueTab {
    const char* frame;
    const char* text;
    const char* fallback;
    int tab;
};

constexpr int kTabNone = -1;
constexpr int kTabHotkeys = -2;
constexpr int kTabClientPerf = 100;
constexpr int kTabClientGameplay = 101;
constexpr int kTabOverlay = 102;
constexpr int kTabInput = 110, kTabColor = 111, kTabSocial = 112, kTabLanguage = 113, kTabObserver = 114;

bool options_sidebar_old() {
    static const bool old = std::getenv("OMC_OPTIONS_SIDEBAR_OLD") != nullptr;
    return old;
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

bool options_pages_old() {
    static const bool old = std::getenv("OMC_OPTIONS_PAGES_OLD") != nullptr;
    return old;
}

const GlueTab kGlueTabs[] = {
    {"GraphicsButton", "@UI/Graphics_Control", "Graphics", kPerformance},
    {"SoundButton", "@UI/Sound_Control", "Sound", kAudio},
    {"VoiceButton", "@UI/Voice_Control", "Voice", kTabNone},
    {"InputButton", "@UI/Input_Control", "Input", kTabInput},
    {"GameplayButton", "@UI/Gameplay_Control", "Gameplay", kGameplay},
    {"ColorButton", "@UI/Color_Control", "Color", kTabColor},
    {"SocialButton", "@UI/Social_Control", "Social", kTabSocial},
    {"LanguageButton", "@UI/Language_Control", "Language", kTabLanguage},
    {"ObserverButton", "@UI/Observer_Control", "Observer", kTabObserver},
    {"PerfButton", "", "Performance", kTabClientPerf},
    {"MatchButton", "", "Match", kTabClientGameplay},
    {"ClientButton", "", "Game Data", kGameData},
    {"HotkeysButton", "@UI/OptionsDialog/Hotkeys_Control", "Hotkeys", kTabHotkeys},
};

const char* const kCollapsedTabsOld[] = {"SocialButton", "LanguageButton", "VideoButton", "StereoscopicButton", "ObserverButton"};
const char* const kCollapsedTabs[] = {"VoiceButton", "VideoButton", "StereoscopicButton"};

void glue_set_attr(core::XmlNode& n, const std::string& key, const std::string& value) {
    for (auto& kv : n.attrs)
        if (kv.first == key) {
            kv.second = value;
            return;
        }
    n.attrs.emplace_back(key, value);
}

bool options_fill_old() {
    static const bool old = std::getenv("OMC_OPTIONS_FILL_OLD") != nullptr;
    return old;
}

bool options_tabs_old() {
    static const bool old = std::getenv("OMC_OPTIONS_TABS_OLD") != nullptr;
    return old;
}

void options_edit(ui::Frame& root) {
    ui::Frame* panel = nullptr;
    for (ui::Frame& c : root.children)
        if (c.name == "OptionsPanel") panel = &c;
    if (!panel) return;
    std::vector<ui::Frame>& ch = panel->children;
    const auto at = [&ch](const std::string& n) {
        for (std::size_t i = 0; i < ch.size(); ++i)
            if (ch[i].name == n) return int(i);
        return -1;
    };
    const int color = at("ColorButton");
    if (color < 0 || at("ClientButton") >= 0) return;
    const bool tabs_old = options_tabs_old();
    const auto clone = [&ch](int after, const char* name, const char* prev, const char* text, int source) {
        ui::Frame b = ch[std::size_t(source)];
        b.name = name;
        for (core::XmlNode& p : b.props) {
            if (p.name == "Anchor" && (p.attr_or("side", "") == "Top" || p.attr_or("side", "") == "Left")) glue_set_attr(p, "relative", std::string("$parent/") + prev);
            if (p.name == "Text") glue_set_attr(p, "val", text);
        }
        ch.insert(ch.begin() + after + 1, std::move(b));
    };
    if (tabs_old) {
        clone(color, "PerfButton", "ColorButton", "Performance", color);
        clone(color + 1, "MatchButton", "PerfButton", "Match", color);
        clone(color + 2, "ClientButton", "MatchButton", "Game Data", color);
    } else {
        const int observer = at("ObserverButton");
        if (observer < 0) return;
        for (core::XmlNode& p : ch[std::size_t(observer)].props)
            if (p.name == "Anchor" && (p.attr_or("side", "") == "Top" || p.attr_or("side", "") == "Left")) glue_set_attr(p, "relative", "$parent/LanguageButton");
        clone(observer, "PerfButton", "ObserverButton", "Performance", color);
        clone(observer + 1, "MatchButton", "PerfButton", "Match", color);
        clone(observer + 2, "ClientButton", "MatchButton", "Game Data", color);
    }
    for (const char* n : tabs_old ? std::vector<const char*>(std::begin(kCollapsedTabsOld), std::end(kCollapsedTabsOld))
                                   : std::vector<const char*>(std::begin(kCollapsedTabs), std::end(kCollapsedTabs))) {
        const int i = at(n);
        if (i < 0) continue;
        bool has = false;
        for (core::XmlNode& p : ch[std::size_t(i)].props)
            if (p.name == "Visible") {
                glue_set_attr(p, "val", "false");
                has = true;
            }
        if (!has) ch[std::size_t(i)].props.push_back(core::XmlNode{"Visible", {{"val", "false"}}, {}, {}});
    }
}

bool gameplay_glue_old() {
    static const bool old = std::getenv("OMC_OPTIONS_GAMEPLAY_OLD") != nullptr;
    return old;
}

bool sound_glue_old() {
    static const bool old = std::getenv("OMC_OPTIONS_SOUND_OLD") != nullptr;
    return old;
}

bool options_clock_old() {
    static const bool old = std::getenv("OMC_OPTIONS_CLOCK_OLD") != nullptr;
    return old;
}

bool options_labels_old() {
    static const bool old = std::getenv("OMC_OPTIONS_LABELS_OLD") != nullptr;
    return old;
}

bool options_controls_old() {
    static const bool old = std::getenv("OMC_OPTIONS_CONTROLS_OLD") != nullptr;
    return old;
}

// What the game draws on a control this client has no setting for: the control stays on screen with its default
// value, switched off.
struct DormantText {
    const char* frame;
    const char* text;
};
const DormantText kDormantPulldowns[] = {
    {"DisplayModePulldown", "Windowed"}, {"GlueThemePulldown", "Planets"},      {"TextureQualityPulldown", "Ultra"},
    {"ShaderDetailPulldown", "Ultra"},   {"LightingQualityPulldown", "Ultra"},  {"ReflectionQualityPulldown", "On"},
    {"EffectsQualityPulldown", "Ultra"}, {"PostProcessingQualityPulldown", "Ultra"}, {"PhysicsQualityPulldown", "Extreme"},
    {"ModelPulldown", "High"},           {"PortraitsPulldown", "3D"},           {"MoviesPulldown", "High"},
    {"SSAOPulldown", "Off"},             {"AltSoundtrackPulldown", "Default"},  {"SoundMovementPulldown", "Move"},
    {"QualityPulldown", "High"},         {"SoundSpeakerModePulldown", "7.1"},   {"ControlGroupModePulldown", "Normal"},
    {"FlyerHelperPulldown", "Selected"},
    {"CursorConfinePulldown", "Smart"},  {"SpeechLocalePulldown", "English"}, {"TextLocalePulldown", "English"},   {"PreferredGameSitePulldown", "Best Match"},
    {"ObserverInterfacePulldown", "Default"}, {"ReplayInterfacePulldown", "Default"}, {"OverrideColorSelfMinimapPulldown", "      Default"}, {"OverrideColorSelfPulldown", "      Default"},
    {"OverrideColorAllyPulldown", "      Default"}, {"OverrideColorHostilePulldown", "      Default"}, {"OverrideColorNeutralPulldown", "      Default"},
    {"OverrideColorBlindSelfMinimapPulldown", "      Default"}, {"OverrideColorBlindSelfPulldown", "      Default"}, {"OverrideColorBlindAllyPulldown", "      Default"},
    {"OverrideColorBlindHostilePulldown", "      Default"}, {"OverrideColorBlindNeutralPulldown", "      Default"}};

struct DormantCheck {
    const char* frame;
    bool on;
};
const DormantCheck kDormantChecks[] = {
    {"VerticalSyncCheckBox", false},   {"AntialiasCheckBox", true},       {"TeenCheckBox", false},         {"MusicCheckBox", true},
    {"MusicContinuousCheckBox", false}, {"SoundCheckBox", true},           {"SoundAmbienceCheckBox", true}, {"SoundEffectsCheckBox", true},
    {"SoundErrorsCheckBox", true},      {"SoundUICheckBox", true},         {"SoundVoicesCheckBox", true},   {"SoundResponsesCheckBox", true},
    {"ReverbCheckBox", true},           {"GlobalCheckBox", false},         {"HeadphoneMode", false},        {"HerdsCheckBox", true},
    {"SubtitlesCheckBox", true},       {"ShowAlertsCheckBox", true},      {"BuildGridHintCheckBox", true}, {"ShowWorkerStatusCheckBox", true},
    {"SimpleCommandCardCheckBox", false}, {"ShowCurrentOrderModelCheckBox", true}, {"SelectAllConjoinedCheckBox", true},
    {"SelectUncontrollableCheckBox", true}, {"ShowUnitPointsCheckBox", true},  {"AllowWindowRestoreCheckBox", true},
    {"MouseOverrideSensitivityCheckBox", true}, {"MouseWheelZoomCheckBox", true}, {"ReduceMouseLagCheckBox", false}, {"MouseScrollEnabledCheckBox", true},
    {"DragScrollInvertedCheckBox", false}, {"CameraSmartPanCheckBox", false}, {"AltTabDisableCheckBox", false}, {"WinKeyDisableCheckBox", false},
    {"TeamColoredLifeStatusCheckBox", false}, {"AdditionalTeamColorCheckBox", false}, {"ColorBlindModeCheckBox", false},
    {"MatureLanguageCheckBox", true}, {"ChatTimestampsCheckBox", false}, {"AutoJoinChannelCheckBox", true}, {"InGameChannelCheckBox", false},
    {"InGameCustomChannelCheckBox", false}, {"JoinTransientChannelsCheckBox", true}, {"StayTransientChannelsCheckBox", false},
    {"PrivacyFriendInviteCheckBox", false}, {"PrivacyFriendChatCheckBox", false}, {"PrivacyGameStatusCheckBox", true}, {"LocalPlayerFinderCheckBox", true},
    {"PickGameSiteForLobbiesCheckBox", false}, {"GameTooltipsCheckBox", true}, {"ReplayTimeCheckBox", true}};

// The first value of a check box: the player's own game settings when they hold the box, else what the game starts with.
bool glue_check_default(const std::string& frame) {
    bool dflt = false;
    for (const DormantCheck& d : kDormantChecks)
        if (frame == d.frame) dflt = d.on;
    if (options_controls_old()) return dflt;
    std::string base = frame.size() > 8 && frame.compare(frame.size() - 8, 8, "CheckBox") == 0 ? frame.substr(0, frame.size() - 8) : frame;
    if (base == "SelectUncontrollable") base = "SelectUncontrolable";
    return PlayerVariables::get_bool(PlayerVariables::lower_case(base), dflt);
}

// The first value of a quality pulldown: the player's own game settings when they hold it, else the default text.
std::string glue_pulldown_text(const std::string& frame, const std::string& dflt) {
    struct Map {
        const char* frame;
        const char* key;
        std::vector<const char*> names;
    };
    static const Map kMaps[] = {
        {"TextureQualityPulldown", "GraphicsOptionTextureQuality[2]", {"Low", "Medium", "High", "Ultra"}},
        {"ShaderDetailPulldown", "GraphicsOptionShaderDetail", {"Low", "Medium", "High", "Ultra"}},
        {"LightingQualityPulldown", "GraphicsOptionLightingQuality", {"Low", "Medium", "High", "Ultra"}},
        {"EffectsQualityPulldown", "GraphicsOptionEffectsDetail", {"Low", "Medium", "High", "Ultra"}},
        {"PostProcessingQualityPulldown", "GraphicsOptionPostProcessing", {"Low", "Medium", "High", "Ultra"}},
        {"PhysicsQualityPulldown", "GraphicsOptionPhysicsQuality", {"Low", "Medium", "High", "Ultra", "Extreme"}},
        {"ModelPulldown", "GraphicsOptionModelQuality", {"Low", "Medium", "High"}},
        {"ReflectionQualityPulldown", "GraphicsOptionReflections", {"Off", "On", "On"}},
        {"MoviesPulldown", "GraphicsOptionMovies", {"Off", "Low", "Medium", "High"}},
        {"PortraitsPulldown", "GraphicsOptionPortraits", {"Off", "2D", "3D"}},
        {"SSAOPulldown", "GraphicsOptionSSAO", {"Off", "Low", "Medium", "High"}},
        {"DisplayModePulldown", "displaymode", {"Windowed", "Windowed (Fullscreen)", "Fullscreen"}},
        {"QualityPulldown", "SoundQuality", {"Low", "Medium", "High"}},
    };
    if (options_controls_old()) return dflt;
    for (const Map& m : kMaps)
        if (frame == m.frame) {
            const int v = PlayerVariables::get_int(m.key, -1);
            if (v >= 0 && std::size_t(v) < m.names.size()) return m.names[std::size_t(v)];
        }
    return dflt;
}

bool vsync_check_old() {
    static const bool old = std::getenv("OMC_VSYNC_CHECK_OLD") != nullptr;
    return old;
}

bool graphics_levels_old() {
    static const bool old = std::getenv("OMC_GRAPHICS_LEVELS_OLD") != nullptr;
    return old;
}

// The game's own level names for the Graphics page, and how each level drives this client's renderer.
//
// Names come from the game's strings (UI/GraphicsLevel/*, UI/On, UI/Off, UI/2D, UI/3D, UI/Custom, UI/Windowed...).
// The current value is the player's own pick in this client ("gfx.<id>"), else the player's Variables.txt, else the
// level of the default preset. Variables.txt values are only SHOWN until the player changes a row: they do not
// change the renderer by themselves.
//
// Game level -> internal render setting (levels as indexes into the game's list):
//   Resolution    1st/2nd/3rd size in the list  -> render scale 100 / 75 / 50 %   (list is empty and greyed in Windowed)
//   Lighting      Low Medium High Ultra         -> shadow map 512 / 1024 / 2048 / 2048
//   Shadows       Low Medium High Ultra         -> shadow quality Off / Units only / Full / Full
//   Terrain       Low Medium High Ultra         -> terrain Low / Medium / High / High
//   Models        Low Medium High               -> doodad density Low / Medium / All
//   Unit Portraits Off 2D 3D                    -> portrait texture 512 / 1024 / Full
//   Movies        Off Low Medium High           -> portrait rate 15 / 15 / 30 / every frame
//   Texture Quality Low Medium High Ultra       -> console texture Half / Half / Full / Full
//   Shaders, Post-Processing, Physics, Reflections, Effects, Indirect Shadows, Display Mode refresh: kept and shown,
//   no renderer setting behind them yet (Display Mode drives the window mode setting).
//   Graphics Quality Low..Extreme sets every row above to its preset level (kGfxPreset); other combinations read Custom.
//   Before the player changes a row, Graphics Quality shows Variables.txt GraphicsOptionOverallQualityVer7 (0..4 = Low..Extreme, above = Custom).
//   The preset rows in kGfxPreset are this client's own choice: the game's per-level table is not in its data files.
// Red text marks a level above the recommended one for the row. The game's rule for that is not in its data (only
// the GPU table GPUQualityLevels.txt, which names one overall level per GPU), so no row is red unless
// OMC_GFX_RECOMMENDED names the recommended levels ("effects=2,physics=3").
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

const GfxDrive kGfxDrive[] = {
    {kGfxLighting, ShellSettings::kShadowMapKey, &ShellSettings::shadow_map_levels, {2, 1, 0, 0, 0}},
    {kGfxShadows, ShellSettings::kShadowQualityKey, &ShellSettings::shadow_quality_levels, {2, 1, 0, 0, 0}},
    {kGfxTerrain, ShellSettings::kTerrainQualityKey, &ShellSettings::terrain_quality_levels, {2, 1, 0, 0, 0}},
    {kGfxModels, ShellSettings::kDoodadDensityKey, &ShellSettings::doodad_density_levels, {2, 1, 0, 0, 0}},
    {kGfxPortraits, ShellSettings::kPortraitTextureKey, &ShellSettings::portrait_texture_levels, {2, 1, 0, 0, 0}},
    {kGfxMovies, ShellSettings::kPortraitRateKey, &ShellSettings::portrait_rate_levels, {2, 2, 1, 0, 0}},
    {kGfxTexture, ShellSettings::kConsoleTextureKey, &ShellSettings::console_texture_levels, {1, 1, 0, 0, 0}},
};

std::string gfx_key(const GfxRow& r) { return std::string("gfx.") + r.id; }

std::vector<std::string> gfx_keys() {
    std::vector<std::string> out;
    for (const GfxRow& r : gfx_rows()) out.push_back(gfx_key(r));
    return out;
}

int gfx_level(const ShellSettings& st, int row) {
    const GfxRow& r = gfx_rows()[std::size_t(row)];
    const int n = int(r.refs.size());
    const std::string v = st.get(gfx_key(r));
    if (!v.empty()) return std::clamp(std::atoi(v.c_str()), 0, n - 1);
    const int x = PlayerVariables::get_int(r.var, -1);
    if (x >= 0) return std::min(x, n - 1);
    return std::min(kGfxPreset[row][kGfxDefaultPreset], n - 1);
}

bool gfx_set(ShellSettings& st, int row, int level) {
    const GfxRow& r = gfx_rows()[std::size_t(row)];
    level = std::clamp(level, 0, int(r.refs.size()) - 1);
    bool ok = st.set(gfx_key(r), std::to_string(level));
    for (const GfxDrive& d : kGfxDrive)
        if (d.row == row) ok = st.set_level(d.key, d.levels(), d.to[std::min(level, 4)]) && ok;
    return ok;
}

int gfx_preset_of(const ShellSettings& st) {
    bool own = false;
    for (const std::string& k : gfx_keys()) own = own || !st.get(k).empty();
    if (!own) {
        const int overall = PlayerVariables::get_int("GraphicsOptionOverallQualityVer7[21]", -1);
        if (overall >= 0) return std::min(overall, kGfxPresetCount);
    }
    for (int p = 0; p < kGfxPresetCount; ++p) {
        bool same = true;
        for (int row = 0; row < kGfxRows && same; ++row) same = gfx_level(st, row) == std::min(kGfxPreset[row][p], int(gfx_rows()[std::size_t(row)].refs.size()) - 1);
        if (same) return p;
    }
    return kGfxPresetCount;
}

bool gfx_set_preset(ShellSettings& st, int p) {
    bool ok = true;
    for (int row = 0; row < kGfxRows; ++row) ok = gfx_set(st, row, std::min(kGfxPreset[row][std::clamp(p, 0, kGfxPresetCount - 1)], int(gfx_rows()[std::size_t(row)].refs.size()) - 1)) && ok;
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
    out.push_back(kDisplayVsyncKey);
    for (const std::string& k : perf_overlay_keys()) out.push_back(k);
    return out;
}

int gfx_display_mode(const ShellSettings& st) {
    if (st.has(kDisplayModeKey)) return st.display_mode();
    static const bool apply_old = std::getenv("OMC_DISPLAY_APPLY_OLD") != nullptr;
    if (!apply_old) return st.display_mode();
    const int v = PlayerVariables::get_int("displaymode", -1);
    return v >= 0 && v <= 2 ? v : st.display_mode();
}

struct DormantSlider {
    const char* frame;
    float v01;
    const char* text;
};
const DormantSlider kDormantSliders[] = {{"GammaSlider", 0.55f, ""},          {"SoundChannelsSlider", 0.47f, "64"},        {"SoundAlertFadeSlider", 0.30f, "30%"},
                                        {"MouseSensitivitySlider", 0.50f, "50%"}, {"CursorSizeSlider", 0.30f, ""},             {"MouseScrollSpeedSlider", 0.20f, "20%"},
                                        {"KeyboardScrollSpeedSlider", 0.20f, "20%"}, {"DragScrollSpeedSlider", 0.20f, "20%"}, {"TeamColorIntensitySlider", 0.0f, "1"}};

// The Gameplay check boxes keep their state under "options.<name without CheckBox>", the key the rest of the client reads.
bool glue_option_wired(const std::string& frame) { return frame.size() > 8 && frame.compare(frame.size() - 8, 8, "CheckBox") == 0; }
std::string glue_option_key(const std::string& frame) { return "options." + frame.substr(0, frame.size() - 8); }

bool glue_visible(const RetailGlue::Scene& s, std::size_t j) { return !s.props[j].hidden; }

struct SoundBusFrame {
    const char* frame;
    const char* bus;
};

const SoundBusFrame kSoundSliders[] = {{"MasterVolumeSlider", "sound.master"},       {"MusicVolumeSlider", "sound.music"},
                                       {"SoundAmbienceVolumeSlider", "sound.ambient"}, {"SoundEffectsVolumeSlider", "sound.effects"},
                                       {"SoundUIVolumeSlider", "sound.ui"},           {"SoundVoicesVolumeSlider", "sound.voice"}};

const ShellSettings::Bus* sound_bus(const std::string& frame) {
    for (const SoundBusFrame& f : kSoundSliders)
        if (frame == f.frame)
            for (const ShellSettings::Bus& b : ShellSettings::buses())
                if (std::string(b.key) == f.bus) return &b;
    return nullptr;
}

bool glue_under(const RetailGlue::Scene& s, std::size_t j, int root) {
    if (root < 0 || j <= std::size_t(root)) return false;
    const int d = s.frames[std::size_t(root)].depth;
    for (std::size_t k = std::size_t(root) + 1; k <= j && k < s.frames.size(); ++k)
        if (s.frames[k].depth <= d) return false;
    return true;
}

int glue_child(const RetailGlue::Scene& s, int root, const char* name) {
    for (std::size_t c = std::size_t(root) + 1; c < s.frames.size() && glue_under(s, c, root); ++c)
        if (s.frames[c].name == name) return int(c);
    return -1;
}

struct SliderTravel {
    float x0 = 0.0f, x1 = 0.0f;
};

SliderTravel glue_slider_travel(const RetailGlue::Scene& s, int slider) {
    const int box = glue_child(s, slider, "FillContainer"), button = glue_child(s, slider, "Button");
    const ui::Rect c = s.frames[std::size_t(box >= 0 ? box : slider)].rect;
    const float bw = button >= 0 ? s.frames[std::size_t(button)].rect.w : 0.0f;
    return SliderTravel{c.x + bw * 0.5f, c.x + c.w - bw * 0.5f};
}

void glue_slider_place(RetailGlue& rg, RetailGlue::Scene& s, int slider, float v01) {
    const int box = glue_child(s, slider, "FillContainer"), fill = glue_child(s, slider, "FillImage"), button = glue_child(s, slider, "Button");
    if (box < 0 || button < 0) return;
    const SliderTravel tr = glue_slider_travel(s, slider);
    const float cx = tr.x0 + (tr.x1 - tr.x0) * std::clamp(v01, 0.0f, 1.0f);
    const ui::Rect c = s.frames[std::size_t(box)].rect;
    ui::Rect& b = s.frames[std::size_t(button)].rect;
    b.x = cx - b.w * 0.5f;
    b.y = c.y + c.h * 0.5f - b.h * 0.5f;
    s.frames[std::size_t(button)].name = s.frames[std::size_t(slider)].name + "Thumb";
    if (fill >= 0) s.frames[std::size_t(fill)].rect = ui::Rect{c.x, c.y, std::max(0.0f, cx - c.x), c.h};
    for (const char* img : {"NormalImage", "HoverImage"}) {
        const int i = glue_child(s, button, img);
        if (i < 0) continue;
        const ui::PaintProps& p = s.props[std::size_t(i)];
        const ui::PaintImage im = rg.image(p.layer[0].texture);
        const float w = im.ok() ? float(im.w) : b.w;
        const float h = im.ok() ? float(im.h) / float(std::max(1, p.state_count)) : b.h;
        s.frames[std::size_t(i)].rect = ui::Rect{b.x + b.w * 0.5f - w * 0.5f, b.y + b.h * 0.5f - h * 0.5f, w, h};
    }
}

void glue_check_place(RetailGlue& rg, RetailGlue::Scene& s, int check) {
    const int mark = glue_child(s, check, "CheckMarkImage");
    if (mark < 0) return;
    const ui::Rect c = s.frames[std::size_t(check)].rect;
    const ui::PaintImage im = rg.image(s.props[std::size_t(mark)].layer[0].texture);
    const float w = im.ok() ? float(im.w) : c.w, h = im.ok() ? float(im.h) : c.h;
    s.frames[std::size_t(mark)].rect = ui::Rect{c.x + c.w * 0.5f - w * 0.5f, c.y + c.h * 0.5f - h * 0.5f, w, h};
}

void glue_check_box(Ui& ui, RetailGlue& rg, const RetailGlue::Scene& s, int check, bool enabled) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out) return;
    const ui::PaintImage im = rg.image("@@UI/StandardCheckBox");
    if (!im.ok()) return;
    const float k = s.scale();
    const ui::Rect c = s.frames[std::size_t(check)].rect;
    const float w = float(im.w), h = float(im.h) * 0.5f;
    const float cx = c.x + c.w * 0.5f, cy = c.y + c.h * 0.5f;
    ui::PaintTarget t;
    t.rgba = out;
    t.w = ui.view_w();
    t.h = ui.view_h();
    ui::blit_frame(t, int(std::lround((cx - w * 0.5f) * k)), int(std::lround((cy - h * 0.5f) * k)), int(std::lround((cx + w * 0.5f) * k)),
                   int(std::lround((cy + h * 0.5f) * k)), im, ui::SliceKind::Stretch, false, k, 255, 255, 255, enabled ? 1.0f : 64.0f / 255.0f, false, 0, 2);
}

Rect glue_rect(const ui::Rect& r) {
    return Rect{int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h))};
}

void glue_label(RetailGlue::Scene& s, int i, const std::string& label) {
    for (std::size_t c = std::size_t(i) + 1; c < s.frames.size() && glue_under(s, c, i); ++c)
        if (s.frames[c].name == "Label") {
            s.frames[c].text = label;
            s.props[c].has_text = true;
        }
}

bool settings_glue(Ui& ui, ShellCtx& ctx) {
    RetailGlue* rg = ctx.retail();
    if (!rg) return false;
    const RetailGlue::Scene* base = rg->scene("OptionsDialog/OptionsDialog", ui.view_w(), ui.view_h(), "client_tabs", &options_edit);
    if (!base) return false;
    RetailGlue::Scene s;
    {
        OMC_PROF_SCOPE("ui.opt_copy");
        s = *base;
    }
    UiState& st = ui.state();
    const bool in_match = ctx.in_match();
    if (!st.num["settings/glue_open"]) {
        st.num["settings/glue_open"] = 1;
        if (settings_cancel_old()) ctx.settings.snapshot().take(ctx.settings, all_glue_keys());
        settings_opened(ctx);
        if (!st.num["settings/glue_tab_set"]) {
            st.num["settings/tab"] = kPerformance;
            st.num["settings/glue_tab_set"] = 1;
        }
    }
    int& tab = st.num["settings/tab"];
    if (!options_sidebar_old() && (tab == kTabClientPerf || tab == kTabClientGameplay || tab == kGameData)) tab = kPerformance;
    const bool generic_tab = tab >= kTabInput && tab <= kTabObserver && !options_pages_old();
    if (tab != kTabOverlay && tab != kTabClientPerf && tab != kTabClientGameplay && !generic_tab && (tab == kVideo || tab < 0 || tab >= kTabCount || (in_match && tab == kGameData))) tab = kPerformance;
    const bool game_panel = tab == kPerformance;
    const bool sound_panel = tab == kAudio && !sound_glue_old();
    const bool gameplay_panel = tab == kGameplay && !gameplay_glue_old();
    const bool generic_panel = generic_tab;

    const char* panel_name = tab == kAudio ? "SoundOptionsPanel" : tab == kGameplay ? "GameplayOptionsPanel"
                             : generic_panel ? (tab == kTabInput ? "InputOptionsPanel" : tab == kTabColor ? "ColorOptionsPanel" : tab == kTabSocial ? "SocialOptionsPanel" : tab == kTabLanguage ? "LanguageOptionsPanel" : "ObserverOptionsPanel")
                                             : "GraphicsOptionsPanel";
    const int panel = rg->find(s, panel_name, "OptionsPanel");
    if (panel < 0) return false;
    if (!in_match && !options_chrome_old()) chrome(ui, ctx, "", kChromeFrame | kChromePlate);
    int outer = -1;
    for (std::size_t j = std::size_t(panel) + 1; j < s.frames.size() && glue_under(s, j, panel); ++j)
        if (s.frames[j].name == "OuterBackground" && outer < 0) outer = int(j);

    // The game's Gameplay page starts with its User Interface block: the client's game speed lives on the Match tab.
    int speed_gp = -1;
    const bool speed_on_panel = in_match && !options_sidebar_old();
    if (gameplay_panel && !options_controls_old() && !speed_on_panel) {
        const int gp = glue_child(s, panel, "GameplayPanel"), ui_panel = glue_child(s, panel, "UserInterfacePanel");
        if (gp >= 0 && ui_panel >= 0) {
            speed_gp = gp;
            const float dy = s.frames[std::size_t(ui_panel)].rect.y - s.frames[std::size_t(gp)].rect.y;
            const int restore = glue_child(s, panel, "RestoreButton");
            for (std::size_t j = std::size_t(gp); j < s.frames.size() && glue_under(s, j, panel); ++j) {
                if (glue_under(s, j, gp) || int(j) == gp) {
                    s.props[j].hidden = true;
                    continue;
                }
                if (int(j) == outer || (restore >= 0 && (int(j) == restore || glue_under(s, j, restore)))) continue;
                s.frames[j].rect.y -= dy;
            }
        }
    }
    std::map<std::string, ui::FrameLook> looks;
    std::vector<Rect> lit_tabs;
    bool leave = false, cancel = false;
    for (const GlueTab& t0 : kGlueTabs) {
        GlueTab t = t0;
        if (t.tab >= kTabInput && t.tab <= kTabObserver && options_pages_old()) t.tab = kTabNone;
        const int i = rg->find(s, t.frame, "OptionsPanel");
        if (i < 0 || s.props[std::size_t(i)].hidden) continue;
        if (!options_sidebar_old() && (t.tab == kTabClientPerf || t.tab == kTabClientGameplay || t.tab == kGameData)) {
            // The game's sidebar has no Performance, Match or Game Data entries.
            s.props[std::size_t(i)].hidden = true;
            for (std::size_t c = std::size_t(i) + 1; c < s.frames.size() && glue_under(s, c, i); ++c) s.props[c].hidden = true;
            continue;
        }
        if (t.tab == kGameData && in_match) {
            s.props[std::size_t(i)].hidden = true;
            for (std::size_t c = std::size_t(i) + 1; c < s.frames.size() && glue_under(s, c, i); ++c) s.props[c].hidden = true;
            continue;
        }
        std::string label = t.text[0] ? rg->text(t.text) : std::string();
        if (label.empty()) label = t.fallback;
        glue_label(s, i, label);
        Opts o;
        o.enabled = t.tab != kTabNone && (t.tab != kTabHotkeys || ctx.router.edge_for("HotkeysButton"));
        o.why_disabled = "Not part of this client yet.";
        o.trigger = t.tab == kTabHotkeys ? "HotkeysButton" : "";
        o.hint = t.tab == kTabHotkeys ? std::string("The hotkey editor.") : label + " options.";
        Ui::BareLook bl;
        const Rect r = glue_rect(rg->hit_rect(s, i));
        if (ui.bare_button("settings/tabs/" + std::string(t.fallback), r, label, o, &bl)) {
            if (t.tab == kTabHotkeys) {
                ctx.router.follow("HotkeysButton");
            } else if (t.tab >= 0 && tab != t.tab) {
                tab = t.tab;
                st.str["settings/help"].clear();
            }
        }
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        lk.disabled = !o.enabled && (options_controls_old() || t.tab != kTabNone);
        lk.toggled = t.tab == tab ? 1.0f : 0.0f;
        looks[t.frame] = lk;
        if (t.tab == tab && !std::getenv("OMC_TAB_HILITE_OLD")) lit_tabs.push_back(r);
        ui.focus_outline(r, bl.focused);
    }
    struct DialogButton {
        const char* frame;
        const char* text;
        const char* fallback;
        bool ok;
    };
    const DialogButton kButtons[] = {{"OkButton", "@UI/OptionsDialogOk_Control", "OK", true},
                                     {"CancelButton", "@UI/OptionsDialogCancel_Control", "Cancel", false}};
    Rect dialog_buttons{};
    bool have_dialog_buttons = false;
    for (const DialogButton& b : kButtons) {
        const int i = rg->find(s, b.frame, "OptionsPanel");
        if (i < 0) continue;
        std::string label = rg->text(b.text);
        if (label.empty()) label = b.fallback;
        glue_label(s, i, label);
        Opts o;
        o.hint = b.ok ? "Keep the changes and close (Enter)." : "Put back the values from when the options opened and close (Esc).";
        Ui::BareLook bl;
        const Rect r = glue_rect(rg->hit_rect(s, i));
        if (!have_dialog_buttons) {
            dialog_buttons = r;
            have_dialog_buttons = true;
        } else {
            dialog_buttons.x0 = std::min(dialog_buttons.x0, r.x0);
            dialog_buttons.x1 = std::max(dialog_buttons.x1, r.x1);
        }
        if (ui.bare_button(b.ok ? "settings/ok" : "settings/cancel", r, label, o, &bl)) {
            leave = true;
            cancel = !b.ok;
        }
        ui::FrameLook lk;
        lk.hover = bl.hover;
        lk.pressed = bl.pressed;
        looks[b.frame] = lk;
        ui.focus_outline(r, bl.focused);
    }
    if (!leave && ui.escape_pending()) {
        ui.use_escape();
        leave = cancel = true;
    }

    struct GameRow {
        const char* frame;
        const char* id;
    };
    std::vector<GameRow> kGraphicsRows = {{"GraphicsQualityPulldown", "preset"}, {"ShadowQualityPulldown", "shadows"}, {"TerrainQualityPulldown", "terrain"}};
    const bool gfx_new = !graphics_levels_old() && !options_sidebar_old();
    if (gfx_new) {
        kGraphicsRows = {{"GraphicsQualityPulldown", "preset"}, {"DisplayModePulldown", "display_mode"}, {"ResolutionPulldown", "resolution"}};
        for (const GfxRow& g : gfx_rows()) kGraphicsRows.push_back({g.frame, g.id});
    } else if (!options_sidebar_old())
        for (const GameRow& g : {GameRow{"ResolutionPulldown", "render_scale"}, GameRow{"LightingQualityPulldown", "shadow_map"}, GameRow{"ModelPulldown", "doodads"},
                                 GameRow{"PortraitsPulldown", "portrait_tex"}, GameRow{"MoviesPulldown", "portrait_rate"}, GameRow{"TextureQualityPulldown", "console_tex"}})
            kGraphicsRows.push_back(g);
    std::map<std::string, Rect> bound;
    struct DormantPulldown {
        std::string frame;
        std::string text;
        Rect rect;
    };
    std::vector<DormantPulldown> dormant_pulldowns;
    std::vector<Rect> list_boxes;
    std::vector<std::pair<Rect, std::string>> flat_buttons;
    std::vector<int> sound_sliders, checks, idle_sliders;
    int speed_slider = -1;
    std::vector<Rect> busy;
    for (std::size_t j = std::size_t(panel) + 1; j < s.frames.size() && glue_under(s, j, panel); ++j) {
        if (!game_panel && !sound_panel && !gameplay_panel && !generic_panel) {
            if (int(j) != outer) s.props[j].hidden = true;
            continue;
        }
        if (speed_gp >= 0 && glue_under(s, j, speed_gp)) continue;
        const ui::SolvedFrame& f = s.frames[j];
        if (tab == kTabInput && glue_visible(s, j))
            for (const char* type : {"Label", "Button", "CheckBox", "Slider", "Pulldown", "ListBox", "EditBox"})
                if (f.type == type) busy.push_back(glue_rect(rg->px_rect(s, int(j))));
        bool is_bound = false;
        for (const GameRow& g : kGraphicsRows)
            if (f.name == g.frame) {
                is_bound = true;
                bound[g.id] = glue_rect(rg->px_rect(s, int(j)));
                s.props[j].hidden = true;
                for (std::size_t c = j + 1; c < s.frames.size() && glue_under(s, c, int(j)); ++c) s.props[c].hidden = true;
            }
        if (gameplay_panel && speed_gp < 0 && f.name == "GameSpeedSlider") {
            is_bound = true;
            speed_slider = int(j);
        }
        if (gameplay_panel && f.name == "UnitStatusPulldown") {
            is_bound = true;
            bound["life_bars"] = glue_rect(rg->px_rect(s, int(j)));
            s.props[j].hidden = true;
            for (std::size_t c = j + 1; c < s.frames.size() && glue_under(s, c, int(j)); ++c) s.props[c].hidden = true;
        }
        if (sound_panel && f.type == "Slider" && sound_bus(f.name)) {
            is_bound = true;
            sound_sliders.push_back(int(j));
        }
        if (f.type == "CheckBox") checks.push_back(int(j));
        if (!options_fill_old() && (f.name == "DisplayAdapterLabel" || f.name == "UnsupportedSettingsLabel" || f.name == "UnsupportedSettingsLink" ||
                                    f.name == "DriverOutOfDateFrame")) {
            const std::string adapter = f.name == "DisplayAdapterLabel" && !options_controls_old() ? render::gpu_name() : std::string();
            if (adapter.empty()) {
                s.props[j].hidden = true;
                continue;
            }
            s.frames[j].text = adapter;
            s.props[j].has_text = true;
            s.frames[j].rect.w = rg->text_width(adapter, s.props[j].style, s.scale()) + 4.0f;
        }
        if (!is_bound && f.type == "Slider" && !options_fill_old()) idle_sliders.push_back(int(j));
        if (!is_bound && f.type == "Pulldown" && !options_controls_old() && glue_visible(s, j)) {
            std::string text;
            for (const DormantText& d : kDormantPulldowns)
                if (f.name == d.frame) text = d.text;
            dormant_pulldowns.push_back({f.name, glue_pulldown_text(f.name, text), glue_rect(rg->px_rect(s, int(j)))});
            s.props[j].hidden = true;
            for (std::size_t c = j + 1; c < s.frames.size() && glue_under(s, c, int(j)); ++c) s.props[c].hidden = true;
            continue;
        }
        if (!is_bound && (f.type == "Pulldown" || f.type == "CheckBox" || f.type == "Slider")) {
            ui::FrameLook off;
            off.disabled = true;
            looks[f.name] = off;
            ui.publish_region("settings/game/" + f.name, glue_rect(rg->px_rect(s, int(j))), "Not part of this client yet.");
        }
        if (generic_panel && (f.name == "UnblockButton" || f.name == "CIDUnblockButton" || f.name == "ResetLatencyDataButton")) {
            ui::FrameLook off;
            off.disabled = true;
            looks[f.name] = off;
            ui.publish_region("settings/game/" + f.name, glue_rect(rg->px_rect(s, int(j))), "Not part of this client yet.");
        }
        if (generic_panel && (f.name == "SystemUtilityKeysDisableCheckBox" || f.name == "SwapCtrlCmdCheckBox" || f.name == "EnableFunctionKeysCheckBox" ||
                              f.name == "SystemUtilityKeysDisableLabel" || f.name == "SwapCtrlCmdLabel" || f.name == "EnableFunctionKeysLabel")) {
            // These belong to another platform's keyboard.
            s.props[j].hidden = true;
            for (std::size_t c = j + 1; c < s.frames.size() && glue_under(s, c, int(j)); ++c) s.props[c].hidden = true;
            continue;
        }
        if (generic_panel && f.name == "RememberToonCheckBox") {
            // The character select section is not part of the page the game shows.
            int a = int(j);
            while (a > 0 && s.frames[std::size_t(a)].depth >= f.depth) --a;
            for (std::size_t c = std::size_t(a); c < s.frames.size() && (int(c) == a || glue_under(s, c, a)); ++c) s.props[c].hidden = true;
            continue;
        }
        if (generic_panel && f.type == "ListBox") list_boxes.push_back(glue_rect(rg->px_rect(s, int(j))));
        if (generic_panel && (f.name == "UnblockButton" || f.name == "CIDUnblockButton" || f.name == "ResetLatencyDataButton")) {
            flat_buttons.push_back({glue_rect(rg->px_rect(s, int(j))), s.frames[j].text});
            const int lab = glue_child(s, int(j), "Label");
            if (lab >= 0) flat_buttons.back().second = s.frames[std::size_t(lab)].text;
        }
        if (f.name == "RestoreButton") {
            s.props[j].hidden = true;
            for (std::size_t c = j + 1; c < s.frames.size() && glue_under(s, c, int(j)); ++c) s.props[c].hidden = true;
        }
    }
    s.props[std::size_t(panel)].hidden = false;
    if (outer >= 0) s.props[std::size_t(outer)].hidden = false;
    if (sound_panel && !options_labels_old()) {
        // The layout gives these two labels no height, so the game wraps them onto two lines around the control's middle.
        for (const char* nm : {"SpeakerModeLabel", "SoundChannelsLabel"}) {
            const int i = glue_child(s, panel, nm);
            if (i < 0 || s.props[std::size_t(i)].hidden) continue;
            const std::string whole = s.frames[std::size_t(i)].text;
            const std::size_t sp = whole.find(' ');
            if (sp == std::string::npos) continue;
            ui::SolvedFrame second = s.frames[std::size_t(i)];
            ui::PaintProps second_props = s.props[std::size_t(i)];
            s.frames[std::size_t(i)].text = whole.substr(0, sp);
            s.frames[std::size_t(i)].rect.y -= 9.5f;
            second.text = whole.substr(sp + 1);
            second.rect.y += 9.5f;
            s.frames.push_back(second);
            s.props.push_back(second_props);
        }
    }
    const std::string title_text = rg->text("@UI/Options");
    if (const int title = rg->find(s, "TitleLabel"); title >= 0 && !title_text.empty()) {
        s.frames[std::size_t(title)].text = title_text;
        s.props[std::size_t(title)].has_text = true;
    }

    const auto slider_rect = [&s, &ui](int j) {
        const SliderTravel tr = glue_slider_travel(s, j);
        const float k = s.scale();
        const int half = ui.px(24.0f) / 2;
        const ui::Rect fr = s.frames[std::size_t(j)].rect;
        return Rect{int(std::lround(tr.x0 * k)) - half, int(std::lround(fr.y * k)), int(std::lround(tr.x1 * k)) + half, int(std::lround((fr.y + fr.h) * k))};
    };
    if (speed_slider >= 0) {
        const char* const kSpeeds[] = {"Slower", "Slow", "Normal", "Fast", "Faster"};
        const int sp = std::clamp(int(ctx.settings.game_speed()), 0, 4);
        float v = float(sp) / 4.0f;
        Opts o;
        o.bare = true;
        o.hint = "How fast a match runs.";
        if (ui.slider("set/speed", slider_rect(speed_slider), v, "", o)) {
            const int n = std::clamp(int(std::lround(v * 4.0f)), 0, 4);
            if (n != sp) {
                saved(ctx, ctx.settings.set(ShellSettings::kGameSpeedKey, std::to_string(n)));
                ctx.apply_settings();
            }
        }
        const int now = std::clamp(int(ctx.settings.game_speed()), 0, 4);
        glue_slider_place(*rg, s, speed_slider, float(now) / 4.0f);
        if (const int vl = rg->find(s, "GameSpeedValue", panel_name); vl >= 0) {
            s.frames[std::size_t(vl)].text = kSpeeds[now];
            s.props[std::size_t(vl)].has_text = true;
        }
    }
    bool sound_changed = false;
    for (const int j : sound_sliders) {
        const ShellSettings::Bus* bus = sound_bus(s.frames[std::size_t(j)].name);
        float v = ctx.settings.bus_gain(*bus);
        const Rect r = slider_rect(j);
        Opts o;
        o.bare = true;
        o.hint = std::string(bus->label) + " volume.";
        if (ui.slider("set/" + std::string(bus->key), r, v, "", o)) {
            saved(ctx, ctx.settings.set_bus_gain(*bus, v));
            sound_changed = true;
        }
        v = ctx.settings.bus_gain(*bus);
        glue_slider_place(*rg, s, j, v);
        std::string base = s.frames[std::size_t(j)].name;
        base = base.substr(0, base.size() - std::string("Slider").size());
        if (const int vl = options_labels_old() ? rg->find(s, base + "ValueLabel", panel_name) : glue_child(s, panel, (base + "ValueLabel").c_str()); vl >= 0) {
            s.frames[std::size_t(vl)].text = std::to_string(int(std::lround(v * 100.0f))) + "%";
            s.props[std::size_t(vl)].has_text = true;
            if (!options_labels_old()) s.props[std::size_t(vl)].hidden = false;
        }
    }
    if (sound_changed) ctx.apply_settings();
    for (const int j : idle_sliders) {
        float v = 0.5f;
        const char* text = "";
        if (!options_controls_old())
            for (const DormantSlider& d : kDormantSliders)
                if (s.frames[std::size_t(j)].name == d.frame) {
                    v = d.v01;
                    text = d.text;
                }
        std::string channels;
        if (!options_controls_old() && s.frames[std::size_t(j)].name == "SoundChannelsSlider") {
            const int n = std::clamp(PlayerVariables::get_int("soundchannels", 64), 8, 128);
            v = float(n - 8) / 120.0f;
            channels = std::to_string(n);
            text = channels.c_str();
        }
        glue_slider_place(*rg, s, j, v);
        if (text[0]) {
            std::string base = s.frames[std::size_t(j)].name;
            base = base.substr(0, base.size() - std::string("Slider").size());
            if (const int vl = options_labels_old() ? rg->find(s, base + "ValueLabel", panel_name) : glue_child(s, panel, (base + "ValueLabel").c_str()); vl >= 0) {
                s.frames[std::size_t(vl)].text = text;
                s.props[std::size_t(vl)].has_text = true;
                if (!options_labels_old()) s.props[std::size_t(vl)].hidden = false;
            }
        }
    }
    std::vector<std::string> gameplay_keys;
    std::vector<std::pair<int, bool>> marks;
    std::set<int> live_checks;
    if (!sound_glue_old())
        for (const int j : checks) {
            glue_check_place(*rg, s, j);
            const std::string cn = s.frames[std::size_t(j)].name;
            bool on = sound_panel && (cn == "MusicCheckBox" || cn == "SoundCheckBox" || cn == "SoundAmbienceCheckBox" || cn == "SoundEffectsCheckBox" ||
                                      cn == "SoundUICheckBox" || cn == "SoundVoicesCheckBox");
            bool live = false;
            if (!options_controls_old()) {
                on = false;
                if (gameplay_panel && glue_option_wired(cn) && glue_visible(s, std::size_t(j))) {
                    live = true;
                    const std::string key = glue_option_key(cn);
                    const auto is_on = [&ctx, &key, &cn] {
                        const std::string v = ctx.settings.get(key);
                        if (v.empty()) return glue_check_default(cn);
                        return v == "1" || v == "true" || v == "on";
                    };
                    Opts o;
                    o.hint = "Takes effect in a later version.";
                    Ui::BareLook bl;
                    const Rect r = glue_rect(rg->hit_rect(s, j));
                    if (ui.bare_button(cn, r, "", o, &bl)) {
                        ctx.settings.snapshot().note(ctx.settings, key);
                        saved(ctx, ctx.settings.set(key, is_on() ? "0" : "1"));
                    }
                    ui.focus_outline(r, bl.focused);
                    on = is_on();
                    gameplay_keys.push_back(key);
                } else if (game_panel && cn == "VerticalSyncCheckBox" && glue_visible(s, std::size_t(j)) && !vsync_check_old()) {
                    live = true;
                    Opts o;
                    o.hint = "Wait for the screen refresh before showing each frame. Off can show tearing and runs as fast as it can.";
                    Ui::BareLook bl;
                    const Rect r = glue_rect(rg->hit_rect(s, j));
                    if (ui.bare_button(cn, r, "", o, &bl)) {
                        saved(ctx, ctx.settings.set(kDisplayVsyncKey, ctx.settings.vsync() ? "0" : "1"));
                        ctx.apply_settings();
                    }
                    ui.focus_outline(r, bl.focused);
                    on = ctx.settings.vsync();
                } else {
                    on = glue_check_default(cn);
                }
            }
            if (live) live_checks.insert(j);
            if (const int m = glue_child(s, j, "CheckMarkImage"); m >= 0) {
                if (on && !s.props[std::size_t(m)].hidden) marks.push_back({m, live});
                s.props[std::size_t(m)].hidden = true;
            }
        }
    Rect mode_band;
    if (tab == kTabInput) {
        const Rect whole = glue_rect(rg->px_rect(s, outer >= 0 ? outer : panel));
        const int edge = int(std::lround(30.0f * s.scale()));
        const Rect room{whole.x0 + edge, whole.y0 + edge, whole.x1 - edge, whole.y1 - edge};
        const int need = std::max(ui.px(48.0f), omc::platform::finger_px(float(ui.view_h())));
        mode_band = free_band(room, busy, need);
        if (mode_band.empty()) {
            for (std::size_t j = std::size_t(panel) + 1; j < s.frames.size() && glue_under(s, j, panel); ++j)
                if (int(j) != outer) s.props[j].hidden = true;
            dormant_pulldowns.clear();
            list_boxes.clear();
            flat_buttons.clear();
            checks.clear();
            marks.clear();
            mode_band = Rect{room.x0, room.y0, room.x1, room.y0 + need};
        }
    }
    for (const Rect& lb : list_boxes) {
        ui.fill(lb, theme::Rgb{0, 4, 12}, 255);
        ui.edge(lb, theme::Rgb{24, 66, 118}, 1.0f);
    }
    const Rect pr = glue_rect(rg->px_rect(s, outer >= 0 ? outer : panel));
    const int pad = int(std::lround(30.0f * s.scale()));
    const Rect inner{pr.x0 + pad, pr.y0 + pad, pr.x1 - pad, pr.y1 - pad};
    ui.publish_region("settings/glue", Rect{0, 0, int(ui.view_w()), int(ui.view_h())}, title_text);
    ui.publish_region("settings/panel", inner, panel_name);
    if (std::vector<std::uint8_t>* out = ui.canvas())
        rg->paint(s, *out, ui.view_w(), ui.view_h(),
                  [&looks](const std::string& owner) {
                      auto it = looks.find(owner);
                      return it != looks.end() ? it->second : ui::FrameLook{};
                  },
                  [](const ui::SolvedFrame& f) {
                      return f.type == "ListBox" || f.type == "ScrollBar" || f.name == "PulldownBackgroundHover" || f.name == "PulldownArrowHover";
                  });
    for (const Rect& lt : lit_tabs) {
        ui.publish_region("tab/lit", lt);
        const theme::Rgb c{150, 215, 255};
        ui.edge(lt, c, 2.0f);
        ui.edge(lt.inset(2), theme::Rgb{60, 140, 230}, 1.0f);
        const int in = std::max(4, lt.w() / 5);
        ui.fill(Rect{lt.x0 + in, lt.y0 - 3, lt.x1 - in, lt.y0 - 1}, c, 220);
        ui.fill(Rect{lt.x0 + in, lt.y1 + 1, lt.x1 - in, lt.y1 + 3}, c, 220);
    }
    for (const auto& fb : flat_buttons) {
        ui.fill(fb.first, theme::Rgb{40, 44, 48}, 255);
        ui.edge(fb.first, theme::Rgb{74, 80, 88}, 1.0f);
        if (fb.first.w() > ui.px(60.0f)) ui.text(fb.first, fb.second, v2::kSmall, theme::Rgb{118, 124, 130}, Align::Centre);
    }
    if (!in_match && !options_chrome_old() && !options_clock_old()) chrome_clock_on_top(ui, ctx);
    if (!sound_glue_old()) {
        for (const int j : checks)
            if (!s.props[std::size_t(j)].hidden) glue_check_box(ui, *rg, s, j, live_checks.count(j) != 0);
        if (std::vector<std::uint8_t>* out = ui.canvas())
            for (const auto& mk : marks) {
                const int m = mk.first;
                const bool live = mk.second;
                s.props[std::size_t(m)].hidden = false;
                rg->paint(s, *out, ui.view_w(), ui.view_h(),
                          [live](const std::string&) {
                              ui::FrameLook off;
                              off.disabled = !live;
                              return off;
                          },
                          nullptr, m);
            }
    }

    std::vector<std::string> keys;
    if (!dormant_pulldowns.empty()) {
        const std::string prev_tpl = ui.pulldown_template();
        ui.set_pulldown_template("StandardTemplates/StandardPulldownTemplate");
        for (const DormantPulldown& d : dormant_pulldowns) {
            // The game draws these as ordinary pulldowns with their default value, except the ones with nothing to
            // show (no value) and the speaker setup, which it greys out. Ours stay inert: the list never opens.
            const bool grey = d.text.empty() || d.frame == "SoundSpeakerModePulldown";
            Opts o;
            o.enabled = !grey;
            o.why_disabled = "Not part of this client yet.";
            o.hint = "Not part of this client yet.";
            int v = 0;
            const std::string id = "settings/game/" + d.frame;
            ui.dropdown(id, d.rect, std::vector<std::string>{d.text}, v, o);
            if (ui.state().open_dropdown == id) ui.state().open_dropdown.clear();
            if (d.frame.rfind("OverrideColor", 0) == 0) {
                // The colour the pulldown names, drawn as the chip the game puts before its text.
                const bool blind = d.frame.rfind("OverrideColorBlind", 0) == 0;
                const bool self = d.frame.find("Self") != std::string::npos, ally = d.frame.find("Ally") != std::string::npos, hostile = d.frame.find("Hostile") != std::string::npos;
                const theme::Rgb c = self ? (blind ? theme::Rgb{20, 70, 240} : theme::Rgb{20, 190, 40}) : ally ? (blind ? theme::Rgb{20, 150, 240} : theme::Rgb{240, 230, 20})
                                     : hostile ? (blind ? theme::Rgb{255, 140, 20} : theme::Rgb{230, 20, 20}) : theme::Rgb{120, 180, 240};
                const int cy = (d.rect.y0 + d.rect.y1) / 2, w = ui.px(14.0f);
                ui.fill(Rect{d.rect.x0 + ui.px(14.0f), cy - w / 3, d.rect.x0 + ui.px(14.0f) + w, cy + w / 3}, c, 255);
            }
        }
        ui.set_pulldown_template(prev_tpl);
    }
    if (game_panel) {
        const std::string prev_tpl = ui.pulldown_template();
        ui.set_pulldown_template("StandardTemplates/StandardPulldownTemplate");
        bool changed = false;
        if (gfx_new) {
            const auto pull = [&](const std::string& id, std::vector<std::string> items, int cur, const std::string& hint, bool enabled, bool warn, int& picked) {
                auto it = bound.find(id);
                if (it == bound.end()) return false;
                Opts o;
                o.hint = hint;
                o.enabled = enabled;
                o.warn = warn;
                int v = cur;
                if (warn) ui.publish_region("set/" + id + "/over", it->second, "Above the recommended level");
                const bool hit = ui.dropdown("set/" + id, it->second, items, v, o);
                picked = v;
                return hit;
            };
            const auto names = [&](int row) {
                std::vector<std::string> out;
                const GfxRow& r = gfx_rows()[std::size_t(row)];
                for (std::size_t i = 0; i < r.refs.size(); ++i) out.push_back(gfx_name(*rg, r, i));
                return out;
            };
            int picked = 0;
            {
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
            {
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
                    saved(ctx, ctx.settings.set(kDisplayModeKey, kTokens[std::clamp(picked, 0, 2)]));
                    changed = true;
                }
                const bool windowed = dm == 0;
                int nw = PlayerVariables::get_int("width", 0), nh = PlayerVariables::get_int("height", 0);
                if (nw <= 0 || nh <= 0) {
                    nw = int(ui.view_w());
                    nh = int(ui.view_h());
                }
                std::vector<std::string> sizes;
                if (windowed) {
                    sizes.push_back(std::string());
                } else {
                    for (const ShellSettings::Level& lv : ShellSettings::render_scale_levels())
                        sizes.push_back(std::to_string(nw * lv.value / 100 / 2 * 2) + "x" + std::to_string(nh * lv.value / 100 / 2 * 2));
                }
                if (pull("resolution", sizes, windowed ? 0 : ctx.settings.render_scale_level(), "Resolution", !windowed, false, picked) && !windowed) {
                    saved(ctx, ctx.settings.set_level(ShellSettings::kRenderScaleKey, ShellSettings::render_scale_levels(), picked));
                    changed = true;
                }
            }
            for (int row = 0; row < kGfxRows; ++row) {
                const GfxRow& r = gfx_rows()[std::size_t(row)];
                const int cur = gfx_level(ctx.settings, row);
                const int rec = gfx_recommended(r.id);
                if (pull(r.id, names(row), cur, r.hint, true, rec >= 0 && cur > rec, picked)) {
                    saved(ctx, gfx_set(ctx.settings, row, picked));
                    changed = true;
                }
            }
        }
        for (const GameRow& g : kGraphicsRows) {
            if (gfx_new) break;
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
        ui.set_pulldown_template(prev_tpl);
        keys = {ShellSettings::kShadowQualityKey, ShellSettings::kTerrainQualityKey, ShellSettings::kShadowMapKey, ShellSettings::kDoodadDensityKey,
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
        if (changed) ctx.apply_settings();
    }
    if (gameplay_panel) {
        auto it = bound.find("life_bars");
        if (it != bound.end()) {
            const std::string prev_tpl = ui.pulldown_template();
            ui.set_pulldown_template("StandardTemplates/StandardPulldownTemplate");
            int v = int(ctx.settings.unit_status_mode());
            std::vector<std::string> items;
            for (const char* n : ShellSettings::unit_status_names()) items.push_back(n);
            Opts o;
            o.hint = "When the bars over units show.";
            if (ui.dropdown("set/life_bars", it->second, items, v, o)) {
                saved(ctx, ctx.settings.set(ShellSettings::kUnitStatusKey, std::to_string(v)));
                ctx.apply_settings();
            }
            ui.set_pulldown_template(prev_tpl);
        }
        keys = {ShellSettings::kUnitStatusKey};
        if (speed_gp < 0) keys.push_back(ShellSettings::kGameSpeedKey);
        for (const std::string& k : gameplay_keys) keys.push_back(k);
    }
    if (tab == kTabInput) {
        control_mode_choice(ui, ctx, mode_band);
        keys = touch_keys();
    }
    ui.remap({Ui::Remap{layout::R{kRowX, kRowY, kRowW, kRowPitch * 11.0f}, inner, false}});
    Page page{ui, ctx, {}, std::max(1, ui.px(v2::kLineW))};
    page.control_w = kGlueControlW;
    if (!game_panel && !generic_panel) switch (tab) {
        case kGameplay:
            if (!gameplay_panel) {
                gameplay(page);
                keys = tab_keys(kGameplay);
            }
            break;
        case kTabClientGameplay:
            gameplay(page, true);
            keys = {ShellSettings::kAiDifficultyKey, ShellSettings::kHotkeyBadgesKey};
            if (!options_controls_old()) keys.push_back(ShellSettings::kGameSpeedKey);
            break;
        case kAudio:
            if (!sound_panel) audio(page);
            keys = tab_keys(kAudio);
            break;
        case kGameData: game_data(page); break;
        case kTabOverlay:
            overlay_page(page);
            keys = perf_overlay_keys();
            break;
        default:
            video(page);
            performance(page, true);
            keys = {ShellSettings::kPortraitTextureKey, ShellSettings::kConsoleTextureKey, ShellSettings::kPortraitRateKey, ShellSettings::kRenderScaleKey,
                    ShellSettings::kShadowMapKey, ShellSettings::kDoodadDensityKey};
            for (const std::string& v : tab_keys(kVideo)) keys.push_back(v);
            break;
    }
    ui.remap({});
    if (generic_panel && keys.empty()) {
        const int ri = rg->find(s, "RestoreButton", panel_name);
        if (ri >= 0) {
            Opts o;
            o.enabled = false;
            o.why_disabled = "Not part of this client yet.";
            o.hint = "Not part of this client yet.";
            Ui::BareLook bl;
            const Rect r = glue_rect(rg->hit_rect(s, ri));
            ui.bare_button("settings/restore", r, "Restore defaults", o, &bl);
            if (std::vector<std::uint8_t>* out = ui.canvas()) {
                ui::FrameLook lk;
                lk.disabled = true;
                std::string label = rg->text("@UI/RestoreDefaults");
                if (label.empty()) label = "Restore Defaults";
                rg->paint_template_at("StandardBattlenetTemplates/StandardBattlenetMiniButtonTemplate", rg->px_rect(s, ri), *out, ui.view_w(), ui.view_h(), label, lk);
            }
        }
    }
    if (!keys.empty()) {
        const int ri = rg->find(s, "RestoreButton", panel_name);
        if (ri >= 0) {
            Opts o;
            o.hint = "Puts every row on this page back to its default.";
            Ui::BareLook bl;
            const Rect r = glue_rect(rg->hit_rect(s, ri));
            if (ui.bare_button("settings/restore", r, "Restore defaults", o, &bl)) {
                bool ok = true;
                for (const std::string& k : keys) ok = ctx.settings.set(k, "") && ok;
                saved(ctx, ok);
                ctx.apply_settings();
            }
            if (std::vector<std::uint8_t>* out = ui.canvas()) {
                ui::FrameLook lk;
                lk.hover = bl.hover;
                lk.pressed = bl.pressed;
                std::string label = rg->text("@UI/RestoreDefaults");
                if (label.empty()) label = "Restore Defaults";
                rg->paint_template_at("StandardBattlenetTemplates/StandardBattlenetMiniButtonTemplate", rg->px_rect(s, ri), *out, ui.view_w(), ui.view_h(),
                                      label, lk);
            }
            ui.focus_outline(r, bl.focused);
        }
    }

    if (leave) {
        st.num["settings/glue_open"] = 0;
        settings_leave(ctx, cancel);
    }
    if (have_dialog_buttons) {
        const int bw = std::max(ui.px(150.0f), dialog_buttons.w() / 2);
        const int x0 = dialog_buttons.x1 + ui.px(16.0f);
        Opts o;
        o.hint = "Choose which speed, heat and memory values are shown over the picture.";
        if (ui.button("settings/overlay", Rect{x0, dialog_buttons.y0, x0 + bw, dialog_buttons.y1}, "Overlay...", ButtonKind::Normal, o)) tab = kTabOverlay;
    }
    if (!in_match && !folder_buttons_old() && have_dialog_buttons && (ctx.has_game_folder_picker() || ctx.has_replays_folder_picker())) {
        const int gap = ui.px(16.0f);
        const int bw = std::max(ui.px(150.0f), dialog_buttons.w() / 2);
        int x1 = dialog_buttons.x0 - gap;
        const auto folder_button = [&](const char* id, const char* label, const std::string& hint, bool game) {
            const Rect r{x1 - bw, dialog_buttons.y0, x1, dialog_buttons.y1};
            Opts o;
            o.hint = hint;
            if (ui.button(id, r, label, ButtonKind::Normal, o)) {
                const std::string note = game ? ctx.pick_game_folder() : ctx.pick_replays_folder();
                if (!note.empty()) ctx.fx.toast(note, false);
            }
            x1 = r.x0 - gap;
        };
        if (ctx.has_game_folder_picker())
            folder_button("settings/game_folder", "Game folder...", "Pick the folder the game data is read from: " + ctx.settings.get("install_root"), true);
        if (ctx.has_replays_folder_picker())
            folder_button("settings/replays_folder", "Replays folder...", "Pick the folder match recordings are written to.", false);
    }
    toasts(ui, ctx);
    return true;
}

}

std::vector<std::string> settings_keys() {
    std::vector<std::string> out = all_glue_keys();
    for (const std::string& k : touch_keys()) out.push_back(k);
    out.push_back(kMenuSizeKey);
    for (const DormantCheck& d : kDormantChecks)
        if (glue_option_wired(d.frame)) out.push_back(glue_option_key(d.frame));
    out.push_back(ShellSettings::kHotkeyProfileKey);
    return out;
}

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

int graphics_preset(const ShellSettings& settings) {
    const int p = gfx_preset_of(settings);
    if (p >= kGfxPresetCount) return -1;
    for (const GfxDrive& d : kGfxDrive)
        if (settings.has(d.key) && settings.level(d.key, d.levels(), 0) != d.to[kGfxPreset[d.row][p]]) return -1;
    return p;
}

bool set_graphics_preset(ShellSettings& settings, int preset) { return gfx_set_preset(settings, preset); }

void settings_saved(ShellCtx& ctx, bool ok) {
    if (!ok) ctx.fx.toast("Setting could not be saved", true);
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

void apply_variables_graphics(ShellSettings& st) {
    static const bool old = std::getenv("OMC_GFX_APPLY_OLD") != nullptr;
    if (old) return;
    for (const GfxDrive& d : kGfxDrive) {
        const GfxRow& r = gfx_rows()[std::size_t(d.row)];
        const int level = PlayerVariables::get_int(r.var, -1);
        if (level < 0) continue;
        const std::vector<ShellSettings::Level>& levels = d.levels();
        st.set_default(d.key, levels[std::size_t(d.to[std::min(std::min(level, int(r.refs.size()) - 1), 4)])].token);
    }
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
