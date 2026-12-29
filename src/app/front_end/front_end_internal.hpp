#pragma once

#include "omc/app/front_end.hpp"

namespace omc::app {

inline const char* const kArenaLabel = "Synthetic Arena (72x72)  [built-in, no cliffs]";

inline const char* const kNoArenaLabel = "No map selected";

inline bool shell_v1() {
    static const bool v1 = std::getenv("OMC_SHELL_V1") != nullptr;
    return v1;
}

inline std::string& boot_screen_request() {
    static std::string name;
    return name;
}

inline constexpr int kActWatch = 20, kReplayRow0 = 100000;

inline constexpr int kActStart = 1, kActBack = 2, kActMapsFolder = 3, kActScrollUp = 4,
              kActScrollDown = 5, kActP0Race = 10, kActP1Race = 11, kMapRow0 = 100;

inline constexpr int kActAiDiff = 12, kActSpeed = 13, kActQuit = 30, kActQuitYes = 31, kActQuitNo = 32,
              kActProfileName = 40, kActProfileRace = 41, kActOptRail0 = 200, kActOptEngine = 250,
              kActOptRow0 = 300;

inline constexpr const char* kRailNames[] = {"GAMEPLAY", "GRAPHICS", "VIDEO",    "SOUND",  "VOICE",
                                      "INPUT",    "HOTKEYS",  "COLOR",    "LANGUAGE", "OBSERVER",
                                      "SOCIAL",   "STEREOSCOPIC", "ENGINE"};

inline constexpr int kRailCount = int(sizeof(kRailNames) / sizeof(kRailNames[0]));

inline constexpr int kRailHotkeys = 6, kRailEngine = kRailCount - 1;

struct EngineRow {
    enum class Kind { Slider, Pulldown, Toggle };
    const char* key;
    const char* label;
    Kind kind;
};

inline const std::vector<EngineRow>& engine_rows() {
    static const std::vector<EngineRow> k = {
        {"opt/sound.master", "Master Volume", EngineRow::Kind::Slider},
        {"opt/sound.music", "Music", EngineRow::Kind::Slider},
        {"opt/sound.effects", "Sound Effects", EngineRow::Kind::Slider},
        {"opt/sound.voice", "Voices", EngineRow::Kind::Slider},
        {"opt/sound.ui", "Interface Sounds", EngineRow::Kind::Slider},
        {"opt/sound.ambient", "Ambient Sounds", EngineRow::Kind::Slider},
        {"opt/gameplay.unit_status", "Show Unit Life Bars", EngineRow::Kind::Pulldown},
        {"opt/gameplay.game_speed", "Game Speed", EngineRow::Kind::Pulldown},
        {"opt/hotkey.profile", "Hotkey Profile", EngineRow::Kind::Pulldown},
        {"opt/display.mode", "Display Mode", EngineRow::Kind::Pulldown},
        {"opt/display.vsync", "Vertical Sync", EngineRow::Kind::Toggle},
        {"opt/display.ui_scale", "UI Scale", EngineRow::Kind::Slider},
    };
    return k;
}

inline constexpr int kMapPhases = 6;

inline constexpr std::size_t kNeutralParts = 4;

inline bool load_plan_old() {
    static const bool old = std::getenv("OMC_LOAD_PLAN_OLD") != nullptr;
    return old;
}

struct MatchStart {
    bool synthetic = false, saved_mission = false, mission_world = false;
    std::string mission_path;
    std::uint32_t revision = 0;
    MeleeSetup setup;
    const formats::Model* ground = nullptr;
    float map_w = 0, map_h = 0;
    const sim::NavGrid* nav = nullptr;
    const sim::TerrainMap* placement = nullptr;
    float playable_x0 = -1.0f, playable_y0 = -1.0f, playable_x1 = -1.0f, playable_y1 = -1.0f;
    std::vector<float> tiers;
    float z_offset = 0.0f;
    std::unique_ptr<MeleeGame> game;
    std::shared_ptr<MissionMatch> mission;
};

}
