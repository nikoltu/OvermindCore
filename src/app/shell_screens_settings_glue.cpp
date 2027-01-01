#include "omc/app/shell_settings_parts.hpp"

#include <cmath>
#include <cstdlib>
#include <optional>
#include <set>

#include "omc/app/perf_overlay.hpp"
#include "omc/app/player_options.hpp"
#include "omc/app/player_variables.hpp"
#include "omc/app/shell_settings_touch.hpp"
#include "omc/platform/display_control.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/gpu_name.hpp"

namespace omc::app::shell {

namespace settings_ui {

struct GlueTab {
    const char* frame;
    const char* text;
    const char* fallback;
    int tab;
};

bool options_sidebar_old() {
    static const bool old = std::getenv("OMC_OPTIONS_SIDEBAR_OLD") != nullptr;
    return old;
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
    {"OverlayButton", "", "Overlay", kTabOverlay},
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

bool options_ingame_old() {
    static const bool old = std::getenv("OMC_OPTIONS_INGAME_OLD") != nullptr;
    return old;
}

bool options_overlay_tab_old() {
    static const bool old = std::getenv("OMC_OPTIONS_OVERLAY_TAB_OLD") != nullptr;
    return old;
}

void set_visible(ui::Frame& f, bool on) {
    for (core::XmlNode& p : f.props)
        if (p.name == "Visible") {
            glue_set_attr(p, "val", on ? "true" : "false");
            return;
        }
    f.props.push_back(core::XmlNode{"Visible", {{"val", on ? "true" : "false"}}, {}, {}});
}

void add_overlay_tab(std::vector<ui::Frame>& ch) {
    if (options_overlay_tab_old()) return;
    for (std::size_t i = 0; i < ch.size(); ++i) {
        if (ch[i].name != "ObserverButton") continue;
        ui::Frame b = ch[i];
        b.name = "OverlayButton";
        for (core::XmlNode& p : b.props) {
            if (p.name == "Anchor" && (p.attr_or("side", "") == "Top" || p.attr_or("side", "") == "Left")) {
                glue_set_attr(p, "relative", "$parent/ObserverButton");
                if (p.attr_or("side", "") == "Top") glue_set_attr(p, "pos", "Max");
            }
            if (p.name == "Text") glue_set_attr(p, "val", "Overlay");
            if (p.name == "Shortcut") glue_set_attr(p, "val", "");
        }
        ch.insert(ch.begin() + std::ptrdiff_t(i) + 1, std::move(b));
        return;
    }
}

void options_edit_ingame(ui::Frame& root) {
    for (ui::Frame& c : root.children) {
        if (c.name == "FullscreenBlackoutImage") continue;
        set_visible(c, c.name == "OptionsPanel");
        if (c.name != "OptionsPanel") continue;
        for (ui::Frame& b : c.children) {
            if (b.name == "AcceptButton") b.name = "OkButton";
            if (b.name == "VoiceButton" || b.name == "VideoButton" || b.name == "StereoscopicButton") set_visible(b, false);
            if (b.name == "ObserverButton")
                for (core::XmlNode& p : b.props)
                    if (p.name == "Anchor" && (p.attr_or("side", "") == "Top" || p.attr_or("side", "") == "Left")) glue_set_attr(p, "relative", "$parent/SocialButton");
        }
        add_overlay_tab(c.children);
    }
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
    if (at("ColorButton") < 0 || at("ClientButton") >= 0) return;
    add_overlay_tab(ch);
    const int color = at("ColorButton");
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

struct DormantText {
    const char* frame;
    const char* text;
};
const DormantText kDormantPulldowns[] = {
    {"DisplayModePulldown", "Windowed"}, {"GlueThemePulldown", "Planets"},      {"TextureQualityPulldown", "Ultra"},
    {"ShaderDetailPulldown", "Ultra"},   {"LightingQualityPulldown", "Ultra"},  {"ReflectionQualityPulldown", "On"},
    {"EffectsQualityPulldown", "Ultra"}, {"PostProcessingQualityPulldown", "Ultra"}, {"PhysicsQualityPulldown", "Extreme"},
    {"ModelPulldown", "High"},           {"PortraitsPulldown", "3D"},           {"MoviesPulldown", "High"},
    {"SSAOPulldown", "Off"},             {"AltSoundtrackPulldown", "Default"},  {"SoundMovementPulldown", "Move"},   {"SoundOutputDevicePulldown", "Default"},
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

bool glue_check_default(const std::string& frame) {
    bool dflt = false;
    for (const DormantCheck& d : kDormantChecks)
        if (frame == d.frame) dflt = d.on;
    if (options_controls_old()) return dflt;
    std::string base = frame.size() > 8 && frame.compare(frame.size() - 8, 8, "CheckBox") == 0 ? frame.substr(0, frame.size() - 8) : frame;
    if (base == "SelectUncontrollable") base = "SelectUncontrolable";
    return PlayerVariables::get_bool(PlayerVariables::lower_case(base), dflt);
}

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

struct DormantSlider {
    const char* frame;
    float v01;
    const char* text;
};
const DormantSlider kDormantSliders[] = {{"GammaSlider", 0.55f, ""},          {"SoundChannelsSlider", 0.47f, "64"},        {"SoundAlertFadeSlider", 0.30f, "30%"},
                                        {"MouseSensitivitySlider", 0.50f, "50%"}, {"CursorSizeSlider", 0.30f, ""},             {"MouseScrollSpeedSlider", 0.20f, "20%"},
                                        {"KeyboardScrollSpeedSlider", 0.20f, "20%"}, {"DragScrollSpeedSlider", 0.20f, "20%"}, {"TeamColorIntensitySlider", 0.0f, "1"}};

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

const char* const kSpeeds[] = {"Slower", "Slow", "Normal", "Fast", "Faster"};

struct DormantPulldown {
    std::string frame;
    std::string text;
    Rect rect;
};

struct GlueOptions {
    Ui& ui;
    ShellCtx& ctx;
    RetailGlue* rg;
    RetailGlue::Scene& s;
    UiState& st;
    const bool ingame, in_match;
    int& tab;
    bool game_panel = false, sound_panel = false, gameplay_panel = false, generic_panel = false;
    const char* panel_name = "";
    int panel = -1;
    int outer = -1;
    int speed_gp = -1;
    std::map<std::string, ui::FrameLook> looks;
    std::vector<Rect> lit_tabs;
    bool leave = false, cancel = false;
    Rect dialog_buttons{};
    bool have_dialog_buttons = false;
    std::vector<GameRow> kGraphicsRows;
    bool gfx_new = false, screen_list = false;
    std::map<std::string, Rect> bound;
    std::vector<DormantPulldown> dormant_pulldowns;
    std::vector<Rect> list_boxes;
    std::vector<std::pair<Rect, std::string>> flat_buttons;
    std::vector<int> sound_sliders, checks, idle_sliders;
    int speed_slider = -1;
    std::vector<Rect> busy;
    std::string title_text;
    int speed_shown = -1;
    std::vector<std::string> gameplay_keys;
    std::vector<std::pair<int, bool>> marks;
    std::set<int> live_checks;
    Rect mode_band;
    Rect inner;
    std::vector<std::string> keys;

    GlueOptions(Ui& u, ShellCtx& c, RetailGlue* r, RetailGlue::Scene& scene, bool match_menu)
        : ui(u), ctx(c), rg(r), s(scene), st(u.state()), ingame(match_menu), in_match(c.in_match()), tab(st.num["settings/tab"]) {}

    bool choose_panel() {
        if (!options_sidebar_old() && (tab == kTabClientPerf || tab == kTabClientGameplay || tab == kGameData)) tab = kPerformance;
        const bool generic_tab = tab >= kTabInput && tab <= kTabObserver && !options_pages_old();
        if (tab != kTabOverlay && tab != kTabClientPerf && tab != kTabClientGameplay && !generic_tab && (tab == kVideo || tab < 0 || tab >= kTabCount || (in_match && tab == kGameData))) tab = kPerformance;
        game_panel = tab == kPerformance;
        sound_panel = tab == kAudio && !sound_glue_old();
        gameplay_panel = tab == kGameplay && !gameplay_glue_old();
        generic_panel = generic_tab;
        panel_name = tab == kAudio ? "SoundOptionsPanel" : tab == kGameplay ? "GameplayOptionsPanel"
                                 : generic_panel ? (tab == kTabInput ? "InputOptionsPanel" : tab == kTabColor ? "ColorOptionsPanel" : tab == kTabSocial ? "SocialOptionsPanel" : tab == kTabLanguage ? "LanguageOptionsPanel" : "ObserverOptionsPanel")
                                                 : "GraphicsOptionsPanel";
        panel = rg->find(s, panel_name, "OptionsPanel");
        return panel >= 0;
    }

    void find_outer() {
        for (std::size_t j = std::size_t(panel) + 1; j < s.frames.size() && glue_under(s, j, panel); ++j)
            if (s.frames[j].name == "OuterBackground" && outer < 0) outer = int(j);
    }

    void lift_interface_block() {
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
    }

    void side_tabs() {
        for (const GlueTab& t0 : kGlueTabs) {
            GlueTab t = t0;
            if (t.tab >= kTabInput && t.tab <= kTabObserver && options_pages_old()) t.tab = kTabNone;
            const int i = rg->find(s, t.frame, "OptionsPanel");
            if (i < 0 || s.props[std::size_t(i)].hidden) continue;
            if (!options_sidebar_old() && (t.tab == kTabClientPerf || t.tab == kTabClientGameplay || t.tab == kGameData)) {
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
            const std::string tab_id = t.tab == kTabOverlay && !options_overlay_tab_old() ? std::string("settings/overlay") : "settings/tabs/" + std::string(t.fallback);
            if (ui.bare_button(tab_id, r, label, o, &bl)) {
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
            if (t.tab == tab && !ingame && !std::getenv("OMC_TAB_HILITE_OLD")) lit_tabs.push_back(r);
            ui.focus_outline(r, bl.focused);
        }
    }

    void dialog_button_row() {
        struct DialogButton {
            const char* frame;
            const char* text;
            const char* fallback;
            bool ok;
        };
        const DialogButton kButtons[] = {{"OkButton", "@UI/OptionsDialogOk_Control", "OK", true},
                                         {"CancelButton", "@UI/OptionsDialogCancel_Control", "Cancel", false}};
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

    }

    void choose_rows() {
        gfx_new = !graphics_levels_old() && !options_sidebar_old();
        kGraphicsRows = graphics_rows(gfx_new);
        screen_list = !omc::platform::display_modes_old() && !omc::platform::display_control().info().modes.empty();
    }

    void take_frames() {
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
            if (gfx_new && game_panel && screen_list && f.type == "Pulldown" && f.name == "RefreshRatePulldown") {
                is_bound = true;
                bound["refresh"] = glue_rect(rg->px_rect(s, int(j)));
                s.props[j].hidden = true;
                for (std::size_t c = j + 1; c < s.frames.size() && glue_under(s, c, int(j)); ++c) s.props[c].hidden = true;
            }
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
            const bool bars = f.name == "UnitStatusPulldown";
            if (gameplay_panel && (bars || (f.name == "FlyerHelperPulldown" && !FlyerHelper::old()))) {
                is_bound = true;
                bound[bars ? "life_bars" : "flyer_helper"] = glue_rect(rg->px_rect(s, int(j)));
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
            if (!is_bound && !player_slider_works(f.name) && (f.type == "Pulldown" || f.type == "CheckBox" || f.type == "Slider")) {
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
                s.props[j].hidden = true;
                for (std::size_t c = j + 1; c < s.frames.size() && glue_under(s, c, int(j)); ++c) s.props[c].hidden = true;
                continue;
            }
            if (generic_panel && f.name == "RememberToonCheckBox") {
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
    }

    void set_labels() {
        if (sound_panel && !options_labels_old()) {
            for (const char* nm : {"SpeakerModeLabel", "SoundChannelsLabel"}) {
                const int i = glue_child(s, panel, nm);
                if (i < 0 || s.props[std::size_t(i)].hidden) continue;
                ui::Rect& r = s.frames[std::size_t(i)].rect;
                r.y -= 12.0f;
                r.h = 24.0f;
                r.w = std::max(r.w, rg->text_width(s.frames[std::size_t(i)].text, s.props[std::size_t(i)].style, s.scale()) + 6.0f);
            }
        }
        title_text = rg->text("@UI/Options");
        if (const int title = rg->find(s, "TitleLabel", ingame ? "OptionsPanel" : ""); title >= 0 && !title_text.empty()) {
            s.frames[std::size_t(title)].text = title_text;
            s.props[std::size_t(title)].has_text = true;
        }
    }

    Rect slider_rect(int j) const {
        const SliderTravel tr = glue_slider_travel(s, j);
        const float k = s.scale();
        const int half = ui.px(24.0f) / 2;
        const ui::Rect fr = s.frames[std::size_t(j)].rect;
        return Rect{int(std::lround(tr.x0 * k)) - half, int(std::lround(fr.y * k)), int(std::lround(tr.x1 * k)) + half, int(std::lround((fr.y + fr.h) * k))};
    }

    void speed_row() {
        if (speed_slider >= 0) {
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
            if (const int vl = glue_child(s, panel, "GameSpeedValue"); vl >= 0) s.props[std::size_t(vl)].hidden = true;
            speed_shown = now;
        }
    }

    void sound_rows() {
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
    }

    std::string player_row(int j) {
        const std::string name = s.frames[std::size_t(j)].name, key = player_slider_key(name);
        float at = player_slider_at(ctx.settings, name);
        Opts o;
        o.bare = true;
        if (ui.slider("set/" + key, slider_rect(j), at, "", o) && ctx.settings.get(key) != player_slider_value(name, at)) {
            saved(ctx, ctx.settings.set(key, player_slider_value(name, at)));
            ctx.apply_settings();
        }
        gameplay_keys.push_back(key);
        return player_slider_text(name, player_slider_at(ctx.settings, name));
    }

    void idle_rows() {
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
            if (player_slider_works(s.frames[std::size_t(j)].name) && glue_visible(s, std::size_t(j))) {
                channels = player_row(j);
                text = channels.c_str();
                v = player_slider_at(ctx.settings, s.frames[std::size_t(j)].name);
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
    }

    void check_boxes() {
        for (const int j : checks) {
            glue_check_place(*rg, s, j);
            const std::string cn = s.frames[std::size_t(j)].name;
            bool on = sound_panel && (cn == "MusicCheckBox" || cn == "SoundCheckBox" || cn == "SoundAmbienceCheckBox" || cn == "SoundEffectsCheckBox" ||
                                      cn == "SoundUICheckBox" || cn == "SoundVoicesCheckBox");
            bool live = false;
            if (!options_controls_old()) {
                on = false;
                const bool works = player_option_works(cn);
                if (((gameplay_panel && !player_option_impossible(cn)) || works) && glue_option_wired(cn) && glue_visible(s, std::size_t(j))) {
                    live = true;
                    const std::string key = glue_option_key(cn);
                    const auto is_on = [this, &key, &cn, works] {
                        if (works) return player_option_on(ctx.settings, cn);
                        const std::string v = ctx.settings.get(key);
                        if (v.empty()) return glue_check_default(cn);
                        return v == "1" || v == "true" || v == "on";
                    };
                    Opts o;
                    o.hint = works ? "" : "Takes effect in a later version.";
                    Ui::BareLook bl;
                    const Rect r = glue_rect(rg->hit_rect(s, j));
                    if (ui.bare_button(cn, r, "", o, &bl)) {
                        ctx.settings.snapshot().note(ctx.settings, key);
                        saved(ctx, ctx.settings.set(key, is_on() ? "0" : "1"));
                        if (works) ctx.apply_settings();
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
    }

    void input_band() {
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

    void paint_panel() {
        for (const Rect& lb : list_boxes) {
            ui.fill(lb, theme::Rgb{0, 4, 12}, 255);
            ui.edge(lb, theme::Rgb{24, 66, 118}, 1.0f);
        }
        const Rect pr = glue_rect(rg->px_rect(s, outer >= 0 ? outer : panel));
        const int pad = int(std::lround(30.0f * s.scale()));
        inner = Rect{pr.x0 + pad, pr.y0 + pad, pr.x1 - pad, pr.y1 - pad};
        ui.publish_region("settings/glue", Rect{0, 0, int(ui.view_w()), int(ui.view_h())}, title_text);
        ui.publish_region("settings/panel", inner, panel_name);
        if (std::vector<std::uint8_t>* out = ui.canvas())
            rg->paint(s, *out, ui.view_w(), ui.view_h(),
                  [this](const std::string& owner) {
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
    }

    void paint_speed() {
        if (std::vector<std::uint8_t>* out = ui.canvas()) {
            const Rect at = glue_rect(rg->px_rect(s, speed_slider));
            const float k = s.scale();
            const int end = int(std::lround((glue_slider_travel(s, speed_slider).x1 + 21.0f) * k));
            rg->draw_label(*out, ui.view_w(), ui.view_h(), end, at.y0, end + int(std::lround(rg->text_width(kSpeeds[speed_shown], "@@OptionsLabel", k) * k)) + 2, at.y1, kSpeeds[speed_shown],
                           "@@OptionsLabel", k, ui::FrameLook{}, 1.0f);
        }
    }

    void paint_checks() {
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

    void dormant_lists() {
        const std::string prev_tpl = ui.pulldown_template();
        ui.set_pulldown_template("StandardTemplates/StandardPulldownTemplate");
        for (const DormantPulldown& d : dormant_pulldowns) {
            if (const std::string box = player_pulldown_box(d.frame); !box.empty()) {
                int off = player_option_on(ctx.settings, box) ? 0 : 1;
                if (ui.dropdown("set/" + d.frame, d.rect, {"On", "Off"}, off, Opts{})) saved(ctx, ctx.settings.set("options.SoundMovement", off ? "0" : "1")), ctx.apply_settings();
                continue;
            }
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

    void gameplay_choice(const char* id, const char* key, int v, const std::vector<std::string>& items, const char* hint) {
        if (!bound.count(id)) return;
        const std::string prev_tpl = ui.pulldown_template();
        ui.set_pulldown_template("StandardTemplates/StandardPulldownTemplate");
        Opts o;
        o.hint = hint;
        if (ui.dropdown(std::string("set/") + id, bound[id], items, v, o)) saved(ctx, ctx.settings.set(key, std::to_string(v))), ctx.apply_settings();
        ui.set_pulldown_template(prev_tpl);
    }

    void gameplay_rows() {
        const std::vector<const char*>& bars = ShellSettings::unit_status_names();
        gameplay_choice("life_bars", ShellSettings::kUnitStatusKey, int(ctx.settings.unit_status_mode()), {bars.begin(), bars.end()}, "When the bars over units show.");
        std::vector<std::string> flyer = {rg->text("@UI/FlyerHelperNone"), rg->text("@UI/FlyerHelperSelected"), rg->text("@UI/FlyerHelperAll")};
        for (std::size_t k = 0; k < flyer.size(); ++k)
            if (flyer[k].empty()) flyer[k] = FlyerHelper::names()[k];
        gameplay_choice("flyer_helper", ShellSettings::kFlyerHelperKey, int(ctx.settings.flyer_helper()), flyer, "When a flying unit shows its place on the ground.");
        keys = {ShellSettings::kUnitStatusKey};
        if (!FlyerHelper::old()) keys.push_back(ShellSettings::kFlyerHelperKey);
        if (speed_gp < 0) keys.push_back(ShellSettings::kGameSpeedKey);
        for (const std::string& k : gameplay_keys) keys.push_back(k);
    }

    void plain_page() {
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
                        ShellSettings::kShadowMapKey, ShellSettings::kDoodadDensityKey, ShellSettings::kFrameLimitKey};
                for (const std::string& v : tab_keys(kVideo)) keys.push_back(v);
                break;
        }
        ui.remap({});
    }

    void dead_restore_button() {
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

    void restore_button() {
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

    void folder_buttons() {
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

    void footer() {
        if (leave) {
            st.num["settings/glue_open"] = 0;
            settings_leave(ctx, cancel);
        }
        if (have_dialog_buttons && options_overlay_tab_old()) {
            const int bw = std::max(ui.px(150.0f), dialog_buttons.w() / 2);
            const int x0 = dialog_buttons.x1 + ui.px(16.0f);
            Opts o;
            o.hint = "Choose which speed, heat and memory values are shown over the picture.";
            if (ui.button("settings/overlay", Rect{x0, dialog_buttons.y0, x0 + bw, dialog_buttons.y1}, "Overlay...", ButtonKind::Normal, o)) tab = kTabOverlay;
        }
        if (!in_match && !folder_buttons_old() && have_dialog_buttons && (ctx.has_game_folder_picker() || ctx.has_replays_folder_picker())) folder_buttons();
    }
};

bool settings_glue(Ui& ui, ShellCtx& ctx) {
    RetailGlue* rg = ctx.retail();
    if (!rg) return false;
    const bool ingame = ctx.in_match() && !options_ingame_old();
    std::optional<RetailGlue::SkinScope> race_skin;
    std::string skin;
    if (ingame) {
        const Race r = ctx.match_race();
        skin = r == Race::Protoss ? "Prot" : (r == Race::Zerg ? "Zerg" : "Terr");
        race_skin.emplace(*rg, skin.c_str());
    }
    const RetailGlue::Scene* base =
        ingame ? rg->scene("GameMenuDialog/GameMenuDialogTemplate", ui.view_w(), ui.view_h(), "options_ingame", &options_edit_ingame)
               : rg->scene("OptionsDialog/OptionsDialog", ui.view_w(), ui.view_h(), "client_tabs", &options_edit);
    if (!base) return false;
    static RetailGlue::Scene kept;
    RetailGlue::Scene& s = kept;
    {
        OMC_PROF_SCOPE("ui.opt_copy");
        s = *base;
    }
    if (ingame)
        for (ui::PaintProps& p : s.props)
            if (p.style.find("OptionsPanelHeader") != std::string::npos) p.style = p.style.substr(p.style.find_first_not_of("@#")) + "_" + skin;
    UiState& st = ui.state();
    if (!st.num["settings/glue_open"]) {
        st.num["settings/glue_open"] = 1;
        if (settings_cancel_old()) ctx.settings.snapshot().take(ctx.settings, all_glue_keys());
        settings_opened(ctx);
        if (!st.num["settings/glue_tab_set"]) {
            st.num["settings/tab"] = kPerformance;
            st.num["settings/glue_tab_set"] = 1;
        }
    }
    GlueOptions o(ui, ctx, rg, s, ingame);
    if (!o.choose_panel()) return false;
    if (!o.in_match && !options_chrome_old()) chrome(ui, ctx, "", kChromeFrame | kChromePlate);
    o.find_outer();
    o.lift_interface_block();
    o.side_tabs();
    o.dialog_button_row();
    o.choose_rows();
    o.take_frames();
    o.set_labels();
    o.speed_row();
    o.sound_rows();
    o.idle_rows();
    if (!sound_glue_old()) o.check_boxes();
    if (o.tab == kTabInput) o.input_band();
    o.paint_panel();
    if (!o.in_match && !options_chrome_old() && !options_clock_old()) chrome_clock_on_top(ui, ctx);
    if (o.speed_shown >= 0 && glue_visible(s, std::size_t(o.speed_slider))) o.paint_speed();
    if (!sound_glue_old()) o.paint_checks();
    if (!o.dormant_pulldowns.empty()) o.dormant_lists();
    if (o.game_panel) o.keys = graphics_page(ui, ctx, *rg, o.kGraphicsRows, o.bound, o.gfx_new);
    if (o.gameplay_panel) o.gameplay_rows();
    if (o.tab == kTabInput) {
        control_mode_choice(ui, ctx, o.mode_band);
        o.keys = touch_keys();
    }
    o.plain_page();
    if (!o.gameplay_panel) o.keys.insert(o.keys.end(), o.gameplay_keys.begin(), o.gameplay_keys.end());
    if (o.generic_panel && o.keys.empty()) o.dead_restore_button();
    if (!o.keys.empty()) o.restore_button();
    o.footer();
    toasts(ui, ctx);
    return true;
}

}

using namespace settings_ui;

std::vector<std::string> settings_keys() {
    std::vector<std::string> out = all_glue_keys();
    for (const std::string& k : touch_keys()) out.push_back(k);
    out.push_back(kMenuSizeKey);
    for (const DormantCheck& d : kDormantChecks)
        if (glue_option_wired(d.frame)) out.push_back(glue_option_key(d.frame));
    for (const std::string& k : player_slider_keys()) out.push_back(k);
    out.push_back(ShellSettings::kHotkeyProfileKey);
    return out;
}

}
