#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

#include "omc/audio/mixer.hpp"
#include "omc/campaign/mission_script.hpp"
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
        double s = lengths->seconds(sound, variation);
        if (s <= 0.0) {
            audio::WavData wav;
            if (audio::decode_wav(lengths->bytes(sound, variation), wav) && wav.rate) s = double(wav.frames()) / double(wav.rate);
        }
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

void MissionScript::mute_heard_again(bool muted) {
    if (!heard_) return;
    for (const auto& [player, channel] : natives_.muted_channels) mute_heard(player, channel, muted);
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
    if (scene_.seq && !scene_.path.empty() && tick >= scene_.start_tick + scene_.length) scene_.path.clear();
    if (!heard_) return;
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
    if (const std::int32_t id = heard_->play(how)) heard_ids_[played] = id;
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
