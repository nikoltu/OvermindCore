#include <algorithm>
#include <cstdio>
#include <utility>

#include "omc/app/match_scene.hpp"
#include "omc/app/match_sound.hpp"
#include "omc/core/env_once.hpp"
#include "omc/core/install_ids.hpp"
#include "omc/data/actor_model.hpp"
#include "omc/data/audio.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app {

int MeleeAudio::play_sound_at(const std::string& sound_id, float gain, float distance, float pan) {
    if (!bound()) return 0;
    if (const data::Sound* def = audio_cat_->sound(sound_id); def && !(def->mode && *def->mode == "2D")) {
        if (distance >= 0.0f && !def->rolloff.empty()) gain *= data::rolloff_gain(*def, distance);
        if (gain <= 0.0f) return 0;
        pending_pan_ = pan;
    }
    const int voices = play_sound(sound_id, gain);
    pending_pan_ = 0.0f;
    return voices;
}

float MeleeAudio::noise_gain(const std::string& sound_id, float distance) const {
    const data::Sound* def = audio_cat_ ? audio_cat_->sound(sound_id) : nullptr;
    if (!def) return 1.0f;
    const float own = def->volume ? volume_db_pair_to_gain(*def->volume) : 1.0f;
    return distance < 0.0f || (def->mode && *def->mode == "2D") ? own : own * data::rolloff_gain(*def, distance);
}

std::string MatchSound::event_sound_actor(const data::Catalog& cat, const std::string& unit, const std::string& event) {
    if (OMC_ENV_ONCE("OMC_UNIT_EVENT_SOUND_OLD") || unit.empty()) return {};
    const auto known = event_actors.find(unit);
    std::map<std::string, std::string>& named = known != event_actors.end() ? known->second : event_actors[unit];
    if (known == event_actors.end())
        if (const std::string actor = data::unit_actor_id(cat, unit); !actor.empty())
            for (const core::XmlNode& n : cat.resolved("CActorUnit", actor))
                if (n.name == "EventDataSound") named[n.attr_or("Name", "")] = n.attr_or("Actor", "");
    const auto found = named.find(event);
    return found == named.end() ? std::string() : found->second;
}

bool MatchSound::play_event_data(const data::Catalog& cat, const std::string& unit, const std::string& event, const std::string& sound,
                                 float distance, float pan) {
    const std::string actor = event_sound_actor(cat, unit, event);
    if (actor.empty()) return false;
    const char* why = sound.empty() ? "event without data" : !cat.find("CSound", sound) ? "no such sound" : !cat.find("CActorSound", actor) ? "no such sound actor" : nullptr;
    if (why) {
        if (event_data_told.insert(unit + "|" + event + "|" + sound).second && OMC_ENV_ONCE("OMC_SOUND_TRACE"))
            std::fprintf(stderr, "[event sound] %s '%s' data '%s' actor %s: %s\n", unit.c_str(), event.c_str(), sound.c_str(), actor.c_str(), why);
        return true;
    }
    last_event_sound = sound;
    if (speaker) keep_event_voice(speaker->play_sound_at(sound, 1.0f, distance, pan) > 0);
    return true;
}

void MatchSound::keep_event_voice(bool played) {
    if (!speaker || !played || speaker->last_voice_id() < 0) return;
    event_voices.erase(std::remove_if(event_voices.begin(), event_voices.end(), [this](int v) { return !speaker->voice_active(v); }), event_voices.end());
    event_voices.push_back(speaker->last_voice_id());
}

bool MatchSound::stop_event_sounds(const std::string& message) {
    if (OMC_ENV_ONCE("OMC_EVENT_SOUND_STOP_OLD") || message != std::string("Signal ") + install_ids::kEventSoundStop) return false;
    for (const int v : std::exchange(event_voices, {})) stop_voice(v);
    return true;
}

void tell_noises(MatchScene& scene, const std::function<void(std::uint32_t, const std::string&, const std::string&)>& tell) {
    const auto say = [&](std::uint32_t unit, const render::ActorEventRule& r) {
        std::string message = r.verb;
        for (const std::string& a : r.args) message += " " + a;
        if (tell) tell(unit, r.target, message);
    };
    for (std::size_t i = 0; i < scene.driver.actors.size(); ++i)
        for (const render::ActorEventRule& r : std::exchange(scene.driver.actors[i].sounds_sent, {})) say(std::uint32_t(i), r);
    for (const auto& [unit, r] : std::exchange(scene.fx_host.sounds_sent, {})) say(unit, r);
}

void ClipTrace::note(const MatchScene& scene, const sim::World& world, double now_ms) {
    const auto& actors = scene.driver.actors;
    if (seen.size() < actors.size()) seen.resize(actors.size());
    for (std::size_t i = 0; i < actors.size() && i < world.units().size(); ++i) {
        const render::ActorInstance& a = actors[i];
        const std::string& type = world.units()[i].catalog_id;
        std::map<std::string, std::pair<int, std::uint32_t>> now;
        for (const render::AnimSlot& s : a.slots) {
            now[s.name] = {s.sequence, s.play};
            const auto had = seen[i].find(s.name);
            if (!a.model || s.sequence < 0 || std::size_t(s.sequence) >= a.model->sequences.size()) continue;
            if (had != seen[i].end() && had->second == now[s.name]) continue;
            std::string line = "clip '" + a.model->sequences[std::size_t(s.sequence)].name + "' slot '" + s.name + "' asked";
            for (const std::string& p : s.props) line += " " + p;
            tell(now_ms, i, type, line);
        }
        seen[i].swap(now);
        for (const formats::M3Event& e : a.last_events) tell(now_ms, i, type, "event '" + e.name + "' data '" + e.data + "'");
    }
}

void ClipTrace::tell(double now_ms, std::size_t unit, const std::string& type, const std::string& what) {
    lines += 1;
    last = what;
    std::fprintf(stderr, "[clip] %.0f unit %zu %s %s\n", now_ms, unit, type.c_str(), what.c_str());
}

}
