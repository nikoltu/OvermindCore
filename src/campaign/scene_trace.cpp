#include "omc/campaign/scene_trace.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <set>

#include "omc/campaign/mission_script.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

namespace {

constexpr std::int64_t kRestTicks = 64;
constexpr double kPlaceSlack = 1.0, kTurnSlack = 0.3;
constexpr std::size_t kExamples = 3;

const char* const kNothing[] = {"GameSetTransitionMap", "UISetHotkeyAllowed", "StorySetChange", "StoryMode",
                                "CampaignMode", "PerfTestStart", "PerfTestStop", "PerfTestGetFPS", "TriggerDebugSetTypeFile", "UnitUnloadModel",
                                "TransmissionSourceSetPauseAllowed", "TransmissionSourceSetStreamingAllowed",
                                "ConsoleCommand", "MovieStartRecording", "MovieStopRecording", "TriggerDebugOutput", "HelpPanelEnableTechTreeButton"};
const char* const kNothingFamilies[] = {"Preload", "GameCheat", "TechTreeUnitHelp"};

std::string word(const char* name) {
    const char* e = std::getenv(name);
    return e ? e : "";
}

std::string one_line(std::string s) {
    for (char& c : s)
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    return s;
}

bool close(const std::string& a, const std::string& b, double slack) {
    double ax = 0.0, ay = 0.0, bx = 0.0, by = 0.0;
    const int n = std::sscanf(a.c_str(), "%lf %lf", &ax, &ay);
    if (n < 1 || std::sscanf(b.c_str(), "%lf %lf", &bx, &by) != n) return false;
    return std::fabs(ax - bx) <= slack && std::fabs(ay - by) <= slack;
}

bool same(const std::string& name, const std::string& a, const std::string& b) {
    if (a == b) return true;
    if (name.rfind("place ", 0) == 0) return close(a, b, kPlaceSlack);
    if (name.rfind("turn ", 0) == 0) {
        const double turn = std::remainder(std::atof(a.c_str()) - std::atof(b.c_str()), 6.283185307179586);
        return !a.empty() && !b.empty() && std::fabs(turn) <= kTurnSlack;
    }
    return false;
}

std::string group(const std::string& name) {
    static const std::pair<const char*, const char*> kGroups[] = {
        {"unit ", "units"}, {"place ", "places"}, {"turn ", "turns"}, {"owner ", "owners"}, {"variable ", "variables"}, {"drawn ", "poses"},
        {"camera", "camera"}, {"room camera", "camera"}, {"room look", "camera"}, {"shakes", "camera"}, {"light", "light"}, {"fog", "light"},
        {"music", "sound"}, {"volume ", "sound"}, {"lines", "sound"}, {"film ", "films"}, {"texture ", "films"}, {"portrait ", "portraits"}};
    for (const auto& [start, shown] : kGroups)
        if (name.rfind(start, 0) == 0) return shown;
    return "screen";
}

}

std::string scene_difference(const SceneState& whole, const SceneState& cut) {
    struct Found {
        std::size_t count = 0;
        std::string examples;
    };
    std::map<std::string, Found> found;
    std::set<std::string> names;
    for (const auto& entry : whole) names.insert(entry.first);
    for (const auto& entry : cut) names.insert(entry.first);
    for (const std::string& name : names) {
        const auto a = whole.find(name), b = cut.find(name);
        const std::string was = a == whole.end() ? std::string() : a->second, is = b == cut.end() ? std::string() : b->second;
        if (same(name, was, is)) continue;
        Found& f = found[group(name)];
        if (f.count++ < kExamples) f.examples += (f.examples.empty() ? "" : "; ") + name + ": " + (was.empty() ? "none" : was) + " -> " + (is.empty() ? "none" : is);
    }
    std::string out;
    for (const auto& [name, f] : found) out += (out.empty() ? "" : ", ") + name + " " + std::to_string(f.count) + " (" + f.examples + ")";
    return out;
}

