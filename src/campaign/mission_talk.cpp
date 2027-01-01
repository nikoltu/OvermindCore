#include <algorithm>
#include <cstdlib>
#include <string>

#include "omc/campaign/conversation_data.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/script/script_math.hpp"
#include "omc/script/state.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

constexpr int kSkipByLine = 2;

static std::string speaker_name(const std::string& key) {
    const std::size_t bar = key.find('|');
    return bar == std::string::npos ? key : key.substr(bar + 1);
}

struct MissionScript::Talk : ConversationHost {
    explicit Talk(MissionScript& m) : ms(m) {}

    MissionScript& ms;
    ConversationPlayer player{*this};
    std::set<std::string> defined;
    std::vector<std::pair<std::uint32_t, std::int32_t>> waiting;
    std::vector<PortraitTalk> coming;

    void announce(const ConversationNode& n) {
        if (!n.sound.empty()) {
            coming.push_back({n.speaker, {}, n.animation, 0, n.sound});
            if (ms.sounds_) ms.sounds_->prepare(n.sound, 0);
        }
        for (const ConversationNode& child : n.children) announce(child);
    }

    bool define(const std::string& id) {
        if (player.defined(id)) return true;
        ConversationNode root;
        std::string error;
        const std::size_t known = coming.size();
        if (!ms.talk_defs_ || !ms.talk_defs_->build(id, root) || (announce(root), !player.define(id, std::move(root), error))) {
            coming.resize(known);
            ms.note_unsupported("conversation " + id + (error.empty() ? std::string(" not found") : " " + error));
            return false;
        }
        defined.insert(id);
        return true;
    }

    bool check(const ConversationTest& t) override {
        if (t.args.size() < 3) return true;
        const int have = ms.conversation_value(t.args[0]), want = std::atoi(t.args[2].c_str());
        const std::string& op = t.args[1];
        if (op == "GreaterEqual") return have >= want;
        if (op == "LessEqual") return have <= want;
        if (op == "Greater") return have > want;
        if (op == "Less") return have < want;
        if (op == "NotEqual") return have != want;
        return have == want;
    }

    void act(const ConversationAct& a) override {
        if (a.args.size() < 3) return;
        const int n = std::atoi(a.args[2].c_str());
        ms.set_conversation_value(a.args[0], a.args[1] == "Add" ? ms.conversation_value(a.args[0]) + n : n);
    }

    std::int64_t sound_ticks(const std::string& sound) override {
        const double s = ms.sounds_ ? ms.sounds_->seconds(sound, 0) : 0.0;
        return s > 0 ? script::whole_number(s * script::Vm::kTicksPerSecond) + 1 : script::Vm::kTicksPerSecond * 3;
    }

    void line_started(const ConversationCue& c) override {
        if (!native_switch("OMC_LINE_CAMERA_OLD")) ms.show_line_camera(c, player.cameras());
        if (c.text.empty() && c.sound.empty()) return;
        const ConversationIndex* who = ms.conv_ && !c.speaker.empty() ? ms.conv_->index("Characters|" + c.speaker) : nullptr;
        Transmission t;
        t.start_tick = c.start_tick;
        t.end_tick = c.end_tick;
        if (who)
            if (const std::string* n = ms.rt_.external(who->name)) t.speaker = *n;
        if (const std::string* text = ms.rt_.external(c.text)) t.text = *text;
        if (!c.bound.has_unit || speaker_portrait_old()) t.portrait = ms.conversation_speaker(c.speaker);
        if (speaker_portrait_old() && c.bound.has_unit && t.portrait.unit.empty() && c.bound.unit < ms.world_.units().size()) t.portrait.unit = ms.world_.units()[c.bound.unit].catalog_id;
        t.portrait.placed = ms.speaker_seated(c.speaker);
        t.sound = c.sound;
        ms.transmissions_.push_back(std::move(t));
        ms.rt_.log("conversation_line", c.conversation + " " + c.node);
    }

    void line_ended(const ConversationCue& c, bool cut) override {
        if (!cut) return;
        for (auto it = ms.transmissions_.rbegin(); it != ms.transmissions_.rend(); ++it)
            if (it->sound == c.sound && it->start_tick == c.start_tick) {
                it->end_tick = ms.rt_.vm().now();
                break;
            }
    }

    void finished(const ConversationFinish& f) override {
        if (f.end != ConversationEnd::Stopped) ms.note_conversation_played(f.conversation);
        ms.rt_.log("conversation_end", f.conversation);
    }

    void step(std::int64_t tick) {
        player.advance(tick);
        waiting.erase(std::remove_if(waiting.begin(), waiting.end(),
                                     [this](const std::pair<std::uint32_t, std::int32_t>& w) {
                                         const script::Thread* t = ms.rt_.vm().thread(w.first);
                                         if (t && t->state == script::ThreadState::Blocked && !player.finished(w.second)) return false;
                                         ms.rt_.vm().wake(w.first);
                                         return true;
                                     }),
                      waiting.end());
    }
};

