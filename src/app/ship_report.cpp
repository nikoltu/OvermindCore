#include "omc/app/ship_report.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <thread>

#include "omc/app/front_end.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/room_walk.hpp"
#include "omc/app/shell_screens.hpp"
#include "omc/campaign/conversation_data.hpp"
#include "omc/campaign/flow.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/script_sounds.hpp"
#include "omc/platform/file.hpp"
#include "omc/sim/world.hpp"

namespace fs = std::filesystem;

namespace omc::app {

namespace {

constexpr int kLoadFrames = 6000, kEndFrames = 1800, kSettleFrames = 1800, kQuietFrames = 20;
constexpr int kLookBackSeconds = 6, kLaunchSeconds = 20, kAfterTalk = script::Vm::kTicksPerSecond / 2;
constexpr std::int64_t kStarMapFrame = 8;
constexpr float kRoomReach = 40.0f;
constexpr int kMostRestSeconds = 120, kEscapeTicks = script::Vm::kTicksPerSecond / 2;
constexpr int kStandTicks = 6 * script::Vm::kTicksPerSecond, kBareTicks = 10 * script::Vm::kTicksPerSecond, kLookEvery = 4, kSceneSeconds = 40, kBareFrames = 300, kPageFrames = 60;
constexpr std::size_t kMostRooms = 24, kMostFollowed = 12, kMostWaiting = 24, kLastEvents = 16;

std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += std::string("\\") + c;
        else if (static_cast<unsigned char>(c) < 0x20) {
            char code[8];
            std::snprintf(code, sizeof code, "\\u%04x", unsigned(static_cast<unsigned char>(c)));
            out += code;
        } else out += c;
    }
    return out + "\"";
}

std::string list_of(const std::vector<std::string>& all) {
    std::string out;
    for (const std::string& s : all) out += (out.empty() ? "" : ", ") + quoted(s);
    return "[" + out + "]";
}

std::string seconds(int ticks) {
    char out[32];
    std::snprintf(out, sizeof out, "%.1f s", double(ticks) / double(script::Vm::kTicksPerSecond));
    return out;
}

std::string yes(bool on) { return on ? "true" : "false"; }

std::string folded(std::string s) {
    for (char& c : s) c = c == '\\' ? '/' : char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return s;
}

std::string stem(const std::string& path) {
    const std::string p = folded(path);
    const std::size_t cut = p.rfind('/'), dot = p.rfind('.');
    const std::size_t from = cut == std::string::npos ? 0 : cut + 1;
    return p.substr(from, dot == std::string::npos || dot < from ? std::string::npos : dot - from);
}

int lines_of(const campaign::ConversationNode& n) {
    int out = n.kind != campaign::ConversationNodeKind::Group && n.kind != campaign::ConversationNodeKind::Choices && !(n.text.empty() && n.sound.empty()) ? 1 : 0;
    for (const campaign::ConversationNode& c : n.children) out += lines_of(c);
    return out;
}

std::string window_of(const campaign::MissionScript& script) {
    if (script.planet_panel_shown()) return "missions";
    switch (script.story_panel_shown()) {
        case campaign::StoryPanel::Missions: return "missions";
        case campaign::StoryPanel::Store: return "store";
        case campaign::StoryPanel::Research: return "research";
        case campaign::StoryPanel::Troops: return "troops";
        case campaign::StoryPanel::Report: return "report";
        case campaign::StoryPanel::Archive: return "archive";
        default: return {};
    }
}

bool close_window(campaign::MissionScript& s) {
    const campaign::StoryPanel panel = s.story_panel_shown();
    return panel != campaign::StoryPanel::Missions && panel < campaign::StoryPanel::Count && s.story_input(panel, campaign::StoryAction::Close, 0, 0);
}

const char* meaning_of(const std::string& kind) {
    static const std::map<std::string, const char*> kWords = {{"unit_film", "film"}, {"cinematic", "scene"}, {"scene", "scene"}, {"transmission", "speech"}, {"message", "message"}, {"overlay", "picture"}, {"room_camera", "camera"},
                                                              {"camera", "camera"}, {"soundtrack", "music"}, {"soundtrack_cue", "music"}, {"unit_texture", "picture on a thing"}, {"lighting", "light"}, {"actor_message", "message to an actor"}};
    const auto it = kWords.find(kind);
    return it == kWords.end() ? nullptr : it->second;
}

std::vector<std::string> noises_of(const campaign::MissionScript* s) {
    std::vector<std::string> out;
    if (!s || !s->heard_sounds()) return out;
    for (const script::TimelineEntry& e : s->runtime().timeline())
        if (e.kind == "noise" || e.kind == "noise_missing") out.push_back(e.kind + " " + e.detail);
    for (const auto& [id, n] : s->heard_sounds()->noises())
        out.push_back("now " + n.actor + (n.muted ? " muted" : " heard") + (n.paused ? " paused" : "") + (n.placed ? " at a place" : " without a place"));
    return out;
}

std::vector<std::string> empty_windows(const campaign::MissionScript* s) {
    std::vector<std::string> out;
    if (!s) return out;
    for (const script::TimelineEntry& e : s->runtime().timeline())
        if (e.kind == "window_empty" && std::find(out.begin(), out.end(), e.detail) == out.end()) out.push_back(e.detail);
    return out;
}

bool means_missing(const std::string& kind) { return kind == script::kUnboundLog || kind == "unsupported" || (kind.size() > 11 && kind.compare(kind.size() - 11, 11, "_unresolved") == 0); }

void open_star_map(campaign::MissionScript& script, int player) {
    const script::Value* frame = script.runtime().vm().global("c_syncFrameTypePlanetPanel");
    if (!script.planet_panel_shown()) script.set_ui_frame_visible(player, frame ? frame->i : kStarMapFrame, true);
}

std::string button_text(const campaign::MissionScript& script, std::int32_t item, int player) {
    const campaign::DialogItem* i = script.dialogs().item(item);
    if (!i) return {};
    for (const std::string& text : {i->text.of(player), i->tooltip.of(player), i->image.of(player).ref})
        if (std::string plain = strip_text_markup(text); !plain.empty()) return plain;
    return {};
}

}

