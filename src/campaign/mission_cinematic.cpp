#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/audio.hpp"
#include "omc/script/script_math.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

bool flag(const char* name) {
    const char* e = std::getenv(name);
    return e && *e && *e != '0';
}

double color_part(std::int64_t v, int k) {
    if (!(v >> 60)) return 0.0;
    const int shift = k == 0 ? 42 : k == 1 ? 28 : k == 2 ? 14 : 0;
    return double((v >> shift) & 0x3FFF) / 10000.0;
}

double ramp(double tick, std::int64_t t0, std::int64_t t1) {
    if (t1 <= t0 || tick >= double(t1)) return 1.0;
    if (tick <= double(t0)) return 0.0;
    return (tick - double(t0)) / double(t1 - t0);
}

constexpr int kModeLetterboxed = 1, kModeConsole = 2;

}

double MissionScript::Presentation::letterbox(double tick) const {
    const double from = ui_mode_from == kModeLetterboxed ? 1.0 : 0.0;
    const double to = ui_mode == kModeLetterboxed ? 1.0 : 0.0;
    return from + (to - from) * ramp(tick, mode_start, mode_end);
}

void MissionScript::Presentation::turn_to(int mode, std::int64_t now, std::int64_t ticks, bool jumps) {
    const double bars = letterbox(double(now));
    if (mode != ui_mode) {
        ui_mode_from = !jumps && mode != kModeLetterboxed && bars > 0.0 ? kModeLetterboxed : ui_mode;
        ui_mode = mode;
    }
    const double done = jumps ? 0.0 : mode == kModeLetterboxed ? bars : ui_mode_from == kModeLetterboxed ? 1.0 - bars : 0.0;
    mode_end = now + ticks;
    mode_start = done >= 1.0 ? mode_end : mode_end - std::int64_t(std::llround(double(ticks) / (1.0 - done)));
}

double MissionScript::Presentation::fade(double tick) const {
    return fade_from + (fade_to - fade_from) * ramp(tick, fade_start, fade_end);
}

bool MissionScript::Presentation::console_shown(std::int64_t tick) const {
    if (cinematic) return false;
    return ui_mode == kModeConsole && (tick >= mode_end || ui_mode_from == kModeConsole);
}

static StoryKind first_kind(StoryPanel panel) {
    return panel == StoryPanel::Store ? StoryKind::Category : panel == StoryPanel::Research ? StoryKind::Track : panel == StoryPanel::Troops ? StoryKind::Troop : StoryKind::Report;
}

void MissionScript::set_ui_frame_visible(int player, std::int64_t frame, bool shown) {
    const std::int64_t key = std::int64_t(player) * 1000 + frame;
    const auto was = ui_frames_.find(key);
    const bool opens = shown && (was == ui_frames_.end() || !was->second);
    ui_frames_[key] = shown;
    if (shown) ui_frames_named_.insert(key);
    else ui_frames_named_.erase(key);
    if (!opens || player != 1) return;
    const StoryPanel panel = story_panel_shown();
    if (planet_panel_shown() ? planet_panel_.planets.empty() : panel != StoryPanel::Count && story_.entries(first_kind(panel)).empty())
        rt_.log("window_empty", "window " + std::to_string(frame) + " opens before its entries are there");
}

bool MissionScript::ui_frame_shown(int player, const char* frame_const, std::int64_t fallback) const {
    static const bool old = [] {
        const char* e = std::getenv("OMC_UI_FRAMES_OLD");
        return e && *e && *e != '0';
    }();
    if (old) return true;
    const script::Value* v = rt_.vm().global(frame_const);
    const std::int64_t frame = v && v->i >= 0 ? v->i : fallback;
    const auto it = ui_frames_.find(std::int64_t(player) * 1000 + frame);
    return it == ui_frames_.end() || it->second;
}

bool MissionScript::ui_frame_named(int player, const char* frame_const) const {
    if (flag("OMC_NAMED_FRAMES_OLD")) return false;
    const script::Value* v = rt_.vm().global(frame_const);
    return v && v->i >= 0 && ui_frames_named_.count(std::int64_t(player) * 1000 + v->i) != 0;
}

