#include "omc/campaign/mission_script.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>

namespace omc::campaign {

namespace {

bool unit_event_matches(const script::ScriptRuntime& rt, const script::EventReg& r, std::int64_t handle, int player) {
    constexpr std::int64_t kAnyPlayer = 16;
    if (r.args.size() > 1 && r.args[1].i != 0 && rt.resolve_unitref(r.args[1].i) != handle) return false;
    return r.args.size() <= 2 || r.args[2].i == kAnyPlayer || r.args[2].i == player;
}

bool any_unit_event(const script::ScriptRuntime& rt, const std::string& event, std::int64_t handle, int player) {
    for (const script::EventReg& r : rt.registrations())
        if (!r.done && r.event == event && unit_event_matches(rt, r, handle, player)) return true;
    return false;
}

}

void MissionScript::bind_story_view() {
    const char* old = std::getenv("OMC_STORY_VIEW_OLD");
    if (old && *old && *old != '0') return;
    rt_.vm().bind_since(script::kRunVersion, "CameraUseModel", [this](script::NativeCall& c) {
        if (c.i(0) == 1) {
            camera_.model_unit = c.i(1);
            const char* name_old = std::getenv("OMC_STORY_CAMERA_NAME_OLD");
            camera_.model_camera = name_old && *name_old && *name_old != '0' ? std::string() : c.s(2);
            ++camera_.seq;
        }
        if (room_rules_ && unit(c.i(1)) && !native_switch("OMC_ROOM_CAMERA_OLD")) {
            room_.use_camera(std::int32_t(c.i(0)), c.i(1), c.s(2), rt_.vm().now(), room_ticks(c.argc > 3 ? c.f(3) : 0.0));
            rt_.log("room_camera", std::to_string(c.i(0)) + " " + c.s(2));
        }
        return script::Value{};
    });
    rt_.vm().bind_since(script::kRunVersion, "GameSetLighting", [this](script::NativeCall& c) {
        story_lighting_ = c.s(0);
        rt_.log("lighting", c.s(0));
        return script::Value{};
    });
}

void MissionScript::bind_story_anims() {
    const char* old = std::getenv("OMC_STORY_ANIMS_OLD");
    if (old && *old && *old != '0') return;
    const auto path_of = [](std::string path) {
        for (char& c : path)
            if (c == '\\') c = '/';
        return path;
    };
    const auto load = [this, path_of](const std::string& type, const std::string& path, bool replace) {
        if (type.empty() || path.empty()) return;
        auto& files = type_anims_[type];
        const std::pair<std::string, bool> file{path_of(path), replace};
        if (std::find(files.begin(), files.end(), file) != files.end()) return;
        files.push_back(file);
        ++type_anim_seq_;
    };
    rt_.vm().bind_since(script::kRunVersion, "UnitTypeAnimationLoad", [load](script::NativeCall& c) {
        load(c.s(0), c.s(1), false);
        return script::Value{};
    });
    rt_.vm().bind_since(script::kRunVersion, "UnitTypeAnimationLoadOverriding", [load](script::NativeCall& c) {
        load(c.s(0), c.s(1), true);
        return script::Value{};
    });
    rt_.vm().bind_since(script::kRunVersion, "UnitTypeAnimationUnload", [this, path_of](script::NativeCall& c) {
        const auto it = type_anims_.find(c.s(0));
        if (it == type_anims_.end()) return script::Value{};
        const std::string path = path_of(c.s(1));
        const std::size_t before = it->second.size();
        it->second.erase(std::remove_if(it->second.begin(), it->second.end(), [&](const std::pair<std::string, bool>& f) { return f.first == path; }),
                         it->second.end());
        if (it->second.size() != before) ++type_anim_seq_;
        return script::Value{};
    });
    rt_.vm().bind_since(script::kRunVersion, "UnitLoadModel", [](script::NativeCall&) { return script::Value{}; });
}

void MissionScript::leave_story() {
    const script::EventContext ev = [] {
        script::EventContext e;
        e.player = 1;
        return e;
    }();
    const auto all = [](const script::EventReg&) { return true; };
    for (const char* event : {"SaveGame", "SaveGameDone"}) {
        rt_.fire(event, all, ev);
        step_to(rt_.vm().now() + 1);
    }
}

bool MissionScript::wants_unit_click(std::uint32_t unit, int script_player) const {
    return any_unit_event(rt_, "UnitClick", unit_handle(unit), script_player);
}

bool MissionScript::wants_unit_highlight(std::uint32_t unit, int script_player) const {
    return any_unit_event(rt_, "UnitHighlight", unit_handle(unit), script_player);
}

void MissionScript::raise_unit_click(std::uint32_t unit, int script_player) {
    script::EventContext ev;
    ev.unit = unit_handle(unit);
    ev.player = script_player;
    rt_.fire("UnitClick",
             [&](const script::EventReg& r) { return unit_event_matches(rt_, r, ev.unit, script_player); }, ev);
}

void MissionScript::raise_unit_highlight(std::uint32_t unit, int script_player, bool state) {
    script::EventContext ev;
    ev.unit = unit_handle(unit);
    ev.player = script_player;
    rt_.fire("UnitHighlight",
             [&](const script::EventReg& r) {
                 return unit_event_matches(rt_, r, ev.unit, script_player) && (r.args.size() <= 3 || (r.args[3].i != 0) == state);
             },
             ev);
}

}
