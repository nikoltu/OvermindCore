#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/alerts.hpp"
#include "omc/app/melee_audio.hpp"
#include "omc/data/sound_events.hpp"
#include "omc/render/audio_sink.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

struct CameraRig;
struct MatchContext;
struct MatchScene;

struct ClipTrace {
    std::vector<std::map<std::string, std::pair<int, std::uint32_t>>> seen;
    std::size_t lines = 0;
    std::string last;
    void note(const MatchScene& scene, const sim::World& world, double now_ms);

private:
    void tell(double now_ms, std::size_t unit, const std::string& type, const std::string& what);
};

struct MatchSound {
    struct MusicState {
        std::string soundtrack_id;
        int cue = -1;
        std::string sound_id;
        std::string next;
        float delay_min = 0.0f, delay_max = 0.0f;
        float wait_s = 0.0f;
        int voice = -1;
        bool playing = false;
        int requests = 0;
        std::string last_request;
        bool asked = false;
        bool continuous = true, unbroken = false;
        int leaving = -1;
        int queued = -1;
        bool ahead_known = false;
        std::string ahead;
        float ahead_wait = 0.0f;
        bool paused = false;
        bool held = false;
        bool bed = false;
        std::uint64_t plays = 0;
    };

    struct ScriptTrack {
        std::string soundtrack;
        bool paused = false, fade = false;
        int cue = -1;
        std::uint64_t plays = 0;
        bool bed = false, unbroken = false;
    };

    MusicState music;
    MusicState ambience;
    bool script_music = false;

    std::unique_ptr<MeleeAudio> speaker;
    std::map<std::string, float> levels;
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

    int speech = -1;
    int alert_voice = -1;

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
    int play_line(const std::string& sound, const std::vector<MeleeAudio::SoundRead>& reads);
    void stop_voice(int voice);
    double played_seconds(int voice) const;

    void start_music(const MatchContext& ctx, const std::string& soundtrack_id, int cue = -1) { start_track(ctx, music, soundtrack_id, cue); }
    void start_victory_music(const MatchContext& ctx, int race);
    bool set_script_music(const MatchContext& ctx, const ScriptTrack& asked);
    void tick_music(const MatchContext& ctx, float dt_s);
    void tick_track(const MatchContext& ctx, MusicState& m, float dt_s);
    void mix(bool victory);

    std::map<std::string, std::map<std::string, std::string>> event_actors;
    std::string event_sound_actor(const data::Catalog& cat, const std::string& unit, const std::string& event);
    std::set<std::string> event_data_told;
    std::string last_event_sound;
    std::vector<int> event_voices;
    void keep_event_voice(bool played);
    bool stop_event_sounds(const std::string& message);
    ClipTrace clip_trace;
    bool play_event_data(const data::Catalog& cat, const std::string& unit, const std::string& event, const std::string& sound, float distance,
                         float pan);
    void play_unit_events(const MatchContext& ctx, const CameraRig& camera, bool ticked, bool in_room = false);
    void play_order(const MatchContext& ctx, const CameraRig& camera, std::uint32_t unit_id, data::UnitEvent ev, float gain);
    void play_selection(const MatchContext& ctx, const CameraRig& camera, std::uint32_t lead, bool clicked);

private:
    void start_track(const MatchContext& ctx, MusicState& m, const std::string& soundtrack_id, int cue);
    void hold_track(MusicState& m, bool fade);
    bool free_track(MusicState& m, bool go_on, bool fade);
    void look_ahead(const MatchContext& ctx, MusicState& m);
    void drop_track(MusicState& m);
    float pause_after_piece(const MusicState& m) const;
    void observe_units(const MatchContext& ctx, const CameraRig& camera, std::vector<std::uint32_t>& played);
};

void tell_noises(MatchScene& scene, const std::function<void(std::uint32_t, const std::string&, const std::string&)>& tell);

}