std::size_t MissionScript::units_paused() const {
    std::size_t n = 0;
    for (const sim::Unit& u : world_.units())
        if (u.alive && u.script_paused) ++n;
    return n;
}

bool MissionScript::runs(const Skippable& s) const {
    if (!s.thread) return false;
    const script::Thread* t = const_cast<script::Vm&>(rt_.vm()).thread(s.thread);
    if (!t || t->state == script::ThreadState::Done || t->state == script::ThreadState::Failed) return false;
    return s.depth < t->frames.size() && t->frames[s.depth].fn == s.fn;
}

bool MissionScript::skippable() const {
    if (runs(skippable_)) return true;
    for (const Skippable& s : skippable_around_)
        if (runs(s)) return true;
    return false;
}

std::string MissionScript::skippable_name() const {
    const Skippable* s = runs(skippable_) ? &skippable_ : nullptr;
    for (std::size_t k = skippable_around_.size(); !s && k-- > 0;)
        if (runs(skippable_around_[k])) s = &skippable_around_[k];
    const auto& functions = rt_.vm().program().functions;
    return s && s->fn >= 0 && std::size_t(s->fn) < functions.size() ? functions[std::size_t(s->fn)].name : std::string();
}

bool MissionScript::skip_cinematic() {
    if (flag("OMC_CINEMATIC_SKIP_OLD") || !skippable()) return false;
    while (!runs(skippable_) && !skippable_around_.empty()) {
        skippable_ = skippable_around_.back();
        skippable_around_.pop_back();
    }
    const Skippable sk = skippable_;
    skippable_ = Skippable{};
    if (!rt_.unwind(sk.thread, sk.depth)) return false;
    ++skips_;
    if (!ending_.left) ending_.film.clear();
    rt_.log("skip", "skippable section ended by the player");
    if (sk.on_skip)
        if (script::TriggerObj* t = rt_.trigger(sk.on_skip); t && t->function >= 0) {
            const std::uint32_t id =
                rt_.vm().spawn(t->function, {Value::of_bool(sk.test_conds), Value::of_bool(true)}, script::EventContext{}, sk.on_skip);
            rt_.vm().run_thread_now(id);
        }
    return true;
}

const std::vector<std::int64_t>& MissionScript::selection(int script_player) const {
    static const std::vector<std::int64_t> none;
    auto it = selections_.find(script_player);
    return it == selections_.end() ? none : it->second;
}

void MissionScript::fire_selected(int script_player, std::int64_t handle, bool state) {
    script::EventContext ev;
    ev.unit = handle;
    ev.player = script_player;
    const std::int64_t any = script_const("c_playerAny", 16);
    unit_event_fires_["UnitSelected"] += rt_.fire(
        "UnitSelected",
        [this, script_player, handle, state, any](const script::EventReg& r) {
            if (r.args.size() > 1 && r.args[1].i != 0 && rt_.resolve_unitref(r.args[1].i) != handle) return false;
            if (r.args.size() > 2 && r.args[2].i != any && r.args[2].i != script_player) return false;
            return r.args.size() < 4 || (r.args[3].i != 0) == state;
        },
        ev);
}

void MissionScript::observe_selection(int script_player, const std::vector<std::int64_t>& handles) {
    static const bool old = flag("OMC_SCRIPT_SELECT_OLD");
    if (old) return;
    std::vector<std::int64_t>& cur = selections_[script_player];
    if (cur == handles) return;
    for (std::int64_t h : handles)
        if (std::find(cur.begin(), cur.end(), h) == cur.end()) fire_selected(script_player, h, true);
    for (std::int64_t h : cur)
        if (std::find(handles.begin(), handles.end(), h) == handles.end()) fire_selected(script_player, h, false);
    cur = handles;
}

