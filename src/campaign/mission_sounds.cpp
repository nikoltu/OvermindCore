#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>

#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/room_noises.hpp"
#include "omc/campaign/script_sounds.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

bool sounds_old() {
    const char* e = std::getenv("OMC_STORY_SOUNDS_OLD");
    return e && *e && *e != '0';
}

struct InstallSounds : ScriptSoundSource {
    explicit InstallSounds(std::shared_ptr<SoundLengths> s) : lengths(std::move(s)) {}
    std::shared_ptr<SoundLengths> lengths;

    int variations(const std::string& sound) override { return int(lengths->files(sound).size()); }
    std::int64_t length(const std::string& sound, int variation) override {
        const double s = lengths->any_seconds(sound, variation);
        return std::int64_t(std::llround(std::max(0.0, s) * double(kSoundSecond)));
    }
    std::string channel(const std::string& sound) override { return lengths->attr(sound, "Category"); }
    bool loops(const std::string& sound) override { return lengths->attr(sound, "LoopCount") == "-1"; }
};

sim::Fixed percent(double v) { return sim::Fixed::from_double(std::clamp(v, 0.0, 400.0) / 100.0); }

}

void MissionScript::attach_sounds(const std::shared_ptr<SoundLengths>& lengths) {
    if (!lengths || sounds_old()) return;
    sound_source_ = std::make_shared<InstallSounds>(lengths);
    heard_ = std::make_shared<ScriptSounds>(*sound_source_);
    mute_heard_again(true);
}

bool MissionScript::mute_heard(int player, int channel, bool muted) {
    static const std::string prefix = "c_soundCategory";
    bool named = false;
    for (const script::GlobalInfo& g : rt_.vm().program().globals) {
        if (g.name.size() <= prefix.size() || g.name.compare(0, prefix.size(), prefix) != 0) continue;
        const Value* v = rt_.vm().global(g.name);
        if (!v || v->i != channel) continue;
        named = true;
        if (heard_) heard_->set_channel_muted(player_bit(player), g.name.substr(prefix.size()), muted);
    }
    return named;
}

bool MissionScript::level_heard(int player, int channel, double volume, double seconds) {
    static const std::string prefix = "c_soundCategory";
    if (!heard_ || native_switch("OMC_CHANNEL_VOLUME_OLD")) return false;
    for (const script::GlobalInfo& g : rt_.vm().program().globals) {
        if (g.name.size() <= prefix.size() || g.name.compare(0, prefix.size(), prefix) != 0) continue;
        if (const Value* v = rt_.vm().global(g.name); v && v->i == channel)
            heard_->set_channel_volume(player_bit(player), g.name.substr(prefix.size()), percent(std::clamp(volume, 0.0, 100.0)), std::int64_t(std::llround(std::max(0.0, seconds) * double(kSoundSecond))));
    }
    return true;
}

void MissionScript::mute_heard_again(bool muted) {
    if (!heard_) return;
    for (const auto& [at, v] : natives_.channels) level_heard(at.first, at.second, v.to * 100.0, 0.0);
    for (const auto& [player, channel] : natives_.muted_channels) mute_heard(player, channel, muted);
}

void MissionScript::start_room_noises(bool again) {
    ActorRefs& refs = natives_.refs;
    const auto& units = world_.units();
    if (heard_ && !heard_->noises().empty())
        heard_->end_noises([&](const SoundNoise& n) { return n.host > 0 && (std::size_t(n.host) > units.size() || !units[std::size_t(n.host - 1)].alive); });
    if (!cat_ || global_refs_old() || (refs.begun && refs.units == units.size())) return;
    BirthRoom in{cat_, heard_.get(), room_.whole_map, again};
    BirthLog told;
    const bool first = !refs.begun;
    refs.begun = true;
    if (first)
        for (const auto& [id, type] : std::map<int, std::string>(doodads_.begin(), doodads_.end()))
            if (const auto at = doodad_pos_.find(id); at != doodad_pos_.end())
                bear_actors(in, refs, {-std::int64_t(id), type, sim::Fixed::from_double(at->second[0]), sim::Fixed::from_double(at->second[1]), 0.0}, told);
    for (std::size_t k = std::exchange(refs.units, units.size()); k < units.size(); ++k) {
        const sim::Unit& u = units[k];
        if (!u.alive || u.catalog_id.empty()) continue;
        const double facing = (u.attributes & sim::kAttrStructure) != 0 && !u.flying ? double(cat_->unit_facing_radians(u.catalog_id)) : u.facing.to_double();
        bear_actors(in, refs, {unit_handle(std::uint32_t(k)), u.catalog_id, u.x, u.y, facing}, told);
    }
    if (again) {
        if (heard_) heard_->end_noises([](const SoundNoise& n) { return n.host == 0; });
        return;
    }
    if (first)
        for (const std::string& name : rt_.vm().program().strings)
            if (!global_actor(name).empty() && !refs.find(name)) told.emplace_back("noise_missing", global_actor(name) + " is named by the script and set by no actor at the start");
    for (const auto& [kind, text] : told) rt_.log(kind, text);
}