void ShipReport::problem(const std::string& text) {
    problems_.push_back(text);
    if (opt_.say) opt_.say("problem: " + text);
}

bool ShipReport::frame(float ms) {
    std::vector<render::SceneInstance> scene;
    render::Camera cam;
    in_.view_w = 1920;
    in_.view_h = 1080;
    return fe_.step(in_, ms, scene, cam);
}

bool ShipReport::until(const std::function<bool()>& done, int most) {
    for (int k = 0, waited = 0; k < most; ++k) {
        if (done()) return true;
        constexpr int kMostWaited = 3000;
        if (fe_.skirmish_ && fe_.router_.top() == ScreenId::InGame && fe_.skirmish_->mission_hooks().hold.waits(fe_.skirmish_->pause_menu_open()) && ++waited < kMostWaited) {
            if (!frame()) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            --k;
            continue;
        }
        waited = 0;
        const bool skip = k % 10 == 9 && fe_.campaign_.mission_match && fe_.router_.top() == ScreenId::InGame &&
                          (fe_.campaign_.mission_match->script().skippable() || fe_.campaign_.mission_match->script().talking());
        if (k % 10 == 9 && at_room() && fe_.router_.top() == ScreenId::InGame && !skip) {
            const campaign::StoryPanel panel = fe_.campaign_.mission_match->script().story_panel_shown();
            if (const std::string name = window_of(fe_.campaign_.mission_match->script()); panel != campaign::StoryPanel::Missions && panel < campaign::StoryPanel::Count) {
                if (std::find(windows_.begin(), windows_.end(), name) == windows_.end()) windows_.push_back(name);
                fe_.skirmish_->mission_input({MissionInputKind::StoryPanel, 0, int(panel) | int(campaign::StoryAction::Close) << 4});
            }
        }
        const bool last = k % 10 == 9 && watch_ending();
        in_.quit = skip || last;
        const auto before = at_room() ? fe_.skirmish_->world().tick() : 0;
        const bool goes = frame();
        in_.quit = false;
        if (!goes) return false;
        if (fe_.router_.top() == ScreenId::Loading || (at_room() && fe_.skirmish_->world().tick() == before)) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return done();
}

bool ShipReport::watch_ending() {
    if (!fe_.campaign_.mission_match || fe_.router_.top() == ScreenId::Loading) return false;
    const campaign::MissionScript& s = fe_.campaign_.mission_match->script();
    const char* shown = s.credits_shown() ? "credits" : s.ending_film_shown() ? "film" : nullptr;
    if (shown && std::find(ending_.begin(), ending_.end(), shown) == ending_.end()) ending_.push_back(shown);
    return shown != nullptr;
}

void ShipReport::click(const std::string& id) {
    for (const shell::Control& c : fe_.shell_controls(1920, 1080)) {
        if (c.id != id) continue;
        in_.mouse_x = float(c.rect.x0 + c.rect.x1) * 0.5f;
        in_.mouse_y = float(c.rect.y0 + c.rect.y1) * 0.5f;
        frame(16.0f);
        in_.left_down = in_.left_pressed = true;
        frame(16.0f);
        in_.left_down = in_.left_pressed = false;
        in_.left_released = true;
        frame(16.0f);
        in_.left_released = false;
        frame(16.0f);
        return;
    }
}

bool ShipReport::landed(const std::string& map) {
    return fe_.skirmish_ && fe_.campaign_.mission_match && fe_.router_.top() != ScreenId::Loading && stem(fe_.load_.match_map_path) == map;
}

bool ShipReport::at_room() const {
    return fe_.skirmish_ && fe_.campaign_.mission_match && fe_.campaign_.story_match && fe_.router_.top() != ScreenId::Loading;
}

bool ShipReport::settled() {
    if (!at_room()) return false;
    const campaign::MissionScript& s = fe_.campaign_.mission_match->script();
    return !s.talking() && !s.skippable() && !s.presentation().cinematic && !RoomWalk::room_name(s, player_).empty();
}

void ShipReport::settle_ship() {
    const campaign::MissionScript& s = fe_.campaign_.mission_match->script();
    const int human = fe_.skirmish_->human_player();
    player_ = s.script_player(human >= 0 ? human : 0);
    int quiet = 0;
    auto seen = fe_.skirmish_->world().tick();
    const auto still = [&] {
        if (!settled()) return (quiet = 0) > kQuietFrames;
        const auto now = fe_.skirmish_->world().tick();
        if (now != seen) ++quiet;
        seen = now;
        return quiet > kQuietFrames;
    };
    const bool rested = until(still, kSettleFrames);
    arrival_.clear();
    if (!at_room() && fe_.router_.top() == ScreenId::Campaign) return problem("the campaign page follows, right only after the last mission");
    if (!rested) problem("the ship did not come to rest: " + busy());
    until([&] { return settled() && !bare(fe_.campaign_.mission_match->script(), fe_.skirmish_->world()); }, kBareFrames);
    if (!at_room()) return;
    for (const script::TimelineEntry& e : fe_.campaign_.mission_match->script().runtime().timeline()) {
        if (e.kind != "conversation_line") continue;
        const std::string id = e.detail.substr(0, e.detail.find(' '));
        if (std::find(arrival_.begin(), arrival_.end(), id) == arrival_.end()) arrival_.push_back(id);
    }
}

std::string ShipReport::busy() const {
    if (!at_room()) return "no room is there, screen " + std::to_string(int(fe_.router_.top()));
    const campaign::MissionScript& s = fe_.campaign_.mission_match->script();
    std::string out;
    const auto add = [&out](const std::string& what) { out += (out.empty() ? "" : "; ") + what; };
    const auto& line = s.runtime().timeline();
    if (s.talking()) {
        const auto talk = std::find_if(line.rbegin(), line.rend(), [](const script::TimelineEntry& e) { return e.kind == "conversation_line"; });
        add("talk " + (talk == line.rend() ? std::string("without a line") : talk->detail));
    }
    if (s.skippable()) add("scene " + s.skippable_name());
    if (s.presentation().cinematic) add("cinematic mode on");
    if (s.question_open()) add("a question is open");
    if (const std::string window = window_of(s); !window.empty()) add("window " + window);
    if (RoomWalk::room_name(s, player_).empty()) add("no room camera");
    std::vector<std::string> threads = s.runtime().vm().waiting();
    if (threads.size() > kMostWaiting) threads.resize(kMostWaiting);
    for (const std::string& t : threads) add("thread " + t);
    std::string last;
    for (std::size_t k = line.size() - std::min(line.size(), kLastEvents); k < line.size(); ++k) last += (last.empty() ? "" : ", ") + line[k].kind + " " + line[k].detail;
    add("last events " + last);
    return out;
}

bool ShipReport::bare(const campaign::MissionScript& s, const sim::World& world) const { return RoomWalk::things(s, world, player_).empty() && RoomWalk::buttons(s, player_).empty(); }

ShipReport::Entry ShipReport::enter(const std::vector<std::uint8_t>& state, const sim::World& world, const Press* press, int most_ticks) const {
    Entry out;
    out.copy = again(state, world);
    if (!out.copy.script) return out;
    campaign::MissionScript& s = *out.copy.script;
    script::Vm& vm = s.runtime().vm();
    const std::string home = RoomWalk::room_name(s, player_);
    int tick = 0, acted = 0;
    std::string call = "nothing", act;
    const auto place = [&] {
        const auto at = s.room_state().cameras.find(player_);
        return at == s.room_state().cameras.end() ? std::int64_t(0) : at->second.unit;
    };
    std::int64_t unit = place();
    const auto follow_room = [&] {
        if (place() == unit) return;
        unit = place();
        const std::string now = RoomWalk::room_name(s, player_);
        const std::string& before = out.rooms.empty() ? home : out.rooms.back().room;
        if (now == before) return;
        const std::string by = call + (act.empty() ? "" : ", " + seconds(tick - acted) + " after the walk " + act);
        if (!out.rooms.empty()) {
            out.rooms.back().to = tick;
            out.rooms.back().left_by = by;
        }
        Visit v;
        v.room = now;
        v.by = by;
        v.from = tick;
        out.rooms.push_back(v);
    };
    vm.set_call_hook([&](const script::NativeInfo& native, script::NativeCall& c, bool) {
        follow_room();
        const script::Thread& t = c.th;
        call = native.name + (t.frames.empty() ? "" : " in " + c.vm.program().functions[std::size_t(t.frames.front().fn)].name);
    });
    if (press) push(s, *press);
    int quiet = 0;
    const int most = most_ticks > 0 ? most_ticks : kMostRestSeconds * script::Vm::kTicksPerSecond;
    for (tick = 1; tick <= most && !s.question_open(); ++tick) {
        out.copy.world->step();
        s.step_to(out.copy.world->tick());
        follow_room();
        const bool scene = s.skippable() || s.presentation().cinematic;
        const bool busy = scene || s.talking() || !window_of(s).empty();
        const bool still = !busy && s.presentation().fade(double(vm.now())) <= 0.0;
        if (!out.rooms.empty()) {
            out.rooms.back().scene &= scene;
            if (still && tick % kLookEvery == 0 && !bare(s, *out.copy.world)) out.rooms.back().open = tick;
        }
        quiet = still ? quiet + 1 : 0;
        const bool moved = !press || !out.rooms.empty() || tick > opt_.talk_seconds * script::Vm::kTicksPerSecond;
        if (moved && quiet > kStandTicks && (quiet > kBareTicks || !bare(s, *out.copy.world))) break;
        if (!busy || tick % kEscapeTicks != 0) continue;
        const bool skipped = s.skip_cinematic() || s.skip_talk(campaign::TalkSkip::Whole);
        if (!skipped && !close_window(s) && !(s.planet_panel_shown() && s.planet_panel().back_enabled && s.cancel_planet_panel())) continue;
        act = skipped ? "skipped a scene or talk" : "closed a window";
        acted = tick;
    }
    vm.set_call_hook({});
    return out;
}

MissionCopy ShipReport::again(const std::vector<std::uint8_t>& state, const sim::World& world, std::string* told) const {
    MissionCopy copy = fe_.campaign_.mission_match->copy(world);
    std::string why;
    copy.script->set_bank_dir(campaign_bank_dir());
    copy.script->set_bank_writes(false);
    copy.script->set_attach_point([g = fe_.skirmish_.get()](std::uint32_t unit, const std::string& name, double out[3]) { return g->script_attach_point(unit, name, out); });
    if (!copy.script->restore_state(state, why)) copy.script.reset();
    if (told) *told = why;
    return copy;
}

std::string ShipReport::camera_of(const campaign::MissionScript& s) const {
    const auto at = s.room_state().cameras.find(player_);
    return at == s.room_state().cameras.end() ? std::string() : at->second.camera;
}

static std::vector<std::int32_t> shown_items(const campaign::MissionScript& s, int player) {
    std::vector<std::int32_t> out;
    for (const auto& [id, item] : s.dialogs().items())
        if (s.dialogs().shown(id, player)) out.push_back(id);
    return out;
}

void ShipReport::look_back(Outcome& out, const std::string& camera, const std::vector<std::int32_t>& before) const {
    campaign::MissionScript& s = *out.at.script;
    const std::vector<std::int32_t> now = shown_items(s, player_);
    const auto fresh = [&](std::int32_t id) { return std::find(before.begin(), before.end(), id) == before.end(); };
    std::int32_t button = 0;
    for (const std::int32_t id : now) {
        if (!fresh(id)) continue;
        const campaign::DialogItem* i = s.dialogs().item(id);
        const std::string text = button_text(s, id, player_);
        if (i && i->type == campaign::DialogItemType::Button) button = button ? button : id;
        if (!text.empty() && out.shown.size() < kMostFollowed) out.shown.push_back(text);
    }
    if (out.shown.empty() && std::any_of(now.begin(), now.end(), fresh)) out.shown.push_back("(no words)");
    if (camera_of(s) != camera) out.camera = camera_of(s);
    if (!button || !out.talks.empty() || !out.room.empty() || !out.window.empty()) return;
    campaign::DialogInput press;
    press.player = player_;
    press.item = button;
    s.dialog_input(press);
    for (int k = 0; k < kLookBackSeconds * script::Vm::kTicksPerSecond; ++k) {
        out.at.world->step();
        s.step_to(out.at.world->tick());
    }
    out.back = camera_of(s) == camera && !s.dialogs().shown(button, player_) ? "yes" : "no";
}

namespace {

class ClickEar {
public:
    ClickEar(campaign::MissionScript& s, int player, const ShipReport::Press& press) : s_(s), player_(player), press_(press), tried_(tries()), errors_(vm().stats().errors.size()) {
        vm().set_call_hook([this](const script::NativeInfo& native, script::NativeCall& c, bool bound) {
            if (!mine(c.th)) return;
            threads_[c.th.id] = native.name;
            if (!bound) add(unbound_, native.name);
            if (native.name.rfind("Event", 0) != 0) add(called_, native.name);
            if (native.name == "ConversationDataCanRun" && bound) add(asked_, c.s(0));
        });
    }
    ~ClickEar() { vm().set_call_hook({}); }
    ClickEar(const ClickEar&) = delete;
    ClickEar& operator=(const ClickEar&) = delete;

    void pressed() { held_ = waits(); }
    std::string why() {
        vm().set_call_hook({});
        if (waits()) return "the click is kept and still waits: " + state();
        if (threads_.empty() && tries() == tried_) return held_ ? "the click was kept and then dropped: " + state() : "no trigger took it";
        if (const auto& errors = vm().stats().errors; errors.size() > errors_) return "the script failed: " + errors.back();
        for (const auto& [id, native] : threads_)
            if (const script::Thread* t = vm().thread(id); t && t->live() && !t->frames.empty())
                return "its trigger " + vm().program().functions[std::size_t(t->frames.front().fn)].name + " still waits in " + native;
        for (const std::string& id : asked_)
            if (vm().call_native("ConversationDataCanRun", {script::Value::of_string(id)}).i == 0) return "its talk " + id + " cannot run now";
        if (!unbound_.empty()) return "its trigger ended; not served: " + joined(unbound_);
        return called_.empty() ? "its trigger ended at once" : "its trigger ended; last calls: " + joined(called_);
    }

private:
    script::Vm& vm() { return s_.runtime().vm(); }
    bool mine(const script::Thread& t) const { return press_.item ? t.ev.unit == 0 && t.ev.target == press_.item : t.ev.unit == s_.unit_handle(press_.unit); }
    bool waits() const { return s_.room_state().click_held.unit != 0; }
    long tries() {
        long n = 0;
        for (const script::EventReg& r : s_.runtime().registrations())
            if (const script::TriggerObj* t = r.event == (press_.item ? "DialogControl" : "UnitClick") ? s_.runtime().trigger(r.trigger) : nullptr) n += t->eval_count + t->exec_count;
        return n;
    }
    static void add(std::vector<std::string>& all, const std::string& name) {
        constexpr std::size_t kMostCalls = 10;
        all.erase(std::remove(all.begin(), all.end(), name), all.end());
        all.push_back(name);
        if (all.size() > kMostCalls) all.erase(all.begin());
    }
    static std::string joined(const std::vector<std::string>& all) {
        std::string out;
        for (const std::string& one : all) out += (out.empty() ? "" : ", ") + one;
        return out;
    }
    std::string state() {
        const double now = double(vm().now());
        const auto camera = s_.room_state().cameras.find(player_);
        if (camera != s_.room_state().cameras.end() && camera->second.part(now) < 1.0) return "the camera moves";
        if (s_.presentation().fade(now) > 0.0) return "the picture is dark";
        if (s_.talking() || !s_.captions().empty()) return "a talk runs";
        return s_.unit_cursorable(press_.unit) ? "another click is being served" : "the thing is shut";
    }

    campaign::MissionScript& s_;
    int player_;
    ShipReport::Press press_;
    long tried_;
    std::size_t errors_;
    std::map<std::uint32_t, std::string> threads_;
    std::vector<std::string> called_, unbound_, asked_;
    bool held_ = false;
};

}

void ShipReport::push(campaign::MissionScript& s, const Press& press) const {
    if (!press.item) return s.raise_unit_click(press.unit, player_);
    campaign::DialogInput d;
    d.player = player_;
    d.item = press.item;
    s.dialog_input(d);
}

ShipReport::Outcome ShipReport::follow(const std::vector<std::uint8_t>& state, const sim::World& world, const Press& press) const {
    Outcome out;
    out.at = again(state, world);
    if (!out.at.script) {
        out.followed.push_back("the state could not be copied");
        return out;
    }
    campaign::MissionScript& s = *out.at.script;
    const std::shared_ptr<const campaign::ConversationDefs> defs = fe_.campaign_.mission_match->loaded().talk_defs;
    s.runtime().vm().bind_since(script::kRunVersion, "ConversationDataRun", [&out, &s, defs](script::NativeCall& c) {
        Talk t;
        t.id = c.s(0);
        t.skip = c.i(2);
        t.blocking = c.b(3);
        t.can_run = c.vm.call_native("ConversationDataCanRun", {script::Value::of_string(t.id)}).i != 0;
        t.played = s.conversation_played(t.id);
        campaign::ConversationNode root;
        if (defs && defs->build(t.id, root)) t.lines = lines_of(root);
        out.talks.push_back(t);
        c.block();
        return script::Value{};
    });
    const std::string room = RoomWalk::room_name(s, player_), window = window_of(s);
    const std::size_t before = s.runtime().timeline().size();
    const std::uint64_t music = std::uint64_t(s.music().seq), sounds = s.heard_sounds() ? std::uint64_t(s.heard_sounds()->last()) : 0;
    const std::string view = camera_of(s);
    const std::vector<std::int32_t> items = shown_items(s, player_);
    ClickEar ear(s, player_, press);
    push(s, press);
    ear.pressed();
    int left = opt_.talk_seconds * script::Vm::kTicksPerSecond;
    int scene = (kSceneSeconds - opt_.talk_seconds) * script::Vm::kTicksPerSecond;
    for (; left > 0 && !s.question_open(); --left) {
        out.at.world->step();
        s.step_to(out.at.world->tick());
        if (out.talks.empty() && (s.presentation().cinematic || s.skippable())) {
            if (scene > 0) --scene, ++left;
            continue;
        }
        if (!out.talks.empty() || RoomWalk::room_name(s, player_) != room || window_of(s) != window) left = std::min(left, kAfterTalk);
    }
    if (s.question_open()) out.window = "question";
    if (RoomWalk::room_name(s, player_) != room) out.room = RoomWalk::room_name(s, player_);
    if (window_of(s) != window) out.window = window_of(s);
    const auto& line = s.runtime().timeline();
    for (std::size_t k = std::min(before, line.size()); k < line.size() && out.followed.size() < kMostFollowed; ++k)
        if (std::find(out.followed.begin(), out.followed.end(), line[k].kind) == out.followed.end()) out.followed.push_back(line[k].kind);
    const auto add = [](std::vector<std::string>& all, const std::string& what) {
        if (std::find(all.begin(), all.end(), what) == all.end()) all.push_back(what);
    };
    for (std::size_t k = std::min(before, line.size()); k < line.size(); ++k) {
        if (const char* word = meaning_of(line[k].kind)) add(out.did, line[k].kind == "unit_film" || line[k].kind == "actor_message" || line[k].kind == "transmission" ? std::string(word) + " " + line[k].detail : word);
        if (!means_missing(line[k].kind)) continue;
        std::string what = line[k].kind + " " + line[k].detail;
        if (line[k].kind == "actor_unresolved") {
            const std::string name = line[k].detail.substr(0, line[k].detail.find(' '));
            const auto same = std::count_if(out.at.world->units().begin(), out.at.world->units().end(), [&](const sim::Unit& u) { return u.alive && u.catalog_id == name; });
            what += ", units of this type: " + std::to_string(same);
        }
        add(out.missing, what);
    }
    if (std::uint64_t(s.music().seq) != music) add(out.did, "music");
    if (s.heard_sounds() && std::uint64_t(s.heard_sounds()->last()) != sounds) add(out.did, "sound");
    if (camera_of(s) != view && out.room.empty()) add(out.did, "camera " + camera_of(s));
    if (out.nothing()) out.why = ear.why();
    look_back(out, view, items);
    if (!out.nothing()) out.why.clear();
    s.runtime().vm().bind_since(script::kRunVersion, "ConversationDataRun", [](script::NativeCall&) { return script::Value{}; });
    return out;
}

std::string ShipReport::talk_json(const Talk& t) const {
    const char* kind = !t.can_run ? "does not start" : t.lines == 1 ? "remark" : t.played > 0 ? "repeated" : "new";
    return "{\"id\": " + quoted(t.id) + ", \"kind\": \"" + kind + "\", \"lines\": " + std::to_string(t.lines) + ", \"played\": " + std::to_string(t.played) + ", \"starts\": " + yes(t.can_run) +
           ", \"skip\": " + std::to_string(t.skip) + ", \"blocking\": " + yes(t.blocking) + "}";
}

std::string ShipReport::followed_json(const Outcome& o) const {
    std::string talks;
    for (const Talk& t : o.talks) talks += (talks.empty() ? "" : ", ") + talk_json(t);
    return "\"talks\": [" + talks + "], \"did\": " + list_of(o.did) + ", \"camera\": " + quoted(o.camera) + ", \"shows\": " + list_of(o.shown) + ", \"way_back\": " + quoted(o.back) + ", \"not_resolved\": " + list_of(o.missing) + ", \"leads_to\": " + quoted(o.room) + ", \"window\": " + quoted(o.window) + ", \"nothing\": " + yes(o.nothing()) + ", \"why\": " + quoted(o.why) + ", \"events\": " + list_of(o.followed);
}

void ShipReport::dead_click(const ShipFact& fact, const Outcome& o) {
    if (!o.nothing()) return;
    dead_clicks_ += std::string(dead_clicks_.empty() ? "" : ",") + "\n    {\"after\": " + quoted(fact.after) + ", \"room\": " + quoted(fact.room) + ", \"" + (fact.button ? "button" : "unit") + "\": " + quoted(fact.who) +
                    ", \"why\": " + quoted(o.at.script ? o.why : "the state of the room could not be copied") + "}";
}

void ShipReport::room(const std::vector<std::uint8_t>& state, const sim::World& world, std::set<std::string>& seen, std::string& out) {
    std::string refused;
    const MissionCopy here = again(state, world, &refused);
    if (!here.script) return problem("the state of the ship could not be copied after " + (stop_.empty() ? std::string("the start") : stop_) + ": " + refused);
    const campaign::MissionScript& s = *here.script;
    const std::string name = RoomWalk::room_name(s, player_), room_here = name, way_in = way_in_;
    if (seen.size() >= kMostRooms || !seen.insert(name).second) return;
    if (opt_.say) opt_.say("  room " + name);
    const std::vector<std::uint32_t> things = RoomWalk::things(s, *here.world, player_);
    std::uint32_t centre = sim::kNoTarget;
    if (const auto cam = s.room_state().cameras.find(player_); cam != s.room_state().cameras.end() && cam->second.unit > 0) centre = std::uint32_t(cam->second.unit - 1);
    const sim::Unit* mid = nullptr;
    for (const sim::Unit& u : here.world->units())
        if (u.id == centre) mid = &u;
    std::vector<std::pair<std::string, Press>> doors;
    std::string people, buttons;
    note({stop_, name, {}, 0, false, false, {}, {}, {}, {}, {}, {}}, nullptr);
    for (const sim::Unit& u : here.world->units()) {
        if (!u.alive || u.hidden || u.id == centre) continue;
        const bool click = std::find(things.begin(), things.end(), u.id) != things.end();
        std::vector<std::string> marks;
        for (const auto& [id, tag] : s.text_tags().tags())
            if (tag.on_unit && tag.unit == u.id && tag.transparency < 100 && (tag.visible & campaign::player_bit(player_)) != 0) marks.push_back(tag.background_shown && !tag.background.ref.empty() ? tag.background.ref : strip_text_markup(tag.text));
        ShipFact fact{stop_, name, s.unit_type(s.unit_handle(u.id)), 0, false, click, {}, {}, {}, {}, {}, {}};
        for (const ShipWire& w : opt_.wires)
            if (const int placed = w.who[0] == '#' ? std::atoi(w.who.c_str() + 1) : 0; placed > 0 && s.handle_for_placed(placed) == s.unit_handle(u.id)) fact.placed = placed;
        if (!click) note(fact, nullptr);
        const float far = mid ? std::hypot(float((u.x - mid->x).to_double()), float((u.y - mid->y).to_double())) : 0.0f;
        if (!click && marks.empty() && far > kRoomReach) continue;
        char at[80];
        std::snprintf(at, sizeof at, "%.2f, %.2f], \"far\": %.2f", (u.x).to_double(), (u.y).to_double(), double(far));
        people += std::string(people.empty() ? "" : ",") + "\n        {\"unit\": " + quoted(s.unit_type(s.unit_handle(u.id))) + ", \"id\": " + std::to_string(u.id) + ", \"at\": [" + at +
                  ", \"clickable\": " + yes(click) + ", \"cursor\": " + quoted(s.unit_cursor(u.id)) + ", \"marked\": " + yes(!marks.empty()) + ", \"marks\": " + list_of(marks);
        if (click) {
            const std::uint32_t unit = u.id;
            const Press press{unit, 0};
            const Outcome o = follow(state, world, press);
            people += ", " + followed_json(o);
            dead_click(fact, o);
            note(fact, &o);
            if (!o.room.empty()) doors.emplace_back(o.room, press);
        }
        people += "}";
    }
    for (const std::int32_t item : RoomWalk::buttons(s, player_)) {
        const campaign::DialogItem* i = s.dialogs().item(item);
        const bool on = i && i->enabled.of(player_);
        ShipFact fact{stop_, name, button_text(s, item, player_), 0, true, on, {}, {}, {}, {}, {}, {}};
        if (!on) note(fact, nullptr);
        buttons += std::string(buttons.empty() ? "" : ",") + "\n        {\"button\": " + quoted(button_text(s, item, player_)) + ", \"id\": " + std::to_string(item) + ", \"enabled\": " + yes(on);
        if (on) {
            const Press press{sim::kNoTarget, item};
            const Outcome o = follow(state, world, press);
            buttons += ", " + followed_json(o);
            dead_click(fact, o);
            note(fact, &o);
            if (!o.room.empty()) doors.emplace_back(o.room, press);
        }
        buttons += "}";
    }
    out += std::string(out.empty() ? "" : ",") + "\n      {\"room\": " + quoted(name) + ", \"way_in\": " + quoted(way_in) + ", \"units\": [" + people + "], \"buttons\": [" + buttons + "]}";
    for (const auto& [name, press] : doors)
        if (!seen.count(name)) walk_on(state, world, room_here, name, press, seen, out);
}

void ShipReport::walk_on(const std::vector<std::uint8_t>& state, const sim::World& world, const std::string& from, const std::string& to, const Press& press, std::set<std::string>& seen, std::string& out) {
    Entry there = enter(state, world, &press);
    if (!there.copy.script) return problem("room " + to + ": the state could not be copied");
    const auto visit = std::find_if(there.rooms.begin(), there.rooms.end(), [&](const Visit& v) { return v.room == to; });
    if (visit == there.rooms.end()) return problem("room " + to + " was not reached from " + from + " within " + seconds(int(there.copy.world->tick() - world.tick())) + (there.rooms.empty() ? "" : ", but " + there.rooms.back().room));
    std::string way = "entered after " + seconds(visit->from) + " by " + visit->by;
    if (visit->left_by.empty() || RoomWalk::room_name(*there.copy.script, player_) == to) {
        for (const Visit& v : there.rooms)
            if (!v.left_by.empty()) way += "; " + v.room + " stood " + seconds(v.to - v.from) + " and was left by " + v.left_by;
    } else {
        const std::string left = "room " + to + " stood " + seconds(visit->to - visit->from) + " and was left by " + visit->left_by;
        if (visit->scene && !visit->open) {
            if (std::find(passed_.begin(), passed_.end(), left + ", within a scene") == passed_.end()) passed_.push_back(left + ", within a scene");
            return;
        }
        problem(left + ", " + way);
        way += "; looked at before it was left by " + visit->left_by;
        there = enter(state, world, &press, visit->open ? visit->open : std::max(visit->from, visit->to - 1));
    }
    std::vector<std::uint8_t> next;
    std::string why;
    if (!there.copy.script || !there.copy.script->save_state(next, why)) return problem("room " + to + ": " + (why.empty() ? "the state could not be copied" : why));
    way_in_ = way;
    room(next, *there.copy.world, seen, out);
}

void ShipReport::rooms(std::string& out) {
    std::vector<std::uint8_t> state;
    std::string why;
    if (!fe_.campaign_.mission_match->script().save_state(state, why)) return problem("the ship keeps no state: " + why);
    std::set<std::string> seen;
    const campaign::MissionScript& s = fe_.campaign_.mission_match->script();
    way_in_ = "the ship begins here";
    if (!s.planet_panel_shown() && !bare(s, fe_.skirmish_->world())) return room(state, fe_.skirmish_->world(), seen, out);
    if (bare(s, fe_.skirmish_->world())) bare_ = busy();
    Entry on = enter(state, fe_.skirmish_->world(), nullptr);
    if (!on.copy.script || !on.copy.script->save_state(state, why)) return problem("the ship could not be walked on with: " + why);
    way_in_ += on.copy.script->planet_panel_shown() ? "; the star map stays open" : "";
    if (!bare_.empty() && !bare(*on.copy.script, *on.copy.world)) bare_ = "things come after the walk went on by " + seconds(int(on.copy.world->tick() - fe_.skirmish_->world().tick())) + "; before: " + bare_;
    room(state, *on.copy.world, seen, out);
}

int ShipReport::planet_to(const std::string& map) {
    std::vector<std::uint8_t> state;
    std::string why;
    const campaign::MissionScript& s = fe_.campaign_.mission_match->script();
    if (!s.save_state(state, why)) return 0;
    for (const auto& planet : s.planet_panel().planets) {
        const MissionCopy copy = again(state, fe_.skirmish_->world());
        if (!copy.script) continue;
        open_star_map(*copy.script, player_);
        if (!copy.script->launch_planet(planet.id, opt_.difficulty)) continue;
        for (int k = 0; k < kLaunchSeconds * script::Vm::kTicksPerSecond && copy.script->transition().next_map.empty(); ++k) {
            copy.world->step();
            copy.script->step_to(copy.world->tick());
        }
        if (stem(copy.script->transition().next_map) == map) return planet.id;
    }
    return 0;
}

void ShipReport::note(ShipFact fact, const Outcome* o) {
    if (opt_.wires.empty()) return;
    if (o) {
        for (const Talk& t : o->talks) fact.talks.push_back(t.id);
        fact.events = o->followed;
        fact.leads_to = o->room;
        fact.window = o->window;
        fact.camera = o->camera;
        fact.shown = o->shown;
    }
    facts_.push_back(std::move(fact));
}

std::string ShipReport::mission_stem(const std::string& name) {
    if (name.empty() || name == "*") return name;
    fe_.read_campaign_flows();
    for (const campaign::CampaignFlow& flow : fe_.campaign_.camp_flows)
        for (const campaign::MissionInfo& m : flow.missions)
            if (!m.map_path.empty() && (stem(m.map_path) == folded(name) || folded(m.id) == folded(name))) return stem(m.map_path);
    return folded(name);
}

std::string ShipReport::wires_json() {
    std::string out;
    for (const ShipWire& w : opt_.wires) {
        ShipWire at = w;
        at.after = mission_stem(w.after);
        const ShipAnswer a = answer_ship_wire(at, facts_);
        out += std::string(out.empty() ? "" : ",") + "\n    {\"line\": " + std::to_string(w.line) + ", \"after\": " + quoted(w.after) + ", \"room\": " + quoted(w.room) + ", \"who\": " + quoted(w.who) +
               ", \"expected\": " + quoted(w.expected) + ", \"answer\": " + quoted(a.word) + ", \"got\": " + quoted(a.got) + "}";
        if (opt_.say) opt_.say(a.word + " | " + w.after + "; " + w.room + "; " + w.who + "; " + w.expected + (a.got.empty() ? "" : " | " + a.got));
    }
    return out;
}

bool ShipReport::launch(const std::string& map, std::string& way) {
    std::string path;
    fe_.read_campaign_flows();
    for (const campaign::CampaignFlow& flow : fe_.campaign_.camp_flows)
        for (const campaign::MissionInfo& m : flow.missions)
            if (path.empty() && (stem(m.map_path) == map || folded(m.id) == map)) path = m.map_path;
    if (path.empty()) return problem("no mission " + map), false;
    fe_.campaign_.camp_difficulty = opt_.difficulty;
    if (at_room())
        if (const int planet = planet_to(stem(path)); planet > 0) {
            way = "star map";
            open_star_map(fe_.campaign_.mission_match->script(), player_);
            fe_.skirmish_->mission_input({MissionInputKind::PlanetSelect, std::uint32_t(planet)});
            frame();
            frame();
            fe_.skirmish_->mission_input({MissionInputKind::PlanetLaunch, std::uint32_t(planet), opt_.difficulty});
            if (until([&] { return landed(stem(path)); }, kLoadFrames)) return true;
        }
    way = "straight";
    fe_.release_match();
    fe_.router_.replace(ScreenId::Campaign);
    return fe_.story_go(path, "Continue to story") && until([&] { return landed(stem(path)); }, kLoadFrames);
}

bool ShipReport::win(std::string& why) {
    for (int k = 0; k < 5; ++k) frame();
    if (!fe_.campaign_.mission_match) return why = "the mission did not start", false;
    campaign::MissionScript& s = fe_.campaign_.mission_match->script();
    script::Vm& vm = s.runtime().vm();
    const script::Program& p = vm.program();
    int fn = -1;
    for (const auto& [name, at] : p.function_index)
        if (name.size() >= opt_.ending.size() && name.compare(name.size() - opt_.ending.size(), std::string::npos, opt_.ending) == 0 && (fn < 0 || at < fn)) fn = at;
    if (fn < 0) return why = "no function ends with " + opt_.ending, false;
    const script::Value* won = vm.global("c_gameOverVictory");
    std::vector<script::Value> args;
    for (const int type : p.functions[std::size_t(fn)].params) {
        const bool flag = p.type(type).kind == script::TypeKind::Bool;
        args.push_back(flag ? script::Value::of_bool(true) : script::Value::of_int(args.empty() ? player_ : won ? won->i : 0));
    }
    vm.spawn(fn, args, script::EventContext{}, 0);
    if (!until([&] { return fe_.router_.top() == ScreenId::GameResult || at_room(); }, kEndFrames)) return why = "the mission did not end", false;
    keep_stop(stop_won_);
    if (at_room()) return true;
    click("result/return");
    int page = 0;
    const bool over = until([&] { return at_room() || (page = fe_.router_.top() == ScreenId::Campaign ? page + 1 : 0) > kPageFrames; }, kLoadFrames);
    if (over && !at_room() && campaign_ends(folded(stop_won_))) {
        ending_.insert(ending_.begin(), "end of the campaign");
        shell::ShellCtx ctx{fe_, fe_.settings_, fe_.fx_, fe_.router_};
        if (ctx.continue_to_room() && until([&] { return at_room(); }, kLoadFrames)) ending_.push_back("free ship");
        return true;
    }
    return at_room() || (why = "no ship after the mission: " + busy() + (fe_.load_.match_error.empty() ? "" : ", " + fe_.load_.match_error), false);
}

bool ShipReport::campaign_ends(const std::string& map) const {
    if (!ending_.empty()) return true;
    for (const campaign::CampaignFlow& flow : fe_.campaign_.camp_flows)
        for (auto m = flow.missions.rbegin(); m != flow.missions.rend(); ++m)
            if (m->mission) {
                if (stem(m->map_path) == map || folded(m->id) == map) return true;
                break;
            }
    return false;
}

bool ShipReport::wanted(const std::string& after) const {
    return opt_.stops.empty() || std::any_of(opt_.stops.begin(), opt_.stops.end(), [&](const std::string& s) { return folded(s) == folded(after); });
}

void ShipReport::keep_stop(const std::string& after) const {
    if (opt_.keep.empty()) return;
    std::error_code ec;
    const fs::path to = omc::platform::u8path(opt_.keep) / omc::platform::u8path(folded(after));
    fs::remove_all(to, ec);
    fs::create_directories(to, ec);
    for (fs::directory_iterator it(omc::platform::u8path(campaign_bank_dir()), ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file()) fs::copy_file(it->path(), to / it->path().filename(), ec);
}

bool ShipReport::take_stop(const std::string& after) {
    std::error_code ec;
    const fs::path from = omc::platform::u8path(opt_.from) / omc::platform::u8path(folded(after)), to = omc::platform::u8path(campaign_bank_dir());
    if (!fs::is_directory(from, ec)) return false;
    fe_.release_match();
    fe_.router_.replace(ScreenId::Campaign);
    std::vector<fs::path> old;
    for (fs::directory_iterator it(to, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file()) old.push_back(it->path());
    for (const fs::path& p : old) fs::remove(p, ec);
    for (fs::directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file()) fs::copy_file(it->path(), to / it->path().filename(), ec);
    fe_.campaign_.camp_done = load_campaign_progress();
    fe_.campaign_.camp_difficulty = opt_.difficulty;
    return !ec;
}

std::string ShipReport::run() {
    std::string stops;
    shell::ShellCtx ctx{fe_, fe_.settings_, fe_.fx_, fe_.router_};
    fe_.read_campaign_flows();
    if (!fe_.campaign_.camp_flows.empty() && fe_.campaign_.camp_sel < 0) fe_.campaign_.camp_sel = 0;
    fe_.router_.replace(ScreenId::Campaign);
    const auto look = [&](const std::string& after, const std::string& way, const std::string& why) {
        std::string rooms_out;
        stop_ = mission_stem(after);
        windows_.clear();
        passed_.clear();
        bare_.clear();
        const campaign::MissionScript* script = why.empty() && fe_.campaign_.mission_match ? &fe_.campaign_.mission_match->script() : nullptr;
        if (why.empty() && at_room()) {
            settle_ship();
            if (wanted(after) && (!opt_.last_only || opt_.won.empty() || after == opt_.won.back()) && at_room()) rooms(rooms_out);
        }
        stops += std::string(stops.empty() ? "" : ",") + "\n    {\"after\": " + quoted(after) + ", \"way\": " + quoted(way) + ", \"map\": " + quoted(stem(fe_.load_.match_map_path)) + ", \"trouble\": " + quoted(why) +
                 ", \"on_arrival\": " + list_of(why.empty() ? arrival_ : std::vector<std::string>()) + ", \"end\": " + list_of(ending_) + ", \"nothing_to_click\": " + app::quoted(bare_) + ", \"passed\": " + list_of(passed_) + ", \"windows_on_arrival\": " + list_of(windows_) + ", \"noises\": " + list_of(noises_of(script)) + ", \"windows_empty\": " + list_of(empty_windows(script)) + ", \"rooms\": [" + rooms_out + "]}";
    };
    if (!opt_.from.empty()) {
        for (const std::string& name : opt_.stops) {
            if (opt_.say) opt_.say("stop " + name);
            const bool there = take_stop(name) && ctx.continue_to_room("Continue to story") && until([&] { return at_room(); }, kLoadFrames);
            if (!there) problem(name + ": this stop was not kept or does not start");
            look(name, "kept", there ? "" : "no ship");
        }
    } else if (!ctx.begin_campaign(opt_.difficulty) || !until([&] { return at_room(); }, kLoadFrames)) {
        problem("the campaign does not begin, screen " + std::to_string(int(fe_.router_.top())) + (fe_.load_.match_error.empty() ? "" : ": " + fe_.load_.match_error));
    } else {
        look("", "begin", "");
        for (const std::string& name : opt_.won) {
            const std::string map = folded(name);
            if (opt_.say) opt_.say("mission " + map);
            std::string way, why;
            stop_won_ = name;
            ending_.clear();
            if (!launch(map, way)) why = "the mission does not start";
            else win(why);
            if (!why.empty()) problem(map + ": " + why);
            look(name, way, why);
            if (!why.empty() && !at_room() && !(ctx.continue_to_room() && until([&] { return at_room(); }, kLoadFrames))) break;
        }
    }
    const std::string wires = opt_.wires.empty() ? std::string() : "\n  \"wires\": [" + wires_json() + "],";
    return "{\n  \"stops\": [" + stops + "]," + wires + "\n  \"clicks_that_did_nothing\": [" + dead_clicks_ + "],\n  \"problems\": " + list_of(problems_) + "\n}\n";
}

}