bool SceneRecord::load(const std::string& path) {
    std::ifstream in(path);
    if (!in) return false;
    SceneRun* run = nullptr;
    for (std::string line; std::getline(in, line);) {
        const std::size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
        if (b == std::string::npos) continue;
        const std::string name = line.substr(a + 1, b - a - 1), value = line.substr(b + 1);
        if (line[0] == 'S') {
            run = &runs_[name];
            *run = {};
            run->ticks = std::atoll(value.c_str());
        } else if (run) {
            run->after[name] = value;
        }
    }
    return true;
}

bool SceneRecord::append(const std::string& path, const std::string& name, const SceneRun& run) {
    std::ofstream out(path, runs_.empty() ? std::ios::trunc : std::ios::app);
    out << "S\t" << one_line(name) << '\t' << run.ticks << '\n';
    SceneRun& kept = runs_[name];
    kept.ticks = run.ticks;
    kept.after.clear();
    for (const auto& [key, value] : run.after) {
        out << "V\t" << one_line(key) << '\t' << one_line(value) << '\n';
        kept.after[one_line(key)] = one_line(value);
    }
    return bool(out.flush());
}

const SceneRun* SceneRecord::find(const std::string& name) const {
    const auto it = runs_.find(name);
    return it == runs_.end() ? nullptr : &it->second;
}

SceneTraceSettings SceneTraceSettings::from_environment() {
    SceneTraceSettings s;
    const std::string list = word("OMC_SCENE_STATE"), skip = word("OMC_SCENE_SKIP");
    s.list = !list.empty() && list != "0";
    s.record = word("OMC_SCENE_RECORD");
    if (!skip.empty()) s.skip_percent = std::clamp(std::atoi(skip.c_str()), 0, 100);
    return s;
}

SceneStateTrace::SceneStateTrace(SceneTraceSettings settings, Say say) : settings_(std::move(settings)), say_(std::move(say)) {
    if (!say_) say_ = [](const std::string& line) { std::fprintf(stderr, "%s\n", line.c_str()); };
    if (settings_.skip_percent >= 0 && !settings_.record.empty()) record_.load(settings_.record);
}

void SceneStateTrace::step(const MissionScript& script, const sim::World& world, int player, const Drawn& drawn, const Skip& skip) {
    if (!settings_.list && settings_.record.empty() && settings_.skip_percent < 0) return;
    const std::int64_t now = script.runtime().vm().now();
    if (known_ == kEveryUnit) known_ = world.units().size();
    const auto state = [&] {
        SceneState s = scene_state(script, world, player, known_);
        if (drawn) drawn(s, scene_unit_names(world, known_));
        return s;
    };
    const bool scene = script.presentation().cinematic || script.skippable();
    if (scene && !scene_) {
        if (due_ < 0) {
            ++scenes_;
            began_ = now;
            name_.clear();
            skippable_from_ = -1;
            skippable_ticks_ = 0;
        }
        due_ = -1;
    }
    if (script.skippable()) {
        if (skippable_from_ < 0) {
            skippable_from_ = now;
            name_ = script.skippable_name();
            key_ = name_ + "#" + std::to_string(++seen_[name_]);
        }
        skippable_ticks_ = now - skippable_from_;
        skip_when_due(script, now, skip);
    }
    if (!scene && scene_) {
        ended_ = now;
        due_ = now + kRestTicks;
    }
    if (!scene && due_ < 0 && settings_.list) before_ = state();
    scene_ = scene;
    if (scene || due_ < 0 || now < due_) return;
    due_ = -1;
    if (name_.empty()) {
        name_ = "scene";
        key_ = name_ + "#" + std::to_string(++seen_[name_]);
    }
    const SceneRun run{skippable_ticks_, state()};
    if (settings_.list) list(run.after);
    if (settings_.record.empty()) return;
    if (settings_.skip_percent >= 0) compare(run);
    else if (record_.append(settings_.record, key_, run)) say_("[scene record] " + key_ + ": " + std::to_string(ended_ - began_) + " ticks");
    else say_("[scene record] " + key_ + ": the file cannot be written");
}