void MissionScript::scan_properties() {
    static const bool old = flag("OMC_SCRIPT_SELECT_OLD");
    if (old) return;
    const auto& regs = rt_.registrations();
    bool any = false;
    for (const script::EventReg& r : regs)
        if (r.event == "UnitProperty" && !r.done) any = true;
    if (!any) return;
    auto value_of = [](const sim::Unit& u, int prop) -> double {
        switch (prop) {
            case 0: return u.hp.to_double();
            case 1: return u.hp_max.raw() > 0 ? 100.0 * u.hp.to_double() / u.hp_max.to_double() : 0.0;
            case 2: return u.hp_max.to_double();
            case 4: return u.energy.to_double();
            case 6: return u.energy_max.to_double();
            case 8: return u.shields.to_double();
            case 9: return u.shields_max.raw() > 0 ? 100.0 * u.shields.to_double() / u.shields_max.to_double() : 0.0;
            case 10: return u.shields_max.to_double();
            default: return NAN;
        }
    };
    static const bool shared_old = flag("OMC_SCRIPT_PROPERTY_SHARED_OLD");
    const bool own_values = !shared_old && !rt_.vm().first_run_version();
    for (std::size_t i = 0; i < regs.size(); ++i) {
        const script::EventReg r = rt_.registrations()[i];
        if (r.event != "UnitProperty" || r.done || r.args.size() < 3) continue;
        const int prop = int(r.args[2].i);
        const std::int64_t only = r.args[1].i ? rt_.resolve_unitref(r.args[1].i) : 0;
        if (own_values && r.args[1].i && !only) continue;
        for (const sim::Unit& u : world_.units()) {
            const std::int64_t h = unit_handle(u.id);
            if (only && only != h) continue;
            const double v = u.alive ? value_of(u, prop) : 0.0;
            if (std::isnan(v)) break;
            const auto key = std::make_pair(u.id, own_values ? int(i) : prop);
            auto it = prop_seen_.find(key);
            if (it == prop_seen_.end()) {
                prop_seen_.emplace(key, v);
                continue;
            }
            if (it->second == v) continue;
            const double before = it->second;
            it->second = v;
            if (!u.alive) continue;
            script::EventContext ev;
            ev.unit = h;
            ev.player = script_player(u.player);
            ev.property = prop;
            ev.amount = v - before;
            if (rt_.fire_registration(i, ev)) ++unit_event_fires_["UnitProperty"];
        }
    }
}

