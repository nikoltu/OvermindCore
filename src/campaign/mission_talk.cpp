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

struct MissionScript::Talk : ConversationHost {
    explicit Talk(MissionScript& m) : ms(m) {}

    MissionScript& ms;
    ConversationPlayer player{*this};
    std::set<std::string> defined;
    std::vector<std::pair<std::uint32_t, std::int32_t>> waiting;

    bool define(const std::string& id) {
        if (player.defined(id)) return true;
        ConversationNode root;
        std::string error;
        if (!ms.talk_defs_ || !ms.talk_defs_->build(id, root) || !player.define(id, std::move(root), error)) {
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
        if (c.text.empty() && c.sound.empty()) return;
        const ConversationIndex* who = ms.conv_ && !c.speaker.empty() ? ms.conv_->index("Characters|" + c.speaker) : nullptr;
        Transmission t;
        t.start_tick = c.start_tick;
        t.end_tick = c.end_tick;
        if (who)
            if (const std::string* n = ms.rt_.external(who->name)) t.speaker = *n;
        if (const std::string* text = ms.rt_.external(c.text)) t.text = *text;
        t.portrait = ms.conversation_speaker(c.speaker);
        if (c.bound.has_unit && t.portrait.unit.empty() && c.bound.unit < ms.world_.units().size()) t.portrait.unit = ms.world_.units()[c.bound.unit].catalog_id;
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
        const std::string key = c.s(0);
        const std::size_t bar = key.find('|');
        if (unit(c.i(1))) talk_->player.bind_speaker_unit(bar == std::string::npos ? key : key.substr(bar + 1), std::uint32_t(c.i(1) - 1));
        return Value{};
    });
    for (const char* name : {"ConversationDataRegisterPortrait", "ConversationDataRegisterCamera", "ConversationDataPreloadLines",
                             "ConversationDataPreloadLinesQueue"})
        bind(name, [](NativeCall&) { return Value{}; });
    bind("ConversationDataActiveSound", [this](NativeCall&) { return Value::of_string(talk_->player.line_sound()); });
}

void MissionScript::step_talk(std::int64_t tick) {
    if (talk_) talk_->step(tick);
}

bool MissionScript::talking() const { return talk_ && talk_->player.running(); }

bool MissionScript::skip_talk() {
    if (!talking() || !talk_->player.how().can_skip) return false;
    return talk_->player.line_active() ? talk_->player.skip_line() : talk_->player.skip_all();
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
