#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "omc/campaign/per_player.hpp"

namespace omc::script {
class StateWriter;
class StateReader;
}

namespace omc::campaign {

enum class ConversationNodeKind : std::uint8_t { Group, Line, Choices, Choice, Jump, Action };
enum class ConversationPick : std::uint8_t { All, First };
enum class ConversationJoin : std::uint8_t { Leaf, All, Any, None };

struct ConversationTest {
    ConversationJoin join = ConversationJoin::Leaf;
    std::string kind;
    std::vector<std::string> args;
    std::vector<ConversationTest> parts;
};

struct ConversationAct {
    std::string kind;
    std::vector<std::string> args;
};

struct ConversationNode {
    std::string id;
    ConversationNodeKind kind = ConversationNodeKind::Group;
    ConversationPick pick = ConversationPick::All;
    bool once = false;
    std::vector<ConversationTest> tests;
    std::vector<ConversationAct> acts;
    std::string speaker, text, sound, camera, animation;
    std::string look_at_type;
    std::int32_t blend_in_ms = -1, blend_out_ms = -1;
    std::int32_t ticks = 0;
    bool skippable = true;
    std::string target;
    std::vector<ConversationNode> children;
};

struct ConversationSpeaker {
    std::string name_text;
    std::string portrait;
    std::string camera;
    std::uint32_t unit = 0;
    bool has_unit = false;
};

struct ConversationCue {
    std::int32_t run = 0;
    std::string conversation, node, speaker, text, sound, camera, animation;
    std::string look_at_type;
    std::int32_t blend_in_ms = -1, blend_out_ms = -1;
    ConversationSpeaker bound;
    std::int64_t camera_handle = 0;
    bool has_camera = false;
    std::int64_t start_tick = 0, end_tick = 0;
    std::int64_t offset_ticks = 0;
    bool skippable = true;
};

struct ConversationOption {
    std::int32_t index = 0;
    std::string node, text;
    bool played = false;
};

enum class ConversationEnd : std::uint8_t { Ended, SkippedAll, Stopped, MissingTarget, Endless };

struct ConversationFinish {
    std::int32_t run = 0;
    std::string conversation;
    bool blocking = false;
    ConversationEnd end = ConversationEnd::Ended;
};

struct ConversationHost {
    virtual ~ConversationHost() = default;
    virtual bool check(const ConversationTest&) { return true; }
    virtual void act(const ConversationAct&) {}
    virtual std::int64_t sound_ticks(const std::string&) { return 0; }
    virtual void camera(const ConversationCue&) {}
    virtual void animation(const ConversationCue&) {}
    virtual void portrait(const ConversationCue&) {}
    virtual void sound_started(const ConversationCue&) {}
    virtual void sound_stopped(const ConversationCue&) {}
    virtual void line_started(const ConversationCue&) {}
    virtual void line_ended(const ConversationCue&, bool) {}
    virtual void choices_opened(const std::vector<ConversationOption>&) {}
    virtual void choice_taken(const ConversationOption&, std::int32_t) {}
    virtual void value_changed(const std::string&, std::int32_t, std::int32_t) {}
    virtual void finished(const ConversationFinish&) {}
};

enum class ConversationInputKind : std::uint8_t { SkipLine, SkipAll, Choose };

struct ConversationInput {
    ConversationInputKind kind = ConversationInputKind::SkipLine;
    std::int32_t player = 0;
    std::int32_t run = 0;
    std::int32_t serial = 0;
    std::int32_t index = 0;
};

std::string encode_conversation_input(const ConversationInput& in);
bool decode_conversation_input(bool choose, std::int32_t run, std::int32_t value, const std::string& text, ConversationInput& out);

struct ConversationRun {
    bool blocking = false;
    bool can_skip = true;
    bool by_line = false;
    PlayerMask viewers = kAllPlayers;
    PlayerMask deciders = kAllPlayers;
};

class ConversationPlayer {
public:
    explicit ConversationPlayer(ConversationHost& host) : host_(host) {}