void MissionScript::bind_sound_mute() {
    bind_room("SoundChannelMute", [this](NativeCall& c) {
        const auto* g = rt_.vm().as<script::PlayerGroupObj>(c.i(0));
        const std::int64_t channel = c.i(1);
        if (!g || channel < 0 || channel >= 64) return Value{};
        for (int p : g->players) {
            if (c.b(2)) natives_.muted_channels.insert({p, int(channel)});
            else natives_.muted_channels.erase({p, int(channel)});
            if (!mute_heard(p, int(channel), c.b(2))) note_unsupported("SoundChannelMute channel " + std::to_string(channel));
        }
        return Value{};
    });
}

void MissionScript::step_sounds(std::int64_t tick) {
    start_room_noises(false);
    if (scene_.seq && !scene_.path.empty() && tick >= scene_.start_tick + scene_.length) scene_.path.clear();
    if (!heard_) return;
    for (const NoiseWord& word : std::exchange(natives_.noise_words, {})) heard_->tell_noise(word.host, word.actor, word.message);
    heard_->advance(kSoundSecond / script::Vm::kTicksPerSecond);
    SoundEvent ignored;
    while (heard_->next_event(ignored)) {
    }
}

void MissionScript::hear_sound(const std::string& native, NativeCall& c, std::int64_t played) {
    if (sounds_old()) return;
    const SoundLinkObj* link = rt_.vm().as<SoundLinkObj>(c.i(0));
    if (!link) return;
    const bool scene_file = native == "SoundPlaySceneFile" && c.argc > 3;
    if (scene_file) {
        scene_.path = c.s(2);
        scene_.camera = c.s(3);
        scene_.sound = played;
        scene_.start_tick = rt_.vm().now();
        scene_.length = played_sounds_[std::size_t(played - 1)].length;
        ++scene_.seq;
        rt_.log("scene", scene_.path);
    }
    if (!heard_) return;
    SoundPlay how;
    how.sound = link->sound;
    how.variation = link->index >= 0 ? link->index : -1;
    const std::size_t group = scene_file ? 1 : 2;
    if (std::size_t(c.argc) > group)
        if (const auto* g = rt_.vm().as<script::PlayerGroupObj>(c.i(group))) {
            how.players = 0;
            for (const auto p : g->players) how.players |= player_bit(int(p));
        }
    if (!scene_file && native.rfind("SoundPlayScene", 0) != 0 && c.argc >= 5) {
        how.volume = percent(c.f(c.argc - 2));
        how.offset = std::int64_t(std::llround(std::max(0.0, c.f(c.argc - 1)) * double(kSoundSecond)));
    }
    const std::int32_t id = heard_->play(how);
    if (!id) return;
    heard_ids_[played] = id;
    if (scene_file) heard_->note_waited(id);
}

void MissionScript::prepare_sounds() {
    if (sounds_) sounds_->read_ahead(rt_.vm().program().strings);
}

std::vector<SoundRead> MissionScript::voice_readers(const std::string& sound, int variation) const {
    std::vector<SoundRead> out;
    const int all = sounds_ ? int(sounds_->files(sound).size()) : 0;
    const int first = variation >= 0 && variation < all ? variation : 0;
    for (int k = 0; k < all; ++k) out.push_back([from = sounds_, sound, i = (first + k) % all] { return from->bytes(sound, i); });
    return out;
}

void MissionScript::note_sound_wait(std::int64_t played) {
    const auto it = heard_ids_.find(played);
    if (heard_ && it != heard_ids_.end()) heard_->note_waited(it->second);
}

void MissionScript::stop_heard(std::int64_t played, bool fade) {
    if (scene_.sound == played) scene_.path.clear();
    const auto it = heard_ids_.find(played);
    if (!heard_ || it == heard_ids_.end()) return;
    heard_->stop(it->second, fade ? kSoundSecond / 2 : 0);
    heard_ids_.erase(it);
}

void MissionScript::volume_heard(std::int64_t played, double volume) {
    const auto it = heard_ids_.find(played);
    if (heard_ && it != heard_ids_.end()) heard_->set_volume(it->second, percent(volume));
}

void MissionScript::bind_story_sounds() {
    if (sounds_old()) return;
    script::Vm& vm = rt_.vm();
    auto bind = [&](const char* name, script::NativeFn fn) {
        if (!vm.bound(name)) vm.bind_since(script::kRunVersion, name, std::move(fn));
    };
    bind("SoundLengthQuery", [](NativeCall&) { return Value{}; });
    bind("SoundLengthQueryWait", [](NativeCall&) { return Value{}; });
    bind("SoundLinkId", [this](NativeCall& c) {
        const SoundLinkObj* l = rt_.vm().as<SoundLinkObj>(c.i(0));
        return Value::of_string(l ? l->sound + "/" + std::to_string(l->index) : std::string());
    });
    bind("SoundSetReverb", [this](NativeCall& c) {
        rt_.log("reverb", c.s(0));
        if (room_rules_) {
            room_.echo = c.s(0);
            room_.echo_blend = c.argc > 1 ? std::max(c.f(1), 0.0) : 0.0;
        }
        return Value{};
    });
    bind("SoundStopAllModelSounds", [](NativeCall&) { return Value{}; });
    bind("SoundStopAllTriggerSounds", [this](NativeCall& c) {
        scene_.path.clear();
        if (heard_) heard_->stop_all(c.argc > 0 && c.b(0) ? kSoundSecond / 2 : 0);
        heard_ids_.clear();
        return Value{};
    });
    bind("TransmissionClearGroup", [](NativeCall&) { return Value{}; });
    bind("TransmissionSetOption", [](NativeCall&) { return Value{}; });
}

}