void MissionScript::bind_cinematic() {
    script::Vm& vm = rt_.vm();
    if (flag("OMC_CINEMATIC_OLD")) return;
    auto ticks = [](double seconds) {
        return seconds <= 0 ? std::int64_t(0) : script::whole_number(std::ceil(seconds * script::Vm::kTicksPerSecond));
    };
    auto has_human = [this](std::int64_t pg) {
        const script::PlayerGroupObj* g = rt_.vm().as<script::PlayerGroupObj>(pg);
        if (!g) return false;
        for (int p : g->players)
            if (world_player(p) == 0) return true;
        return false;
    };

    vm.bind("CinematicMode", [this, has_human, ticks](NativeCall& c) {
        rt_.log("cinematic", c.b(1) ? "on" : "off");
        if (!has_human(c.i(0))) return Value{};
        if (c.b(1) && !presentation_.cinematic) ui_frames_named_.clear();
        marks_.scene.console_back = presentation_.cinematic && !c.b(1) && c.argc > 2 && !flag("OMC_CINEMATIC_TIME_OLD") ? rt_.vm().now() + ticks(c.f(2)) : 0;
        if (presentation_.cinematic && !c.b(1)) marks_.scene.items.flyer_show = -1;
        presentation_.cinematic = c.b(1);
        return Value{};
    });
    vm.bind("TriggerSkippableBegin", [this, has_human](NativeCall& c) {
        if (flag("OMC_CINEMATIC_SKIP_OLD") || c.th.frames.empty() || !has_human(c.i(0))) return Value{};
        const std::int64_t trig = c.th.frames.back().trigger;
        std::size_t d = c.th.frames.size() - 1;
        while (trig != 0 && d > 0 && c.th.frames[d - 1].trigger == trig) --d;
        skippable_around_.erase(std::remove_if(skippable_around_.begin(), skippable_around_.end(), [this](const Skippable& s) { return !runs(s); }), skippable_around_.end());
        if (skippable_.thread != c.th.id && runs(skippable_) && !flag("OMC_FILM_ESCAPE_OLD")) skippable_around_.push_back(skippable_);
        skippable_.thread = c.th.id;
        skippable_.depth = d;
        skippable_.fn = c.th.frames[d].fn;
        skippable_.on_skip = c.i(2);
        skippable_.test_conds = c.b(3);
        rt_.log("skippable", "begin");
        return Value{};
    });
    vm.bind("TriggerSkippableEnd", [this](NativeCall& c) {
        for (std::size_t i = skippable_around_.size(); i-- > 0;)
            if (skippable_around_[i].thread == c.th.id) skippable_around_.erase(skippable_around_.begin() + std::ptrdiff_t(i));
        if (skippable_.thread == c.th.id) {
            skippable_ = Skippable{};
            rt_.log("skippable", "end");
        }
        return Value{};
    });
    vm.bind("UISetMode", [this, has_human, ticks](NativeCall& c) {
        if (!has_human(c.i(0))) return Value{};
        const std::int64_t now = rt_.vm().now();
        const int mode = int(c.i(1));
        const bool jumps = flag("OMC_SCENE_BARS_OLD");
        if (mode == presentation_.ui_mode && (jumps || now + ticks(c.f(2)) >= presentation_.mode_end)) return Value{};
        if (mode != kModeConsole) ui_frames_named_.clear();
        presentation_.turn_to(mode, now, ticks(c.f(2)), jumps);
        rt_.log("ui_mode", std::to_string(mode));
        return Value{};
    });
    vm.bind("UISetWorldVisible", [this, has_human](NativeCall& c) {
        if (has_human(c.i(0))) presentation_.world_visible = c.b(1);
        return Value{};
    });
    vm.bind("UISetCursorVisible", [this, has_human](NativeCall& c) {
        if (has_human(c.i(0))) presentation_.cursor_visible = c.b(1);
        return Value{};
    });
    vm.bind("CinematicFade", [this, ticks](NativeCall& c) {
        const std::int64_t now = rt_.vm().now();
        const std::int64_t n = ticks(c.f(1));
        Presentation& p = presentation_;
        p.fade_from = p.fade(double(now));
        if (c.b(0)) {
            p.fade_to = 0.0;
        } else {
            const double transparency = c.argc > 4 ? std::clamp(c.f(4), 0.0, 100.0) : 0.0;
            p.fade_to = 1.0 - transparency / 100.0;
            if (c.argc > 3) {
                p.fade_r = color_part(c.i(3), 0);
                p.fade_g = color_part(c.i(3), 1);
                p.fade_b = color_part(c.i(3), 2);
            }
        }
        p.fade_start = now;
        p.fade_end = now + n;
        rt_.log("fade", std::string(c.b(0) ? "in " : "out ") + std::to_string(n) + " ticks");
        if (c.argc > 5 && c.b(5) && n > 0) c.wait_ticks(n);
        return Value{};
    });
    vm.bind("UnitPauseAll", [this](NativeCall& c) {
        const bool on = c.b(0);
        for (std::uint32_t id = 0; id < std::uint32_t(world_.units().size()); ++id) {
            sim::Unit& u = world_.unit(id);
            pause_with_all(u, on);
        }
        rt_.log("pause_all", on ? "on" : "off");
        return Value{};
    });

    if (flag("OMC_SCRIPT_SELECT_OLD")) return;
    vm.bind("UnitSelect", [this](NativeCall& c) {
        const std::int64_t h = c.i(0);
        if (!unit(h)) return Value{};
        std::vector<std::int64_t>& cur = selections_[int(c.i(1))];
        auto it = std::find(cur.begin(), cur.end(), h);
        if (c.b(2) && it == cur.end()) {
            cur.push_back(h);
            ++selection_seq_;
            fire_selected(int(c.i(1)), h, true);
        } else if (!c.b(2) && it != cur.end()) {
            cur.erase(it);
            ++selection_seq_;
            fire_selected(int(c.i(1)), h, false);
        }
        return Value{};
    });
    vm.bind("UnitGroupSelect", [this](NativeCall& c) {
        const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(c.i(0));
        if (!g) return Value{};
        const int player = int(c.i(1));
        const std::vector<std::int64_t> units = g->units;
        std::vector<std::int64_t>& cur = selections_[player];
        std::vector<std::int64_t> turned;
        for (std::int64_t h : units) {
            const auto it = std::find(cur.begin(), cur.end(), h);
            if (!unit(h) || c.b(2) == (it != cur.end())) continue;
            if (c.b(2)) cur.push_back(h);
            else cur.erase(it);
            turned.push_back(h);
        }
        if (!turned.empty()) ++selection_seq_;
        for (std::int64_t h : turned) fire_selected(player, h, c.b(2));
        return Value{};
    });
    vm.bind("UnitClearSelection", [this](NativeCall& c) {
        std::vector<std::int64_t>& cur = selections_[int(c.i(0))];
        if (cur.empty()) return Value{};
        const std::vector<std::int64_t> was = cur;
        cur.clear();
        ++selection_seq_;
        for (std::int64_t h : was) fire_selected(int(c.i(0)), h, false);
        return Value{};
    });
    vm.bind("UnitIsSelected", [this](NativeCall& c) {
        const std::vector<std::int64_t>& cur = selection(int(c.i(1)));
        return Value::of_bool(std::find(cur.begin(), cur.end(), c.i(0)) != cur.end());
    });
    vm.bind("UnitGroupSelected", [this](NativeCall& c) { return Value::of_handle(new_group(selection(int(c.i(0))))); });
    vm.bind("EventUnitProperty", [](NativeCall& c) { return Value::of_int(c.th.ev.property); });
    vm.bind("EventUnitPropertyChangeFixed", [](NativeCall& c) { return Value::of_fixed(c.th.ev.amount); });
    vm.bind("EventUnitPropertyChangeInt", [](NativeCall& c) { return Value::of_int(script::whole_number(c.th.ev.amount)); });
}

