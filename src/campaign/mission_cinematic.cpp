#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>

#include "omc/campaign/mission_script.hpp"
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

double ramp(std::int64_t tick, std::int64_t t0, std::int64_t t1) {
    if (t1 <= t0 || tick >= t1) return 1.0;
    if (tick <= t0) return 0.0;
    return double(tick - t0) / double(t1 - t0);
}

constexpr int kModeLetterboxed = 1, kModeConsole = 2;

}

double MissionScript::Presentation::letterbox(std::int64_t tick) const {
    const double from = ui_mode_from == kModeLetterboxed ? 1.0 : 0.0;
    const double to = ui_mode == kModeLetterboxed ? 1.0 : 0.0;
    return from + (to - from) * ramp(tick, mode_start, mode_end);
}

double MissionScript::Presentation::fade(std::int64_t tick) const {
    return fade_from + (fade_to - fade_from) * ramp(tick, fade_start, fade_end);
}

bool MissionScript::Presentation::console_shown(std::int64_t tick) const {
    if (cinematic) return false;
    return ui_mode == kModeConsole && (tick >= mode_end || ui_mode_from == kModeConsole);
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

std::size_t MissionScript::units_paused() const {
    std::size_t n = 0;
    for (const sim::Unit& u : world_.units())
        if (u.alive && u.script_paused) ++n;
    return n;
}

bool MissionScript::skippable() const {
    if (!skippable_.thread) return false;
    const script::Thread* t = const_cast<script::Vm&>(rt_.vm()).thread(skippable_.thread);
    if (!t || t->state == script::ThreadState::Done || t->state == script::ThreadState::Failed) return false;
    return skippable_.depth < t->frames.size() && t->frames[skippable_.depth].fn == skippable_.fn;
}

bool MissionScript::skip_cinematic() {
    if (flag("OMC_CINEMATIC_SKIP_OLD") || !skippable()) return false;
    const Skippable sk = skippable_;
    skippable_ = Skippable{};
    if (!rt_.unwind(sk.thread, sk.depth)) return false;
    ++skips_;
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

    vm.bind("CinematicMode", [this, has_human](NativeCall& c) {
        rt_.log("cinematic", c.b(1) ? "on" : "off");
        if (has_human(c.i(0))) presentation_.cinematic = c.b(1);
        return Value{};
    });
    vm.bind("TriggerSkippableBegin", [this, has_human](NativeCall& c) {
        if (flag("OMC_CINEMATIC_SKIP_OLD") || c.th.frames.empty() || !has_human(c.i(0))) return Value{};
        const std::int64_t trig = c.th.frames.back().trigger;
        std::size_t d = c.th.frames.size() - 1;
        while (trig != 0 && d > 0 && c.th.frames[d - 1].trigger == trig) --d;
        skippable_.thread = c.th.id;
        skippable_.depth = d;
        skippable_.fn = c.th.frames[d].fn;
        skippable_.on_skip = c.i(2);
        skippable_.test_conds = c.b(3);
        rt_.log("skippable", "begin");
        return Value{};
    });
    vm.bind("TriggerSkippableEnd", [this](NativeCall& c) {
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
        if (mode == presentation_.ui_mode) return Value{};
        presentation_.ui_mode_from = presentation_.ui_mode;
        presentation_.ui_mode = mode;
        presentation_.mode_start = now;
        presentation_.mode_end = now + ticks(c.f(2));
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
        p.fade_from = p.fade(now);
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
            u.script_paused = on && u.alive;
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
    auto for_music = [this](NativeCall& c) {
        const script::PlayerGroupObj* g = rt_.vm().as<script::PlayerGroupObj>(c.i(0));
        bool human = false;
        if (g)
            for (int p : g->players)
                if (world_player(p) == 0) human = true;
        const std::int64_t music = script_const("c_soundtrackCategoryMusic", -1);
        return human && (music < 0 || c.i(1) == music);
    };
    vm.bind("SoundtrackPlay", [this, for_music](NativeCall& c) {
        if (!for_music(c)) return Value{};
        music_.soundtrack = c.s(2);
        if (c.argc > 5 && c.b(5)) music_.fallback = c.s(2);
        music_.paused = false;
        ++music_.plays;
        ++music_.seq;
        rt_.log("soundtrack", c.s(2));
        return Value{};
    });
    vm.bind("SoundtrackDefault", [this, for_music](NativeCall& c) {
        if (!for_music(c)) return Value{};
        music_.fallback = c.s(2);
        if (music_.soundtrack.empty()) {
            music_.soundtrack = music_.fallback;
            ++music_.seq;
        }
        rt_.log("soundtrack_default", c.s(2));
        return Value{};
    });
    auto stop = [this, for_music](NativeCall& c) {
        if (!for_music(c)) return Value{};
        music_.soundtrack.clear();
        ++music_.stops;
        ++music_.seq;
        rt_.log("soundtrack", "stop");
        return Value{};
    };
    vm.bind("SoundtrackStop", stop);
    vm.bind("SoundtrackStopCurrent", stop);
    vm.bind("SoundtrackPause", [this, for_music](NativeCall& c) {
        if (!for_music(c)) return Value{};
        if (music_.paused != c.b(2)) {
            music_.paused = c.b(2);
            ++music_.seq;
        }
        return Value{};
    });
    vm.bind("SoundtrackSetContinuous", [this, for_music](NativeCall& c) {
        if (for_music(c)) music_.continuous = c.b(2) ? 1 : 0;
        return Value{};
    });
}

}