    bool define(const std::string& id, ConversationNode root, std::string& error);
    bool defined(const std::string& id) const { return defs_.count(id) != 0; }

    bool can_run(const std::string& id) const;
    bool leads_on(const std::string& conversation, const ConversationNode& n) const;
    std::int32_t run(const std::string& id, const ConversationRun& how = {});
    void stop();
    bool skip_line();
    bool skip_all();
    bool choose(std::int32_t index);
    void submit(const ConversationInput& in) { queue_.push_back(in); }
    void advance(std::int64_t tick);

    bool running() const { return active_.run != 0; }
    bool finished(std::int32_t run) const { return run > 0 && run < next_run_ && run != active_.run; }
    std::int32_t active_run() const { return active_.run; }
    bool line_active() const { return running() && active_.phase == Phase::Line; }
    bool choosing() const { return running() && active_.phase == Phase::Choose; }
    ConversationCue line() const;
    std::string line_sound() const { return line_active() ? line().sound : std::string(); }
    std::vector<ConversationOption> options() const;
    const ConversationRun& how() const { return active_.how; }
    std::int32_t serial() const { return active_.serial; }
    void refresh();

    std::int32_t value(const std::string& key) const;
    void set_value(const std::string& key, std::int32_t value);
    void reset_value(const std::string& key);
    void reset_values();
    const std::map<std::string, std::int32_t>& values() const { return values_; }

    bool played(const std::string& conversation, const std::string& node) const;
    void set_played(const std::string& conversation, const std::string& node, bool on);
    void reset_played(const std::string& conversation);
    const std::map<std::string, std::map<std::string, bool>>& all_played() const { return played_; }

    void bind_speaker(const std::string& speaker, const ConversationSpeaker& to) { speakers_[speaker] = to; }
    void bind_speaker_unit(const std::string& speaker, std::uint32_t unit);
    void unbind_speaker_unit(const std::string& speaker);
    void bind_speaker_portrait(const std::string& speaker, bool on);
    const ConversationSpeaker* speaker(const std::string& speaker) const;
    void bind_camera(const std::string& camera, std::int64_t handle) { cameras_[camera] = handle; }
    const std::map<std::string, std::int64_t>& cameras() const { return cameras_; }

    void write(script::StateWriter& w) const;
    bool read(script::StateReader& r);
    std::vector<std::uint8_t> save() const;
    bool restore(const std::vector<std::uint8_t>& bytes, std::string& error);

    enum class Phase : std::uint8_t { Enter, Line, Choose };
    struct Active {
        std::int32_t run = 0;
        std::string conversation;
        ConversationRun how;
        Phase phase = Phase::Enter;
        std::vector<std::int32_t> path;
        std::vector<std::int32_t> choices;
        std::int32_t serial = 0;
        std::int64_t start_tick = 0, end_tick = 0;
        bool fast = false;
        bool chosen = false;
    };

private:
    struct Data;
    const ConversationNode* at(const std::vector<std::int32_t>& path) const;
    bool passes(const ConversationTest& test) const;
    bool eligible(const std::string& conversation, const ConversationNode& node) const;
    void step();
    void move_on(bool taken);
    void end_line(bool cut);
    void finish(ConversationEnd end);
    void apply(const ConversationInput& in);
    void take(std::int32_t index, std::int32_t player);

    ConversationHost& host_;
    std::map<std::string, ConversationNode> defs_;
    Active active_;
    std::int32_t next_run_ = 1;
    std::int64_t now_ = 0;
    std::map<std::string, std::int32_t> values_;
    std::map<std::string, std::map<std::string, bool>> played_;
    std::map<std::string, ConversationSpeaker> speakers_;
    std::map<std::string, std::int64_t> cameras_;
    std::deque<ConversationInput> queue_;
};

}