void MissionScript::bind_music() {
    if (flag("OMC_MISSION_MUSIC_OLD")) return;
    script::Vm& vm = rt_.vm();
    auto local = [this](NativeCall& c) {
        const script::PlayerGroupObj* g = rt_.vm().as<script::PlayerGroupObj>(c.i(0));
        bool human = false;
        if (g)
            for (int p : g->players)
                if (world_player(p) == 0) human = true;
        return human;
    };
    auto for_music = [this, local](NativeCall& c) {
        const std::int64_t music = script_const("c_soundtrackCategoryMusic", -1);
        return local(c) && (music < 0 || c.i(1) == music);
    };
    auto bed = [this, local, old = native_switch("OMC_AMBIENCE_TRACK_OLD")](NativeCall& c) -> Ambience* {
        const std::int64_t kind = script_const("c_soundtrackCategoryAmbience", -1);
        return !old && kind >= 0 && c.i(1) == kind && local(c) ? &hub_.screens.ambience : nullptr;
    };
    const bool cue_old = native_switch("OMC_SOUNDTRACK_CUE_OLD"), stop_old = native_switch("OMC_SOUNDTRACK_STOP_OLD");
    auto cue_of = [this, cue_old](NativeCall& c) {
        if (cue_old || !cat_ || c.argc < 5 || c.i(3) < 0) return -1;
        const std::string track = c.s(2), asked = std::to_string(c.i(3));
        const data::Soundtrack st = data::resolve_soundtrack(*cat_, track);
        const bool found = c.i(3) < std::int64_t(st.cue_sounds.size()) && !st.cue_sounds[std::size_t(c.i(3))].empty();
        rt_.log("soundtrack_cue", track + " " + asked + " of " + std::to_string(st.cues) + " counted from 0: " + (found ? st.cue_sounds[std::size_t(c.i(3))] : "none, " + st.master_sound));
        if (st.cues > 1 && c.i(4) > 0) note_unsupported("section " + std::to_string(c.i(4)) + " of soundtrack " + track);
        if (!found && st.cues > 1) note_unsupported("cue " + asked + " of soundtrack " + track);
        return found ? int(c.i(3)) : -1;
    };
    vm.bind("SoundtrackPlay", [this, for_music, cue_of, cue_old, bed](NativeCall& c) {
        if (Ambience* a = bed(c)) a->play(c.s(2), cue_of(c), c.argc > 5 && c.b(5)), rt_.log("ambience", c.s(2));
        if (!for_music(c)) return Value{};
        music_.soundtrack = c.s(2);
        music_.cue = cue_of(c);
        if (c.argc > 5 && c.b(5)) {
            music_.fallback = c.s(2);
            music_.fallback_cue = music_.cue;
        }
        music_.paused = false;
        ++music_.plays;
        ++music_.seq;
        rt_.log("soundtrack", c.s(2));
        if (const int cues = cue_old && cat_ && c.argc > 4 && c.i(3) >= 0 ? data::resolve_soundtrack(*cat_, c.s(2)).cues : 0; cues > 1)
            note_unsupported("cue " + std::to_string(c.i(3)) + " section " + std::to_string(c.i(4)) + " of " + std::to_string(cues) + " cues of soundtrack " + c.s(2));
        return Value{};
    });
    vm.bind("SoundtrackDefault", [this, for_music, cue_of, bed](NativeCall& c) {
        if (Ambience* a = bed(c)) a->standard(c.s(2), cue_of(c)), rt_.log("ambience_default", c.s(2));
        if (!for_music(c)) return Value{};
        music_.fallback = c.s(2);
        music_.fallback_cue = cue_of(c);
        if (music_.soundtrack.empty()) {
            music_.soundtrack = music_.fallback;
            music_.cue = music_.fallback_cue;
            ++music_.seq;
        }
        rt_.log("soundtrack_default", c.s(2));
        return Value{};
    });
    auto stop = [this, for_music, bed](NativeCall& c) {
        if (Ambience* a = bed(c)) a->stop(c.argc <= 2 || c.b(2), false), rt_.log("ambience", "stop");
        if (!for_music(c)) return Value{};
        music_.soundtrack.clear();
        music_.cue = c.argc > 2 && !c.b(2) ? data::kSoundtrackCut : -1;
        ++music_.stops;
        ++music_.seq;
        rt_.log("soundtrack", "stop");
        return Value{};
    };
    vm.bind("SoundtrackStop", [this, for_music, stop, stop_old, bed](NativeCall& c) {
        if (Ambience* a = bed(c); a && !stop_old && room_rules_) return a->stop(c.argc <= 2 || c.b(2), true), rt_.log("ambience", "stop"), Value{};
        if (stop_old || !room_rules_ || music_.fallback.empty()) return stop(c);
        if (!for_music(c)) return Value{};
        music_.soundtrack = music_.fallback;
        music_.cue = music_.fallback_cue;
        ++music_.stops;
        ++music_.seq;
        rt_.log("soundtrack", "stop, default " + music_.fallback);
        return Value{};
    });
    vm.bind("SoundtrackStopCurrent", stop);
    vm.bind("SoundtrackPause", [this, for_music, bed](NativeCall& c) {
        if (Ambience* a = bed(c)) a->hold(c.b(2), c.argc > 3 && c.b(3)), rt_.log("ambience", c.b(2) ? "pause" : "go on");
        if (!for_music(c)) return Value{};
        if (music_.paused != c.b(2)) {
            music_.paused = c.b(2);
            music_.fade = c.argc > 3 && c.b(3);
            ++music_.seq;
        }
        return Value{};
    });
    vm.bind("SoundtrackSetContinuous", [this, for_music, bed, old = native_switch("OMC_AMBIENCE_TERRAIN_OLD")](NativeCall& c) {
        if (Ambience* a = old ? nullptr : bed(c)) a->unbroken(c.b(2)), rt_.log("ambience", c.b(2) ? "continuous" : "with pauses");
        if (!for_music(c)) return Value{};
        music_.continuous = c.b(2) ? 1 : 0;
        if (!old) ++music_.seq;
        return Value{};
    });
}

}
