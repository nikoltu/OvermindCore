#include "omc/campaign/conversation_player.hpp"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <limits>
#include <set>

#include "omc/campaign/state_io.hpp"

namespace omc::campaign {

namespace {

constexpr std::uint32_t kStateVersion = 2;
constexpr int kMostSteps = 20000;
const std::string kInRoom = "in room|";

bool find_path(const ConversationNode& in, const std::string& id, std::vector<std::int32_t>& path) {
    for (std::size_t i = 0; i < in.children.size(); ++i) {
        path.push_back(std::int32_t(i));
        if (in.children[i].id == id || find_path(in.children[i], id, path)) return true;
        path.pop_back();
    }
    return false;
}

}

struct ConversationPlayer::Data {
    std::int32_t next_run = 1;
    std::int64_t now = 0;
    Active active;
    std::string node;
    std::map<std::string, std::int32_t> values;
    std::map<std::string, std::map<std::string, bool>> played;
    std::map<std::string, ConversationSpeaker> speakers;
    std::map<std::string, std::int64_t> cameras;
    std::vector<ConversationInput> queue;

    template <typename S>
    static auto tie(S& o) {
        return std::tie(o.next_run, o.now, o.active, o.node, o.values, o.played, o.speakers, o.cameras, o.queue);
    }
};

template <typename S>
static auto state_fields(S& o) {
    using T = std::remove_const_t<S>;
    if constexpr (std::is_same_v<T, ConversationSpeaker>) return std::tie(o.name_text, o.portrait, o.camera, o.unit, o.has_unit);
    else if constexpr (std::is_same_v<T, ConversationInput>) return std::tie(o.kind, o.player, o.run, o.serial, o.index);
    else if constexpr (std::is_same_v<T, ConversationRun>) return std::tie(o.blocking, o.can_skip, o.by_line, o.viewers, o.deciders);
    else if constexpr (std::is_same_v<T, ConversationPlayer::Active>)
        return std::tie(o.run, o.conversation, o.how, o.phase, o.path, o.choices, o.serial, o.start_tick, o.end_tick, o.fast, o.chosen);
    else
        return T::tie(o);
}
static int state_most(ConversationInputKind) { return int(ConversationInputKind::Choose); }
static int state_most(ConversationPlayer::Phase) { return int(ConversationPlayer::Phase::Choose); }

std::string encode_conversation_input(const ConversationInput& in) { return std::string(1, char('a' + in.player)) + std::to_string(in.serial); }

bool decode_conversation_input(bool choose, std::int32_t run, std::int32_t value, const std::string& text, ConversationInput& out) {
    if (text.size() < 2 || text.size() > 11 || text[0] < 'a' || text[0] >= 'a' + kPlayers) return false;
    std::int64_t serial = 0;
    for (std::size_t i = 1; i < text.size(); ++i) {
        if (text[i] < '0' || text[i] > '9') return false;
        serial = serial * 10 + (text[i] - '0');
    }
    if (serial > std::numeric_limits<std::int32_t>::max()) return false;
    out.kind = choose ? ConversationInputKind::Choose : value ? ConversationInputKind::SkipAll : ConversationInputKind::SkipLine;
    out.player = text[0] - 'a';
    out.run = run;
    out.serial = std::int32_t(serial);
    out.index = choose ? value : 0;
    return true;
}

bool ConversationPlayer::define(const std::string& id, ConversationNode root, std::string& error) {
    if (running() && active_.conversation == id) {
        error = "conversation is running: " + id;
        return false;
    }
    std::set<std::string> ids;
    std::vector<const std::string*> targets;
    const std::function<bool(const ConversationNode&, bool)> look = [&](const ConversationNode& n, bool in_choices) {
        if (!n.id.empty() && !ids.insert(n.id).second) error = "node id used twice: " + n.id;
        else if ((n.kind == ConversationNodeKind::Choice) != in_choices) error = "choice outside a choice list, or another node inside one: " + n.id;
        if (n.kind == ConversationNodeKind::Jump) targets.push_back(&n.target);
        for (const ConversationNode& c : n.children)
            if (error.empty()) look(c, n.kind == ConversationNodeKind::Choices);
        return error.empty();
    };
    error.clear();
    if (root.kind != ConversationNodeKind::Group) error = "conversation has no group at its top: " + id;
    else if (!root.acts.empty()) error = "actions on the top group are not run: " + id;
    else if (look(root, false))
        for (const std::string* t : targets)
            if (*t != "!end" && (t->empty() || !ids.count(*t) || *t == root.id)) error = "jump to an unknown node: " + *t;
    if (!error.empty()) return false;
    defs_[id] = std::move(root);
    return true;
}

const ConversationNode* ConversationPlayer::at(const std::vector<std::int32_t>& path) const {
    const auto def = defs_.find(active_.conversation);
    const ConversationNode* n = def == defs_.end() ? nullptr : &def->second;
    for (const std::int32_t i : path) {
        if (!n || i < 0 || std::size_t(i) >= n->children.size()) return nullptr;
        n = &n->children[std::size_t(i)];
    }
    return n;
}

bool ConversationPlayer::passes(const ConversationTest& t) const {
    const auto ok = [this](const ConversationTest& p) { return passes(p); };
    switch (t.join) {
        case ConversationJoin::All: return std::all_of(t.parts.begin(), t.parts.end(), ok);
        case ConversationJoin::Any: return std::any_of(t.parts.begin(), t.parts.end(), ok);
        case ConversationJoin::None: return std::none_of(t.parts.begin(), t.parts.end(), ok);
        default: return host_.check(t);
    }
}

bool ConversationPlayer::eligible(const std::string& conversation, const ConversationNode& n) const {
    if (n.once && played(conversation, n.id)) return false;
    return std::all_of(n.tests.begin(), n.tests.end(), [this](const ConversationTest& t) { return passes(t); });
}

bool ConversationPlayer::leads_on(const std::string& conversation, const ConversationNode& n) const {
    if (!eligible(conversation, n)) return false;
    if (n.kind != ConversationNodeKind::Group && n.kind != ConversationNodeKind::Choices) return true;
    return std::any_of(n.children.begin(), n.children.end(), [&](const ConversationNode& c) { return leads_on(conversation, c); });
}

bool ConversationPlayer::can_run(const std::string& id) const {
    const auto def = defs_.find(id);
    if (running() || def == defs_.end() || next_run_ == std::numeric_limits<std::int32_t>::max()) return false;
    const ConversationNode& root = def->second;
    if (!std::getenv("OMC_TALK_EMPTY_GROUP_OLD")) return leads_on(id, root);
    return eligible(id, root) &&
           std::any_of(root.children.begin(), root.children.end(), [&](const ConversationNode& n) { return eligible(id, n); });
}

std::int32_t ConversationPlayer::run(const std::string& id, const ConversationRun& how) {
    if (!can_run(id)) return 0;
    const std::int32_t serial = active_.serial;
    active_ = Active{};
    active_.run = next_run_++;
    active_.conversation = id;
    active_.how = how;
    active_.serial = serial;
    active_.path = {0};
    return active_.run;
}

ConversationCue ConversationPlayer::line() const {
    ConversationCue c;
    const ConversationNode* n = line_active() ? at(active_.path) : nullptr;
    if (!n) return c;
    c.run = active_.run;
    c.conversation = active_.conversation;
    c.node = n->id;
    c.speaker = n->speaker;
    c.text = n->text;
    c.sound = n->sound;
    c.animation = n->animation;
    c.blend_in_ms = n->blend_in_ms;
    c.blend_out_ms = n->blend_out_ms;
    c.look_at_type = n->look_at_type;
    if (const ConversationSpeaker* s = speaker(n->speaker)) c.bound = *s;
    c.camera = n->camera.empty() ? c.bound.camera : n->camera;
    const auto cam = cameras_.find(c.camera);
    c.has_camera = !c.camera.empty() && cam != cameras_.end();
    if (c.has_camera) c.camera_handle = cam->second;
    c.start_tick = active_.start_tick;
    c.end_tick = active_.end_tick;
    c.offset_ticks = std::max<std::int64_t>(0, now_ - active_.start_tick);
    c.skippable = n->skippable && active_.how.can_skip;
    return c;
}

std::vector<ConversationOption> ConversationPlayer::options() const {
    std::vector<ConversationOption> out;
    if (!choosing()) return out;
    const ConversationNode* list = at(active_.path);
    for (const std::int32_t i : active_.choices) {
        const ConversationNode& c = list->children[std::size_t(i)];
        out.push_back({std::int32_t(out.size()), c.id, c.text, played(active_.conversation, c.id)});
    }
    return out;
}

void ConversationPlayer::refresh() {
    if (choosing()) return host_.choices_opened(options());
    if (!line_active()) return;
    const ConversationCue c = line();
    if (!c.camera.empty()) host_.camera(c);
    if (!c.animation.empty()) host_.animation(c);
    host_.portrait(c);
    if (!c.sound.empty()) host_.sound_started(c);
}

void ConversationPlayer::finish(ConversationEnd end) {
    const std::int32_t mine = active_.run;
    if (line_active()) end_line(true);
    if (active_.run != mine) return;
    const ConversationFinish f{mine, active_.conversation, active_.how.blocking, end};
    const std::int32_t serial = active_.serial;
    active_ = Active{};
    active_.serial = serial;
    host_.finished(f);
}

void ConversationPlayer::stop() {
    if (running()) finish(ConversationEnd::Stopped);
}

void ConversationPlayer::end_line(bool cut) {
    const std::int32_t mine = active_.run;
    const ConversationCue c = line();
    active_.phase = Phase::Enter;
    if (cut && !c.sound.empty()) host_.sound_stopped(c);
    if (active_.run == mine) host_.line_ended(c, cut);
}

void ConversationPlayer::move_on(bool taken) {
    std::vector<std::int32_t>& path = active_.path;
    while (!path.empty()) {
        const std::int32_t next = path.back() + 1;
        path.pop_back();
        const ConversationNode* parent = at(path);
        const bool leave = parent->kind == ConversationNodeKind::Choices ||
                           (parent->kind == ConversationNodeKind::Group && parent->pick == ConversationPick::First && taken);
        if (!leave && std::size_t(next) < parent->children.size()) {
            path.push_back(next);
            return;
        }
        taken = true;
    }
}

void ConversationPlayer::step() {
    const std::int32_t mine = active_.run;
    for (int steps = 0; active_.run == mine && active_.phase == Phase::Enter; ++steps) {
        if (active_.path.empty()) return finish(active_.fast ? ConversationEnd::SkippedAll : ConversationEnd::Ended);
        if (steps >= kMostSteps) return finish(ConversationEnd::Endless);
        const ConversationNode& n = *at(active_.path);
        const bool chosen = active_.chosen;
        active_.chosen = false;
        if (!chosen && !eligible(active_.conversation, n)) {
            move_on(false);
            continue;
        }
        std::vector<std::int32_t> choices;
        if (n.kind == ConversationNodeKind::Choices) {
            for (std::size_t i = 0; i < n.children.size(); ++i)
                if (eligible(active_.conversation, n.children[i])) choices.push_back(std::int32_t(i));
            if (choices.empty()) {
                move_on(false);
                continue;
            }
        }
        set_played(active_.conversation, n.id, true);
        for (std::size_t i = 0; i < n.acts.size(); ++i) {
            host_.act(n.acts[i]);
            if (active_.run != mine) return;
        }
        switch (n.kind) {
            case ConversationNodeKind::Group:
            case ConversationNodeKind::Choice:
                if (n.children.empty()) move_on(true);
                else active_.path.push_back(0);
                break;
            case ConversationNodeKind::Action: move_on(true); break;
            case ConversationNodeKind::Jump: {
                if (n.target == "!end") {
                    active_.path.clear();
                    break;
                }
                std::vector<std::int32_t> to;
                if (!find_path(defs_.at(active_.conversation), n.target, to)) return finish(ConversationEnd::MissingTarget);
                active_.path = std::move(to);
                break;
            }
            case ConversationNodeKind::Choices:
                active_.choices = std::move(choices);
                active_.phase = Phase::Choose;
                active_.fast = false;
                ++active_.serial;
                host_.choices_opened(options());
                break;
            case ConversationNodeKind::Line: {
                if (active_.fast) {
                    move_on(true);
                    break;
                }
                const std::int64_t ticks = n.ticks > 0 ? n.ticks : n.sound.empty() ? 0 : host_.sound_ticks(n.sound);
                active_.phase = Phase::Line;
                active_.start_tick = now_;
                active_.end_tick = now_ + std::max<std::int64_t>(1, ticks);
                ++active_.serial;
                const std::int32_t serial = active_.serial;
                const ConversationCue c = line();
                const auto here = [&] { return active_.run == mine && active_.serial == serial && active_.phase == Phase::Line; };
                if (!c.camera.empty()) host_.camera(c);
                if (here() && !c.animation.empty()) host_.animation(c);
                if (here()) host_.portrait(c);
                if (here() && !c.sound.empty()) host_.sound_started(c);
                if (here()) host_.line_started(c);
                break;
            }
        }
    }
}

void ConversationPlayer::advance(std::int64_t tick) {
    now_ = tick;
    for (std::size_t due = queue_.size(); due > 0 && !queue_.empty(); --due) {
        const ConversationInput in = queue_.front();
        queue_.pop_front();
        apply(in);
    }
    if (line_active() && now_ >= active_.end_tick) {
        const std::int32_t mine = active_.run;
        end_line(false);
        if (active_.run == mine) move_on(true);
    }
    if (running()) step();
}

void ConversationPlayer::apply(const ConversationInput& in) {
    if (!running() || in.run != active_.run || !(active_.how.deciders & player_bit(in.player))) return;
    if (in.kind == ConversationInputKind::SkipAll) {
        skip_all();
        return;
    }
    if (in.serial != active_.serial) return;
    if (in.kind == ConversationInputKind::SkipLine) skip_line();
    else take(in.index, in.player);
}

bool ConversationPlayer::skip_line() {
    if (!line_active() || !line().skippable) return false;
    const std::int32_t mine = active_.run;
    end_line(true);
    if (active_.run == mine) move_on(true);
    return true;
}

bool ConversationPlayer::skip_all() {
    if (!running() || !active_.how.can_skip || choosing()) return false;
    active_.fast = true;
    if (line_active()) {
        const std::int32_t mine = active_.run;
        end_line(true);
        if (active_.run == mine) move_on(true);
    }
    return true;
}

bool ConversationPlayer::choose(std::int32_t index) {
    if (!choosing() || index < 0 || std::size_t(index) >= active_.choices.size()) return false;
    take(index, -1);
    return true;
}

void ConversationPlayer::take(std::int32_t index, std::int32_t player) {
    if (!choosing() || index < 0 || std::size_t(index) >= active_.choices.size()) return;
    const ConversationOption o = options()[std::size_t(index)];
    active_.path.push_back(active_.choices[std::size_t(index)]);
    active_.choices.clear();
    active_.phase = Phase::Enter;
    active_.chosen = true;
    host_.choice_taken(o, player);
}

std::int32_t ConversationPlayer::value(const std::string& key) const {
    const auto it = values_.find(key);
    return it == values_.end() ? 0 : it->second;
}

void ConversationPlayer::set_value(const std::string& key, std::int32_t v) {
    const std::int32_t before = value(key);
    values_[key] = v;
    if (before != v) host_.value_changed(key, before, v);
}

void ConversationPlayer::reset_value(const std::string& key) {
    const std::int32_t before = value(key);
    if (values_.erase(key) && before != 0) host_.value_changed(key, before, 0);
}

void ConversationPlayer::reset_values() {
    const std::map<std::string, std::int32_t> old = values_;
    for (const auto& [key, v] : old) reset_value(key);
}

bool ConversationPlayer::played(const std::string& conversation, const std::string& node) const {
    const auto it = played_.find(conversation);
    return it != played_.end() && it->second.count(node) != 0;
}

void ConversationPlayer::set_played(const std::string& conversation, const std::string& node, bool on) {
    if (node.empty()) return;
    if (on) {
        played_[conversation][node] = true;
        return;
    }
    const auto it = played_.find(conversation);
    if (it == played_.end()) return;
    it->second.erase(node);
    if (it->second.empty()) played_.erase(it);
}

void ConversationPlayer::reset_played(const std::string& conversation) { played_.erase(conversation); }

void ConversationPlayer::bind_speaker_unit(const std::string& speaker, std::uint32_t unit) {
    ConversationSpeaker& s = speakers_[speaker];
    s.unit = unit;
    s.has_unit = true;
    speakers_.erase(kInRoom + speaker);
}

void ConversationPlayer::unbind_speaker_unit(const std::string& speaker) {
    speakers_.erase(kInRoom + speaker);
    if (const auto it = speakers_.find(speaker); it != speakers_.end()) it->second.has_unit = false;
}

void ConversationPlayer::bind_speaker_portrait(const std::string& speaker, bool on) {
    const std::string kept = kInRoom + speaker;
    const auto it = speakers_.find(speaker);
    if (it == speakers_.end()) return;
    if (on && it->second.has_unit) {
        speakers_[kept] = it->second;
        it->second.has_unit = false;
    } else if (const auto room = speakers_.find(kept); !on && room != speakers_.end()) {
        it->second = room->second;
        speakers_.erase(room);
    }
}

const ConversationSpeaker* ConversationPlayer::speaker(const std::string& speaker) const {
    const auto it = speakers_.find(speaker);
    return it == speakers_.end() ? nullptr : &it->second;
}

void ConversationPlayer::write(script::StateWriter& w) const {
    Data d;
    d.next_run = next_run_;
    d.now = now_;
    d.active = active_;
    if (const ConversationNode* n = running() ? at(active_.path) : nullptr) d.node = n->id;
    d.values = values_;
    d.played = played_;
    d.speakers = speakers_;
    d.cameras = cameras_;
    d.queue.assign(queue_.begin(), queue_.end());
    w.u32(kStateVersion);
    StateIo::put(w, d);
}

bool ConversationPlayer::read(script::StateReader& r) {
    Data d;
    const std::uint32_t version = r.u32();
    if (version != 1 && version != kStateVersion) r.reject();
    if (version == 1) {
        const auto each = [&r](auto&... f) { (StateIo::get(r, f), ...); };
        Active& a = d.active;
        each(d.next_run, d.now, a.run, a.conversation, a.how.blocking, a.how.can_skip, a.how.viewers, a.how.deciders, a.phase, a.path, a.choices, a.serial, a.start_tick,
             a.end_tick, a.fast, a.chosen, d.node, d.values, d.played, d.speakers, d.cameras, d.queue);
    } else {
        StateIo::get(r, d);
    }
    if (!r.ok()) return false;
    const Active kept = active_;
    active_ = d.active;
    const ConversationNode* n = running() ? at(active_.path) : nullptr;
    bool good = active_.run >= 0 && active_.run < d.next_run;
    if (running()) {
        good = good && n && (active_.path.empty() || n->id == d.node);
        if (good && active_.phase == Phase::Line) good = n->kind == ConversationNodeKind::Line;
        if (good && active_.phase == Phase::Choose) {
            good = n->kind == ConversationNodeKind::Choices && !active_.choices.empty();
            for (const std::int32_t i : active_.choices) good = good && i >= 0 && std::size_t(i) < n->children.size();
        }
    }
    if (!good) {
        active_ = kept;
        r.reject();
        return false;
    }
    next_run_ = d.next_run;
    now_ = d.now;
    values_ = std::move(d.values);
    played_ = std::move(d.played);
    speakers_ = std::move(d.speakers);
    cameras_ = std::move(d.cameras);
    queue_.assign(d.queue.begin(), d.queue.end());
    return true;
}

std::vector<std::uint8_t> ConversationPlayer::save() const {
    script::StateWriter w;
    write(w);
    return w.finish(script::StateKind::Conversations, {});
}

bool ConversationPlayer::restore(const std::vector<std::uint8_t>& bytes, std::string& error) {
    script::StateReader r;
    if (!r.open(bytes, script::StateKind::Conversations, {}, error)) return false;
    if (read(r)) return true;
    error = "conversation state does not fit the loaded conversations";
    return false;
}

}
