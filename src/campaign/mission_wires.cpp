#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "omc/campaign/conversation_player.hpp"
#include "omc/campaign/mission_script.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr std::int64_t kEveryPlayer = 16;
constexpr char kCameraPart = '\x1f';
constexpr const char* kCameraTrigger = "trigger";

bool mouse_matches(const script::EventReg& r, std::int64_t button, bool down, int script_player) {
    if (r.args.size() > 1 && r.args[1].i >= 0 && r.args[1].i != kEveryPlayer && r.args[1].i != script_player) return false;
    if (r.args.size() > 2 && r.args[2].i > 0 && r.args[2].i != button) return false;
    return r.args.size() < 4 || (r.args[3].i != 0) == down;
}

std::string bare(const std::string& key) {
    const std::size_t bar = key.find('|');
    return bar == std::string::npos ? key : key.substr(bar + 1);
}

std::vector<std::string> parts_of(const std::string& key) {
    std::vector<std::string> out(1);
    for (const char ch : key) {
        if (ch == kCameraPart) out.emplace_back();
        else out.back() += ch;
    }
    return out;
}

}

std::int64_t MissionScript::mouse_code(MouseButton button) const {
    static constexpr const char* kNames[] = {"Left", "Middle", "Right", "XButton1", "XButton2"};
    const std::size_t at = std::size_t(button) - 1;
    const Value* v = at < std::size(kNames) ? rt_.vm().global(std::string("c_mouseButton") + kNames[at]) : nullptr;
    return v ? v->i : std::int64_t(button);
}

bool MissionScript::wants_mouse(MouseButton button, bool down, int script_player) const {
    if (rt_.vm().first_run_version() || native_switch("OMC_MOUSE_CLICKED_OLD")) return false;
    const std::int64_t code = mouse_code(button);
    for (const script::EventReg& r : rt_.registrations())
        if (!r.done && r.event == "MouseClicked" && mouse_matches(r, code, down, script_player)) return true;
    return false;
}

bool MissionScript::wants_look(double x, double y) const {
    if (rt_.vm().first_run_version() || native_switch("OMC_CAMERA_PLAYER_LOOK_OLD") || native_switch("OMC_CAMERA_TARGET_GLIDE_OLD")) return false;
    if (rt_.vm().program().native_index.count("CameraGetTarget") == 0) return false;
    const TargetGlide& glide = marks_.scene.target;
    const std::int64_t now = rt_.vm().now();
    if (glide.set && now < glide.start + std::max<std::int64_t>(glide.ticks, script::Vm::kTicksPerSecond / 2)) return false;
    double at_x = 0.0, at_y = 0.0;
    start_location(1, at_x, at_y);
    if (glide.set) at_x = glide.to_x, at_y = glide.to_y;
    return std::abs(x - at_x) > 1.0 || std::abs(y - at_y) > 1.0;
}

void MissionScript::player_look(double x, double y) { marks_.scene.target.look(x, y, rt_.vm().now()); }

void MissionScript::raise_mouse(MouseButton button, bool down, int script_player) {
    if (rt_.vm().first_run_version() || native_switch("OMC_MOUSE_CLICKED_OLD")) return;
    const std::int64_t code = mouse_code(button);
    script::EventContext ev;
    ev.player = script_player;
    ev.property = int(code);
    rt_.fire("MouseClicked", [&](const script::EventReg& r) { return mouse_matches(r, code, down, script_player); }, ev);
}

void MissionScript::seat_speaker(const std::string& speaker, std::int64_t portrait) {
    for (const auto& [id, p] : portraits_->portraits())
        if (p.following && p.follow.speaker == speaker && id != portrait) portraits_->unfollow(id, rt_.vm().now());
    if (portrait <= 0) return;
    PortraitFollow how;
    how.speaker = speaker;
    how.any_speaker = false;
    how.take_model = false;
    portraits_->follow(std::int32_t(portrait), how);
}

bool MissionScript::speaker_seated(const std::string& speaker) const {
    for (const auto& [id, p] : portraits_->portraits())
        if (p.following && p.follow.speaker == speaker) return true;
    return false;
}

std::vector<std::pair<std::string, std::int64_t>> MissionScript::line_cameras_of(const NativeCall& c) const {
    const script::Program& prog = rt_.vm().program();
    const std::vector<int>& params = prog.natives[std::size_t(c.native)].params;
    std::string key;
    std::int64_t info = 0, trigger = 0;
    for (int k = 0; k < c.argc && std::size_t(k) < params.size(); ++k) {
        const script::TypeInfo& t = prog.type(params[std::size_t(k)]);
        if (t.kind == script::TypeKind::String && !c.s(k).empty()) key += (key.empty() ? std::string() : std::string(1, kCameraPart)) + bare(c.s(k));
        if (t.kind == script::TypeKind::Handle && t.name == "camerainfo") info = c.i(k);
        if (t.kind == script::TypeKind::Handle && t.name == "trigger") trigger = c.i(k);
    }
    if (key.empty()) return {};
    return {{key, info}, {key + kCameraPart + kCameraTrigger, trigger}};
}

void MissionScript::show_line_camera(const ConversationCue& c, const std::map<std::string, std::int64_t>& cameras) {
    for (const auto& [key, handle] : cameras) {
        if (!handle) continue;
        std::vector<std::string> names = parts_of(key);
        const bool calls = names.size() > 1 && names.back() == kCameraTrigger;
        if (calls) names.pop_back();
        bool all = true;
        for (const std::string& name : names) all = all && ((!c.camera.empty() && name == bare(c.camera)) || (!c.speaker.empty() && name == bare(c.speaker)));
        if (!all) continue;
        if (!calls) {
            apply_camera_info(1, handle, 0.0, 0.0, true);
        } else if (const script::TriggerObj* t = rt_.trigger(handle); t && t->function >= 0) {
            rt_.vm().spawn(t->function, {Value::of_bool(true), Value::of_bool(true)}, script::EventContext{}, handle);
        }
    }
}

}
