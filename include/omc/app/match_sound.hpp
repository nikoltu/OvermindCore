#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "omc/app/alerts.hpp"
#include "omc/app/melee_audio.hpp"
#include "omc/data/sound_events.hpp"
#include "omc/render/audio_sink.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

struct CameraRig;
struct MatchContext;

struct MatchSound {
    struct MusicState {
        std::string soundtrack_id;
        std::string sound_id;
        std::string next;
        float delay_min = 0.0f, delay_max = 0.0f;
        float wait_s = 0.0f;
        int voice = -1;
        bool playing = false;
        int requests = 0;
        std::string last_request;
        bool continuous = true;
    };

    MusicState music;
    bool script_music = false;
    bool music_paused = false;

    std::unique_ptr<MeleeAudio> speaker;
    render::AudioSink cues;
    AlertWatcher alerts;
    std::string last_alert;
    std::string last_effect;
    std::string last_error;

    std::vector<std::uint8_t> unit_known;
    std::vector<std::uint8_t> unit_alive;
    std::vector<sim::Fixed> unit_cooldown;
    bool units_seeded = false;
    std::uint32_t select_lead = sim::kNoTarget;
    int select_repeat = 0;

    int jump_voice = -1;
    std::string jump_track;

    static std::string race_music_id(const MatchContext& ctx, int race);
    static std::string alert_sound_id(const MatchContext& ctx, int race, AlertKind kind, const std::string& alert_override = std::string());
    static std::string error_sound_id(const MatchContext& ctx, int race, sim::CmdError e);
    static bool audible(const MatchContext& ctx, const sim::Unit& u);

    void play(const std::string& sound_id);
    void play_alert(const std::string& sound_id);
    void play_effect(const std::string& sound_id);
    void play_error(const std::string& sound_id);
    int play_voice(const std::string& key, const std::vector<std::uint8_t>& ogg);
    void stop_voice(int voice);

    void start_music(const MatchContext& ctx, const std::string& soundtrack_id);
    void start_victory_music(const MatchContext& ctx, int race);
    bool set_script_music(const MatchContext& ctx, const std::string& soundtrack_id, bool paused);
    void tick_music(const MatchContext& ctx, float dt_s);
    void mix(bool victory);

    void play_unit_events(const MatchContext& ctx, const CameraRig& camera, bool ticked);
    void play_order(const MatchContext& ctx, const CameraRig& camera, std::uint32_t unit_id, data::UnitEvent ev, float gain);
    void play_selection(const MatchContext& ctx, const CameraRig& camera, std::uint32_t lead, bool clicked);

private:
    void observe_units(const MatchContext& ctx, const CameraRig& camera, std::vector<std::uint32_t>& played);
};

}