void SceneStateTrace::skip_when_due(const MissionScript& script, std::int64_t now, const Skip& skip) {
    if (settings_.skip_percent < 0 || !skip || script.cinematics_skipped() != skipped_) {
        skipped_ = script.cinematics_skipped();
        return;
    }
    std::int64_t at = skippable_from_;
    if (settings_.skip_percent > 0) {
        const SceneRun* whole = record_.find(key_);
        if (!whole) {
            if (!no_length_said_) say_("[scene diff] " + key_ + ": no full run is recorded, not skipped");
            no_length_said_ = true;
            return;
        }
        at += std::min(whole->ticks * settings_.skip_percent / 100, std::max<std::int64_t>(0, whole->ticks - 1));
    }
    if (now < at) return;
    skip();
    skipped_ = script.cinematics_skipped();
}

void SceneStateTrace::compare(const SceneRun& run) {
    const SceneRun* whole = record_.find(key_);
    if (!whole) {
        say_("[scene diff] " + key_ + ": no full run is recorded");
        return;
    }
    SceneState cut;
    for (const auto& [name, value] : run.after) cut[one_line(name)] = one_line(value);
    const std::string found = scene_difference(whole->after, cut);
    say_("[scene diff] " + key_ + " skipped at " + std::to_string(settings_.skip_percent) + " %: " + (found.empty() ? std::string("same") : "differs in " + found));
}

void SceneStateTrace::list(const SceneState& after) {
    const std::string head = "[scene state] " + std::to_string(scenes_) + " ";
    for (const auto& [name, v] : after) {
        const auto was = before_.find(name);
        if (was != before_.end() && was->second == v) say_(head + name + " = " + v);
        else say_(head + name + " = " + v + "  (before the scene: " + (was == before_.end() ? std::string("none") : was->second) + ")");
    }
    for (const auto& [name, v] : before_)
        if (!after.count(name)) say_(head + name + " = none  (before the scene: " + v + ")");
    before_ = after;
}

const char* scene_call_state(const std::string& native, bool bound) {
    if (!bound) return "not served";
    const bool family = std::any_of(std::begin(kNothingFamilies), std::end(kNothingFamilies), [&](const char* start) { return native.rfind(start, 0) == 0; });
    return family || std::find(std::begin(kNothing), std::end(kNothing), native) != std::end(kNothing) ? "does nothing" : "served";
}

void trace_scene_calls(MissionScript& script, std::function<void(const std::string&)> say) {
    if (!say) {
        const std::string on = word("OMC_SCENE_CALLS");
        if (on.empty() || on == "0") return;
        say = [](const std::string& line) { std::fprintf(stderr, "%s\n", line.c_str()); };
    }
    script.runtime().vm().set_call_hook([&script, say = std::move(say)](const script::NativeInfo& native, script::NativeCall& c, bool bound) {
        if (!script.presentation().cinematic && !script.skippable() && native.name != "CinematicMode" && native.name != "TriggerSkippableBegin") return;
        const script::Program& program = script.runtime().vm().program();
        std::string values;
        for (int k = 0; k < c.argc && k < int(native.params.size()); ++k) {
            const script::TypeKind kind = program.types[std::size_t(native.params[std::size_t(k)])].kind;
            char number[40];
            std::snprintf(number, sizeof number, "%.3f", kind == script::TypeKind::Fixed ? c.f(k) : 0.0);
            const bool words = kind == script::TypeKind::String || kind == script::TypeKind::Text;
            values += (k ? ", " : "") + (words ? "\"" + one_line(c.s(k)) + "\"" : kind == script::TypeKind::Fixed ? std::string(number) : std::to_string(c.i(k)));
        }
        const std::string name = script.skippable_name();
        say("[scene call] " + (name.empty() ? std::string("scene") : name) + " " + std::to_string(script.runtime().vm().now()) + " " + native.name + "(" + values + ") " +
            scene_call_state(native.name, bound));
    });
}

}
