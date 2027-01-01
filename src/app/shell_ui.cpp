#include "omc/app/graphics_locks.hpp"
#include "omc/app/shell_ui.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "omc/ai/difficulty.hpp"
#include "omc/app/player_options.hpp"
#include "omc/app/player_variables.hpp"
#include "omc/app/ui_settings.hpp"

namespace omc::app {

std::string ShellSettings::stored(const std::string& key) const {
    if (get_) return get_(key);
    auto it = mem_.find(key);
    return it == mem_.end() ? std::string() : it->second;
}

std::string ShellSettings::get(const std::string& key) const {
    std::string v = stored(key);
    if (!v.empty()) return v;
    auto d = defaults_.find(key);
    return d == defaults_.end() ? std::string() : d->second;
}

bool ShellSettings::set(const std::string& key, const std::string& value) {
    if (set_) return set_(key, value);
    mem_[key] = value;
    return true;
}

bool ShellSettings::get_bool(const std::string& key, bool dflt) const { return parse_bool(get(key), dflt); }

float ShellSettings::get_float(const std::string& key, float dflt) const {
    const std::string raw = get(key);
    if (raw.empty()) return dflt;
    char* end = nullptr;
    const float v = std::strtof(raw.c_str(), &end);
    if (end == raw.c_str() || !(v == v)) return dflt;
    return v;
}

int ShellSettings::get_int(const std::string& key, int dflt) const { return parse_int(get(key), dflt); }

const std::vector<ShellSettings::Bus>& ShellSettings::buses() {
    static const std::vector<Bus> k = {
        {"sound.master", "Master Volume", {}},
        {"sound.music", "Music", {"Music"}, 0.5f},
        {"sound.effects", "Sound Effects",
         {"Build", "Combat", "Death", "Flames", "Foley", "Gather", "Movement", "Spell", "SPieces", "SEmitters", "Other"}, 0.8f},
        {"sound.voice", "Voices", {"Voice", "Dialogue", "Ready"}},
        {"sound.ui", "Interface Sounds", {"UI", "Alert"}, 0.8f},
        {"sound.ambient", "Ambient Sounds", {"Ambient", "SAmbient", "Doodad"}, 0.8f},
    };
    return k;
}

float ShellSettings::bus_gain(const Bus& b) const {
    static const bool old = std::getenv("OMC_VOLUME_DEFAULTS_OLD") != nullptr;
    return get_float(b.key, old ? 1.0f : b.usual);
}

float ShellSettings::heard_gain(const Bus& b) const {
    static const bool old = std::getenv("OMC_MENU_SOUND_OLD") != nullptr;
    if (sound_bus_switched_off(*this, b.key)) return 0.0f;
    const Bus& master = buses().front();
    return old || &b == &master ? bus_gain(b) : bus_gain(b) * bus_gain(master);
}

float ShellSettings::heard_gain(const Bus& b, const std::string& category) const { return sound_bus_switched_off(*this, category) ? 0.0f : heard_gain(b); }

bool ShellSettings::set_bus_gain(const Bus& b, float g) {
    g = std::max(0.0f, std::min(1.0f, g));
    char buf[16];
    std::snprintf(buf, sizeof buf, "%.2f", double(g));
    return set(b.key, buf);
}

const std::vector<const char*>& ShellSettings::unit_status_names() {
    static const std::vector<const char*> k = {"Normal", "Targeting", "Selected", "Damaged", "Always"};
    return k;
}

// The player's own game settings give the first value when the client has none.
static int unit_status_default() {
    const std::string v = PlayerVariables::get("displayunitstatus");
    const std::vector<const char*>& names = ShellSettings::unit_status_names();
    for (std::size_t i = 0; i < names.size(); ++i)
        if (PlayerVariables::iequals(v, names[i])) return int(i);
    return 0;
}

render::UnitOverlay::StatusBarOptions::Mode ShellSettings::unit_status_mode() const {
    using M = render::UnitOverlay::StatusBarOptions::Mode;
    const int i = std::max(0, std::min(4, get_int(kUnitStatusKey, unit_status_default())));
    return M(i);
}

void ShellSettings::cycle_unit_status(int dir) {
    const int n = int(unit_status_names().size());
    const int i = (std::max(0, std::min(n - 1, get_int(kUnitStatusKey, unit_status_default()))) + dir + n) % n;
    set(kUnitStatusKey, std::to_string(i));
}

GameClock::Speed ShellSettings::game_speed() const {
    const int i = std::max(0, std::min(4, get_int(kGameSpeedKey, int(GameClock::Speed::Faster))));
    return GameClock::Speed(i);
}

void ShellSettings::cycle_game_speed(int dir) {
    const int i = std::max(0, std::min(4, int(game_speed()) + dir));
    set(kGameSpeedKey, std::to_string(i));
}

const char* ShellSettings::speed_name(GameClock::Speed s) {
    switch (s) {
        case GameClock::Speed::Slower: return "Slower";
        case GameClock::Speed::Slow: return "Slow";
        case GameClock::Speed::Normal: return "Normal";
        case GameClock::Speed::Fast: return "Fast";
        case GameClock::Speed::Faster: default: return "Faster";
    }
}

int ShellSettings::ai_difficulty() const {
    return std::max(1, std::min(7, get_int(kAiDifficultyKey, int(ai::Difficulty::Medium))));
}

void ShellSettings::cycle_ai_difficulty(int dir) {
    const int i = ((ai_difficulty() - 1 + dir + 7) % 7) + 1;
    set(kAiDifficultyKey, std::to_string(i));
}

const char* ShellSettings::difficulty_name(int tier) {
    if (const ai::DifficultyRung* r = ai::difficulty_rung(ai::Difficulty(std::max(1, std::min(7, tier))))) return r->label;
    return "Medium";
}

const std::vector<ShellSettings::Profile>& ShellSettings::hotkey_profiles() {
    static const std::vector<Profile> k = {
        {"0_Default", "Standard"},          {"1_NameRightSide", "Standard for Lefties"},
        {"2_GridLeftSide", "Grid"},         {"3_GridRightSide", "Grid for Lefties"},
        {"4_Classic", "Classic"},           {"5_enUSDefault", "US Standard"},
        {"6_enUSDefaultLeft", "US Standard for Lefties"},
    };
    return k;
}

int ShellSettings::hotkey_profile() const {
    const std::string v = get(kHotkeyProfileKey);
    const auto& p = hotkey_profiles();
    for (std::size_t i = 0; i < p.size(); ++i)
        if (v == p[i].id || v == p[i].name) return int(i);
    return 0;
}

void ShellSettings::cycle_hotkey_profile(int dir) {
    const int n = int(hotkey_profiles().size());
    const int i = (hotkey_profile() + dir + n) % n;
    set(kHotkeyProfileKey, hotkey_profiles()[std::size_t(i)].id);
}

int ShellSettings::display_mode() const {
    static const bool apply_old = std::getenv("OMC_DISPLAY_APPLY_OLD") != nullptr;
    if (!apply_old) {
        std::string v = get(kDisplayModeKey);
        for (char& c : v) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (v == "borderless" || v == "borderlessfullscreen") return 1;
        if (v == "exclusive" || v == "exclusivefullscreen") return 2;
        return 0;
    }
    switch (parse_display_kind(get(kDisplayModeKey))) {
        case DisplayMode::Kind::Windowed: return 0;
        case DisplayMode::Kind::ExclusiveFullscreen: return 2;
        case DisplayMode::Kind::BorderlessFullscreen: default: return 1;
    }
}

void ShellSettings::cycle_display_mode(int dir) {
    static const char* const kTokens[] = {"windowed", "borderless", "exclusive"};
    const int i = (display_mode() + dir + 3) % 3;
    set(kDisplayModeKey, kTokens[i]);
}

const char* ShellSettings::display_mode_name(int m) {
    return m == 0 ? "Windowed" : m == 2 ? "Fullscreen" : "Borderless";
}

bool ShellSettings::vsync() const { return get_bool(kDisplayVsyncKey, true); }
void ShellSettings::toggle_vsync() { set(kDisplayVsyncKey, vsync() ? "0" : "1"); }
float ShellSettings::ui_scale() const { return parse_ui_scale(get(kUiScaleKey)); }
bool ShellSettings::set_ui_scale(float v) {
    v = std::max(kUiScaleMin, std::min(kUiScaleMax, v));
    return set(kUiScaleKey, format_ui_scale(v));
}

const std::vector<ShellSettings::Level>& ShellSettings::portrait_texture_levels() {
    static const std::vector<Level> k = {{"full", "Full", 0}, {"1024", "1024", 1024}, {"512", "512", 512}};
    return k;
}

const std::vector<ShellSettings::Level>& ShellSettings::console_texture_levels() {
    static const std::vector<Level> k = {{"full", "Full", 0}, {"half", "Half", 1}};
    return k;
}

const std::vector<ShellSettings::Level>& ShellSettings::portrait_rate_levels() {
    static const std::vector<Level> k = {{"every", "Every frame", 0}, {"30", "30 / s", 30}, {"15", "15 / s", 15}};
    return k;
}

const std::vector<ShellSettings::Level>& ShellSettings::shadow_quality_levels() {
    static const std::vector<Level> k = {{"full", "Full", 0}, {"units", "Units only", 1}, {"off", "Off", 2}};
    return k;
}

const std::vector<ShellSettings::Level>& ShellSettings::render_scale_levels() {
    static const std::vector<Level> k = {{"100", "100 %", 100}, {"75", "75 %", 75}, {"50", "50 %", 50}};
    return k;
}

const std::vector<ShellSettings::Level>& ShellSettings::shadow_map_levels() {
    static const std::vector<Level> k = {{"2048", "2048", 2048}, {"1024", "1024", 1024}, {"512", "512", 512}};
    return k;
}

const std::vector<ShellSettings::Level>& ShellSettings::terrain_quality_levels() {
    static const std::vector<Level> k = {{"high", "High", 0}, {"medium", "Medium", 1}, {"low", "Low", 2}};
    return k;
}

const std::vector<ShellSettings::Level>& ShellSettings::doodad_density_levels() {
    static const std::vector<Level> k = {{"all", "All", 0}, {"medium", "Medium", 1}, {"low", "Low", 2}};
    return k;
}

const std::vector<ShellSettings::Level>& ShellSettings::frame_limit_levels() {
    static const std::vector<Level> k = {{"30", "30 / s", 30}, {"60", "60 / s", 60}, {"screen", "Screen", 0}};
    return k;
}

const std::vector<std::string>& ShellSettings::preset_names() {
    static const std::vector<std::string> k = [] {
        std::vector<std::string> v;
        for (const Preset& p : kPresets) v.push_back(p.name);
        return v;
    }();
    return k;
}

int ShellSettings::quality_preset() const {
    for (int i = 0; i < kPresetCount; ++i) {
        const Preset& p = kPresets[i];
        if (shadow_quality_level() == p.shadows && shadow_map_level() == p.shadow_map && terrain_quality_level() == p.terrain &&
            doodad_density_level() == p.doodads && render_scale_level() == p.render_scale)
            return i;
    }
    return -1;
}

bool ShellSettings::set_quality_preset(int preset) {
    if (preset < 0 || preset >= kPresetCount) return false;
    const Preset& p = kPresets[preset];
    bool ok = set_level(kShadowQualityKey, shadow_quality_levels(), p.shadows);
    ok = set_level(kShadowMapKey, shadow_map_levels(), p.shadow_map) && ok;
    ok = set_level(kTerrainQualityKey, terrain_quality_levels(), p.terrain) && ok;
    ok = set_level(kDoodadDensityKey, doodad_density_levels(), p.doodads) && ok;
    ok = set_level(kRenderScaleKey, render_scale_levels(), p.render_scale) && ok;
    return ok;
}

static render::RenderQuality quality_from(int shadows, int shadow_map, int terrain, int doodads, int render_scale) {
    render::RenderQuality q;
    q.shadows = render::ShadowQuality(ShellSettings::shadow_quality_levels()[std::size_t(shadows)].value);
    q.shadow_dim = std::uint32_t(ShellSettings::shadow_map_levels()[std::size_t(shadow_map)].value);
    q.terrain = render::TerrainQuality(ShellSettings::terrain_quality_levels()[std::size_t(terrain)].value);
    q.doodads = render::DoodadDensity(ShellSettings::doodad_density_levels()[std::size_t(doodads)].value);
    q.scale_pct = ShellSettings::render_scale_levels()[std::size_t(render_scale)].value;
    return q;
}

render::RenderQuality ShellSettings::scene_quality() const {
    render::RenderQuality q =
        quality_from(shadow_quality_level(), shadow_map_level(), terrain_quality_level(), doodad_density_level(), render_scale_level());
    const auto picked = [&](const char* key, int top) {
        const std::string v = get(key);
        if (v.empty()) return -1;
        return std::clamp(std::atoi(v.c_str()), 0, top);
    };
    if (!render::quality_terms_old()) {
        const int models = picked("gfx.models", 2), effects = picked("gfx.effects", 3), shaders = picked("gfx.shaders", 3);
        if (models >= 0) q.model_level = std::uint8_t(models);
        if (effects >= 0) q.effects_level = std::uint8_t(effects);
        if (shaders >= 0) q.shader_level = std::uint8_t(shaders);
    }
    if (!render::graphics_rows_old()) {
        const int texture = picked("gfx.texture", 3), lighting = picked("gfx.lighting", 3), post = picked("gfx.post", 3), ssao = picked("gfx.ssao", 3);
        const int films = picked("gfx.movies", 3), reflections = picked("gfx.reflections", 1), portraits = picked("gfx.portraits", 2);
        if (texture >= 0) q.texture_level = std::uint8_t(texture);
        if (lighting >= 0) q.lighting_level = std::uint8_t(lighting);
        if (post >= 0) q.post_level = std::uint8_t(post);
        if (ssao >= 0) q.ssao_level = std::uint8_t(ssao);
        if (films >= 0) q.film_level = std::uint8_t(films);
        if (reflections >= 0) q.reflections = reflections != 0;
        if (portraits >= 0) q.portraits = render::PortraitView(portraits);
    }
    if (!render::blob_shadow_old() && q.shadows == render::ShadowQuality::Off && picked("gfx.shadows", 3) == 0 && (shell::touch_shadow_row_old() || get("gfx.shadows") != "-1") && (shell::graphics_locks_old() || q.shader_level == 0)) q.blob_shadows = true;
    return q;
}

render::RenderQuality ShellSettings::preset_quality(int preset) {
    const Preset& p = kPresets[std::max(0, std::min(kPresetCount - 1, preset))];
    return quality_from(p.shadows, p.shadow_map, p.terrain, p.doodads, p.render_scale);
}

bool ShellSettings::apply_quality_spec(const std::string& spec, render::RenderQuality& q) {
    bool ok = true;
    std::size_t at = 0;
    while (at <= spec.size()) {
        std::size_t end = spec.find(',', at);
        if (end == std::string::npos) end = spec.size();
        std::string kv = spec.substr(at, end - at);
        at = end + 1;
        for (char& ch : kv) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        const std::size_t eq = kv.find('=');
        if (kv.empty()) continue;
        if (eq == std::string::npos) {
            ok = false;
            continue;
        }
        const std::string k = kv.substr(0, eq), v = kv.substr(eq + 1);
        auto pick = [&](const std::vector<Level>& levels, int& out) {
            for (std::size_t i = 0; i < levels.size(); ++i) {
                if (v == levels[i].token) {
                    out = levels[i].value;
                    return true;
                }
            }
            return false;
        };
        int val = 0;
        if (k == "preset") {
            bool hit = false;
            for (int i = 0; i < kPresetCount; ++i) {
                std::string n = kPresets[i].name;
                for (char& ch : n) ch = char(std::tolower(static_cast<unsigned char>(ch)));
                if (n == v) {
                    q = preset_quality(i);
                    hit = true;
                }
            }
            ok = hit && ok;
        } else if (k == "shadows" && pick(shadow_quality_levels(), val)) {
            q.shadows = render::ShadowQuality(val);
        } else if (k == "scale" && pick(render_scale_levels(), val)) {
            q.scale_pct = val;
        } else if (k == "shadowmap" && pick(shadow_map_levels(), val)) {
            q.shadow_dim = std::uint32_t(val);
        } else if (k == "terrain" && pick(terrain_quality_levels(), val)) {
            q.terrain = render::TerrainQuality(val);
        } else if (k == "doodads" && pick(doodad_density_levels(), val)) {
            q.doodads = render::DoodadDensity(val);
        } else {
            ok = false;
        }
    }
    return ok;
}

const std::vector<ShellSettings::Level>& ShellSettings::control_mode_levels() {
    static const std::vector<Level> k = {{"KeyboardMouse", "Keyboard + Mouse", 0}, {"Touch", "Touch", 1}};
    return k;
}

const std::vector<ShellSettings::Level>& ShellSettings::touch_layout_levels() {
    static const std::vector<Level> k = {{"DoubleTap", "Double tap", 0}, {"Classic", "Classic", 1}, {"Smart", "Smart", 2}};
    return k;
}

int ShellSettings::touch_pick_dp() const {
    const int dp = get_int(kTouchPickKey, omc::platform::kTouchPickDefault);
    return dp >= 0 && dp <= omc::platform::kTouchPickMax ? dp : omc::platform::kTouchPickDefault;
}

bool ShellSettings::set_touch_pick_dp(int dp) {
    return dp >= 0 && dp <= omc::platform::kTouchPickMax && set(kTouchPickKey, std::to_string(dp));
}

int ShellSettings::level(const char* key, const std::vector<Level>& levels, int dflt) const {
    const std::string v = get(key);
    for (std::size_t i = 0; i < levels.size(); ++i)
        if (v == levels[i].token) return int(i);
    return dflt;
}

bool ShellSettings::set_level(const char* key, const std::vector<Level>& levels, int index) {
    if (index < 0 || index >= int(levels.size())) return false;
    return set(key, levels[std::size_t(index)].token);
}

std::string ShellSettings::profile_name() const {
    const std::string n = get(kProfileNameKey);
    return n.empty() ? std::string("PLAYER") : n;
}
bool ShellSettings::set_profile_name(const std::string& n) { return set(kProfileNameKey, n); }
LobbyRace ShellSettings::profile_race() const {
    return LobbyRace(std::max(0, std::min(3, get_int(kProfileRaceKey, int(LobbyRace::Terran)))));
}
void ShellSettings::cycle_profile_race(int dir) {
    const int i = (int(profile_race()) + dir + 4) % 4;
    set(kProfileRaceKey, std::to_string(i));
}
void ShellSettings::record_match(bool won, bool drawn) {
    set(kProfileMatchesKey, std::to_string(get_int(kProfileMatchesKey, 0) + 1));
    if (won) set(kProfileWinsKey, std::to_string(get_int(kProfileWinsKey, 0) + 1));
    if (drawn) set(kProfileDrawsKey, std::to_string(get_int(kProfileDrawsKey, 0) + 1));
}

bool ShellSettings::achievement_earned(const std::string& id, long long* when) const {
    const std::string v = get("ach." + id);
    if (v.empty()) return false;
    if (when) *when = std::atoll(v.c_str());
    return true;
}
bool ShellSettings::earn_achievement(const std::string& id, long long when) {
    if (id.empty() || achievement_earned(id)) return false;
    if (!set("ach." + id, std::to_string(when))) return false;
    set("ach.count", std::to_string(get_int("ach.count", 0) + 1));
    return true;
}
long long ShellSettings::award_count(const std::string& term) const { return std::atoll(get("ach.term." + term).c_str()); }
void ShellSettings::keep_award_count(const std::string& term, long long n) {
    if (!term.empty() && n > award_count(term)) set("ach.term." + term, std::to_string(n));
}
int ShellSettings::achievements_earned() const { return get_int("ach.count", 0); }
void ShellSettings::log_match(const MatchRecord& m) {
    const auto clean = [](std::string s) {
        for (char& c : s)
            if (c == '|' || c == '\n' || c == '\r') c = ' ';
        return s;
    };
    const int n = get_int("match.count", 0);
    set("match." + std::to_string(n), std::to_string(m.when) + "|" + clean(m.type) + "|" + clean(m.result) + "|" + clean(m.map) + "|" + clean(m.players));
    set("match.count", std::to_string(n + 1));
    if (n >= 200) {
        const char* old = std::getenv("OMC_SETTINGS_CACHE_OLD");
        set("match." + std::to_string(n - 200), old && *old && *old != '0' ? "-" : "");
    }
}
std::vector<MatchRecord> ShellSettings::match_log() const {
    std::vector<MatchRecord> out;
    const int n = get_int("match.count", 0);
    for (int i = n - 1; i >= 0 && i >= n - 200; --i) {
        const std::string v = get("match." + std::to_string(i));
        std::size_t bar[4];
        std::size_t at = 0;
        int found = 0;
        for (; found < 4; ++found) {
            bar[found] = v.find('|', at);
            if (bar[found] == std::string::npos) break;
            at = bar[found] + 1;
        }
        if (found < 4) continue;
        const std::size_t end = v.find('|', at);
        MatchRecord m;
        m.when = std::atoll(v.c_str());
        m.type.assign(v, bar[0] + 1, bar[1] - bar[0] - 1);
        m.result.assign(v, bar[1] + 1, bar[2] - bar[1] - 1);
        m.map.assign(v, bar[2] + 1, bar[3] - bar[2] - 1);
        m.players.assign(v, at, end == std::string::npos ? std::string::npos : end - at);
        out.push_back(std::move(m));
    }
    return out;
}

bool ShellSettings::set_profile_race(LobbyRace r) { return set(kProfileRaceKey, std::to_string(int(r))); }
LobbyRace ShellSettings::opponent_race() const {
    return LobbyRace(std::max(0, std::min(3, get_int(kLobbyOpponentRaceKey, int(LobbyRace::Terran)))));
}
bool ShellSettings::set_opponent_race(LobbyRace r) { return set(kLobbyOpponentRaceKey, std::to_string(int(r))); }

ShellSettings::LastMatch ShellSettings::last_match() const {
    LastMatch m;
    m.outcome = get(kLastOutcomeKey);
    m.map = get(kLastMapKey);
    m.replay = get(kLastReplayKey);
    m.time = get(kLastTimeKey);
    const std::string races = get(kLastRacesKey);
    int a = 0, b = 0;
    if (std::sscanf(races.c_str(), "%d,%d", &a, &b) == 2) {
        m.race[0] = std::max(0, std::min(2, a));
        m.race[1] = std::max(0, std::min(2, b));
    }
    m.ticks = std::atoll(get(kLastTicksKey).c_str());
    if (m.ticks < 0) m.ticks = 0;
    m.tier = std::max(0, std::min(7, get_int(kLastTierKey, 0)));
    return m;
}

void ShellSettings::set_last_match(const LastMatch& m) {
    set(kLastOutcomeKey, m.outcome);
    set(kLastMapKey, m.map);
    set(kLastRacesKey, std::to_string(m.race[0]) + "," + std::to_string(m.race[1]));
    set(kLastTicksKey, std::to_string(m.ticks));
    set(kLastReplayKey, m.replay);
    set(kLastTimeKey, m.time);
    set(kLastTierKey, std::to_string(m.tier));
}

float ShellFx::hover(const std::string& key) const {
    auto it = hover_.find(key);
    return it == hover_.end() ? 0.0f : it->second;
}

void ShellFx::tick(float dt_ms, const std::string& now_hovered) {
    if (dt_ms < 0.0f) dt_ms = 0.0f;
    if (dt_ms > 100.0f) dt_ms = 100.0f;
    clock_ms += dt_ms;
    fade_ms = std::min(kFadeMs, fade_ms + dt_ms);
    if (now_hovered != hovered) {
        hovered = now_hovered;
        tip_ms = 0.0f;
        tip_key.clear();
    } else if (!hovered.empty()) {
        tip_ms += dt_ms;
        if (tip_ms >= kTipDelayMs) tip_key = hovered;
    }
    if (!hovered.empty()) hover_[hovered] = std::min(1.0f, hover_[hovered] + dt_ms / kHoverInMs);
    for (auto it = hover_.begin(); it != hover_.end();) {
        if (it->first != hovered) it->second -= dt_ms / kHoverOutMs;
        if (it->second <= 0.0f) it = hover_.erase(it);
        else ++it;
    }
    for (Toast& t : toasts_) t.ttl_ms -= dt_ms;
    toasts_.erase(std::remove_if(toasts_.begin(), toasts_.end(), [](const Toast& t) { return t.ttl_ms <= 0.0f; }),
                  toasts_.end());
}

bool ShellFx::settled() const {
    if (fade_ms < kFadeMs || !toasts_.empty()) return false;
    if (!hovered.empty() && tip_ms < kTipDelayMs + 1000.0f) return false;
    for (const auto& h : hover_)
        if (h.second != 1.0f || h.first != hovered) return false;
    return true;
}

float ShellFx::pulse() const {
    const float t = std::fmod(clock_ms, kPulseMs) / kPulseMs;
    return 0.5f - 0.5f * std::cos(t * 6.28318530718f);
}

void ShellFx::toast(std::string text, bool error) {
    for (Toast& t : toasts_)
        if (t.text == text) { t.ttl_ms = kToastMs; t.error = error; t.warning = false; return; }
    if (int(toasts_.size()) >= kMaxToasts) toasts_.erase(toasts_.begin());
    toasts_.push_back({std::move(text), kToastMs, error});
}

void ShellFx::hint(std::string text) {
    static const bool old = std::getenv("OMC_TOAST_HINT_OLD") != nullptr;
    toast(std::move(text), old);
}

void ShellFx::warn(std::string text) {
    static const bool old = std::getenv("OMC_TOAST_WARNING_OLD") != nullptr;
    toast(text, old);
    for (Toast& t : toasts_)
        if (t.text == text) t.warning = !old;
}

void ShellFx::focus_tab(int count, int dir) {
    if (count <= 0) { focus = -1; return; }
    if (focus < 0) focus = dir > 0 ? 0 : count - 1;
    else focus = (focus + dir + count) % count;
}

void ShellFx::focus_arrow(const std::vector<ui::Rect>& rects, int dx, int dy) {
    if (rects.empty()) { focus = -1; return; }
    if (focus < 0 || focus >= int(rects.size())) { focus = 0; return; }
    const ui::Rect& from = rects[std::size_t(focus)];
    const float fx = from.x + from.w * 0.5f, fy = from.y + from.h * 0.5f;
    int best = -1;
    float best_d = 0.0f;
    for (std::size_t i = 0; i < rects.size(); ++i) {
        if (int(i) == focus) continue;
        const ui::Rect& r = rects[i];
        const float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
        const float ddx = cx - fx, ddy = cy - fy;
        const float along = ddx * float(dx) + ddy * float(dy);
        if (along <= 0.5f) continue;
        const float across = std::fabs(ddx * float(dy)) + std::fabs(ddy * float(dx));
        const float d = along + across * 2.0f;
        if (best < 0 || d < best_d) { best = int(i); best_d = d; }
    }
    if (best >= 0) focus = best;
}

ShellKeys ShellKeys::read(const render::InputState& in) {
    ShellKeys k;
    for (const std::string& t : in.key_tokens) {
        if (t == "Tab") { if (in.shift) k.shift_tab = true; else k.tab = true; }
        else if (t == "Space") k.space = true;
        else if (t == "Backspace") k.backspace = true;
        else if (t == "PageUp") k.page_up = true;
        else if (t == "PageDown") k.page_down = true;
        else if (t == "Home") k.home = true;
        else if (t == "End") k.end = true;
        else if (t == "Delete") k.del = true;
        else if (t == "F5") k.f5 = true;
    }
    k.escape = in.quit;
    k.shift = in.shift;
    k.ctrl_v = in.key_ctrl && (in.key_char == 'V' || in.key_char == 'v');
    k.ctrl_r = in.key_ctrl && (in.key_char == 'R' || in.key_char == 'r');
    for (char ch : in.text)
        if (ch >= 0x20 && ch < 0x7F) k.text.push_back(ch);
    k.left = in.key_pan_left;
    k.right = in.key_pan_right;
    k.up = in.key_pan_up;
    k.down = in.key_pan_down;
    k.letter = k.typed = in.key_char;
    for (const std::string& t : in.key_again) {
        if (t == "Backspace") k.backspace = true;
        if (t.size() == 1 && !k.typed) k.typed = t[0];
    }
    for (const std::string& t : in.key_tokens)
        if (t == "Enter" || t == "Return") k.enter = true;
    return k;
}

bool ShellKeys::any() const {
    return tab || shift_tab || enter || space || backspace || page_up || page_down || home || end || del || f5 || ctrl_v || ctrl_r ||
           letter != 0 || typed != 0 || !text.empty();
}

const char* shell_tooltip(const std::string& key) {
    struct Tip { const char* key; const char* text; };
    static const Tip kTips[] = {
        {"MultiplayerButton -> Versus AI", "Play: a 1v1 melee against the computer, a custom map, or a replay."},
        {"PlayButton", "Straight into the melee lobby."},
        {"FindMatchButton", "Versus A.I.: pick the map, the races and the difficulty, then start."},
        {"CustomButton", "Custom game: browse every map the install ships and any folder of your own."},
        {"ReplayButton", "Replays: watch a recorded match at its recorded seed."},
        {"ProfileButton", "Profile: your name, emblem, preferred race and match record."},
        {"menu/Options", "Options: gameplay, sound, video and hotkeys. Changes apply at once."},
        {"Credits entry", "Who made this client."},
        {"Quit game", "Leave the client (asks first)."},
        {"Confirm quit", "Close the client now."},
        {"Cancel quit", "Stay."},
        {"START GAME", "Lock the slots and load the match (Space)."},
        {"LEAVE LOBBY", "Back to the main menu (Esc)."},
        {"Maps Folder...", "Point the lobby at a folder of your own .SC2Map files; the install's maps stay."},
        {"Prev", "Previous page of maps (Page Up / wheel)."},
        {"Next", "Next page of maps (Page Down / wheel)."},
        {"Player race", "Your race. Random is drawn once, from the match seed."},
        {"AI race", "The computer's race. Random is drawn once, from the match seed."},
        {"AI difficulty", "Very Easy .. Elite: the game's own tiers (worker delay, APM, retreat)."},
        {"Game speed", "Slower .. Faster: how many sim ticks a real second buys. Ladder melee runs at Faster."},
        {"CreateButton", "Open the lobby with this map selected."},
        {"BackButton", "Back (Esc)."},
        {"HotkeysButton", "The hotkey editor."},
        {"CancelButton", "Close (Esc). Every change was applied and saved already."},
        {"rail/Engine", "The settings this client honours: sound buses, unit life bars, game speed, hotkey profile, display."},
        {"opt/sound.master", "Master Volume: every bus at once."},
        {"opt/sound.music", "Music bus."},
        {"opt/sound.effects", "Sound Effects: combat, build, death, movement, spells."},
        {"opt/sound.voice", "Voices: unit responses and dialogue."},
        {"opt/sound.ui", "Interface Sounds: buttons and alerts."},
        {"opt/sound.ambient", "Ambient Sounds: the map and its doodads."},
        {"opt/gameplay.unit_status", "Show Unit Life Bars: Normal (Alt reveals), Targeting, Selected, Damaged, Always."},
        {"opt/gameplay.game_speed", "Game Speed for the next match (also the in-game + / - keys)."},
        {"opt/hotkey.profile", "Hotkey profile: Standard, Grid, Classic and their left-handed forms."},
        {"opt/display.mode", "Display Mode: applied when the window is next created."},
        {"opt/display.vsync", "Vertical Sync: on = FIFO present, off = mailbox / immediate."},
        {"opt/display.ui_scale", "UI scale 0.75 .. 1.50: nudges the reference height every panel is solved against."},
        {"Profile name", "Type letters to rename; Backspace deletes."},
        {"Profile race", "The race the lobby offers you first."},
        {"Watch replay", "Play the selected recording."},
        {"WATCH", "Play the selected recording."},
    };
    for (const Tip& t : kTips)
        if (key == t.key) return t.text;
    return "";
}

}