void MissionScript::set_conversation_value(const std::string& key, int v) {
    const int before = conversation_value(key);
    conv_values_[key] = v;
    if (before == v) return;
    script::EventContext ev;
    rt_.fire("ConversationStateChanged",
             [key](const script::EventReg& r) { return r.args.size() < 2 || r.args[1].str().empty() || r.args[1].str() == key; }, ev);
}

void MissionScript::bind_talk() {
    const char* old = std::getenv("OMC_STORY_TALK_OLD");
    if (old && *old && *old != '0') return;
    talk_ = std::make_shared<Talk>(*this);
    script::Vm& vm = rt_.vm();
    auto bind = [&vm](const char* name, script::NativeFn fn) { vm.bind_since(script::kRunVersion, name, std::move(fn)); };
    bind("ConversationDataRun", [this](NativeCall& c) {
        const std::string id = c.s(0);
        if (id.empty() || !talk_->define(id)) return Value{};
        ConversationRun how;
        how.can_skip = c.i(2) != 0;
        how.by_line = c.i(2) == kSkipByLine;
        how.blocking = c.b(3);
        const std::int32_t run = talk_->player.run(id, how);
        if (run && how.blocking) {
            talk_->waiting.push_back({c.th.id, run});
            c.block();
        }
        return Value{};
    });
    bind("ConversationDataCanRun", [this](NativeCall& c) {
        return Value::of_bool(!c.s(0).empty() && talk_->define(c.s(0)) && talk_->player.can_run(c.s(0)));
    });
    bind("ConversationDataStop", [this](NativeCall&) {
        talk_->player.stop();
        return Value{};
    });
    bind("ConversationDataRegisterUnit", [this](NativeCall& c) {
        if (unit(c.i(1))) talk_->player.bind_speaker_unit(speaker_name(c.s(0)), std::uint32_t(c.i(1) - 1));
        else if (c.i(1) == 0 && !native_switch("OMC_SPEAKER_REGISTER_OLD")) talk_->player.unbind_speaker_unit(speaker_name(c.s(0)));
        return Value{};
    });
    bind("ConversationDataRegisterPortrait", [this](NativeCall& c) {
        if (!native_switch("OMC_SPEAKER_REGISTER_OLD")) {
            talk_->player.bind_speaker_portrait(speaker_name(c.s(0)), c.i(1) != 0);
            seat_speaker(speaker_name(c.s(0)), c.i(1));
        }
        return Value{};
    });
    bind("ConversationDataRegisterCamera", [this](NativeCall& c) {
        for (const auto& [key, handle] : line_cameras_of(c)) talk_->player.bind_camera(key, handle);
        return Value{};
    });
    for (const char* name : {"ConversationDataPreloadLines",
                             "ConversationDataPreloadLinesQueue"})
        bind(name, [](NativeCall&) { return Value{}; });
    bind("ConversationDataActiveSound", [this](NativeCall&) { return Value::of_string(talk_->player.line_sound()); });
}

void MissionScript::step_talk(std::int64_t tick) {
    if (talk_) talk_->step(tick);
}

bool MissionScript::talking() const { return talk_ && talk_->player.running(); }

std::optional<PortraitTalk> MissionScript::spoken_line() const { return talk_ ? talk_of(talk_->player) : std::nullopt; }

std::vector<PortraitTalk> MissionScript::take_coming_lines() {
    if (!talk_) return {};
    std::vector<PortraitTalk> out;
    out.swap(talk_->coming);
    for (PortraitTalk& t : out) {
        t.model = conversation_speaker(t.speaker).model;
        const ConversationSpeaker* bound = talk_->player.speaker(t.speaker);
        if (bound && bound->has_unit) t.unit = bound->unit;
    }
    return out;
}

bool MissionScript::talk_by_line() const { return talking() && talk_->player.how().by_line && talk_->player.line_active(); }

bool MissionScript::skip_talk(TalkSkip way) {
    if (!talking() || !talk_->player.how().can_skip || (way == TalkSkip::Line && !talk_by_line())) return false;
    return way != TalkSkip::Whole && talk_->player.line_active() ? talk_->player.skip_line() : talk_->player.skip_all();
}

void MissionScript::write_talk(script::StateWriter& w) const {
    w.flag(talk_ != nullptr);
    if (!talk_) return;
    w.count(talk_->defined.size());
    for (const std::string& id : talk_->defined) w.text(id);
    w.count(talk_->waiting.size());
    for (const auto& [thread, run] : talk_->waiting) {
        w.u32(thread);
        w.i32(run);
    }
    talk_->player.write(w);
}

bool MissionScript::read_talk(script::StateReader& r) {
    if (!r.flag()) return true;
    if (!talk_) return false;
    std::vector<std::string> ids;
    for (std::size_t k = r.count(1); k > 0 && r.ok(); --k) ids.push_back(r.text());
    std::vector<std::pair<std::uint32_t, std::int32_t>> waiting;
    for (std::size_t k = r.count(1); k > 0 && r.ok(); --k) {
        const std::uint32_t thread = r.u32();
        waiting.push_back({thread, r.i32()});
    }
    if (!r.ok()) return false;
    for (const std::string& id : ids)
        if (!talk_->define(id)) return false;
    if (!talk_->player.read(r)) return false;
    talk_->waiting = std::move(waiting);
    return true;
}

}
