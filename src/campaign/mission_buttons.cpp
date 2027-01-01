#include <cstdlib>
#include <memory>
#include <string>

#include "omc/campaign/mission_script.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr std::int64_t kAnyPlayer = 16;

bool buttons_old() {
    static const bool old = std::getenv("OMC_SCRIPT_BUTTONS_OLD") != nullptr;
    return old;
}

std::string command_key(int player, const std::string& ability, int index) {
    return "H|" + std::to_string(player) + "|" + ability + "|" + std::to_string(index);
}

std::string face_key(int player, const std::string& face) { return "F|" + std::to_string(player) + "|" + face; }

bool pressed_by(const script::EventReg& r, const std::string& face, int player) {
    if (r.args.size() > 1 && r.args[1].i >= 0 && r.args[1].i != kAnyPlayer && r.args[1].i != player) return false;
    return r.args.size() < 3 || r.args[2].str().empty() || r.args[2].str() == face;
}

}

void MissionScript::bind_button_natives() {
    if (buttons_old()) return;
    const auto light = [this](NativeCall& c, const auto& key) {
        const script::PlayerGroupObj* g = rt_.vm().as<script::PlayerGroupObj>(c.i(0));
        if (!g) return;
        for (const int p : g->players) {
            if (c.b(2)) tech_disallowed_.insert(key(p));
            else tech_disallowed_.erase(key(p));
        }
    };
    script::Vm& vm = rt_.vm();
    vm.bind_since(script::kRunVersion, "UISetButtonHighlighted", [this, light](NativeCall& c) {
        if (const script::AbilCmdObj* a = rt_.vm().as<script::AbilCmdObj>(c.i(1)))
            light(c, [a](int p) { return command_key(p, a->ability, a->index); });
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "UISetButtonFaceHighlighted", [light](NativeCall& c) {
        const std::string face = c.s(1);
        light(c, [&face](int p) { return face_key(p, face); });
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "EventButtonPressed", [this](NativeCall& c) {
        const OrderObj* o = rt_.vm().as<OrderObj>(c.th.ev.order);
        return Value::of_string(o ? o->ability : std::string());
    });
}

bool MissionScript::wants_button(const std::string& face, int script_player) const {
    if (buttons_old() || face.empty() || rt_.vm().first_run_version()) return false;
    for (const script::EventReg& r : rt_.registrations())
        if (!r.done && r.event == "ButtonPressed" && pressed_by(r, face, script_player)) return true;
    return false;
}

void MissionScript::raise_button(const std::string& face, int script_player) {
    if (buttons_old() || rt_.vm().first_run_version()) return;
    auto pressed = std::make_unique<OrderObj>();
    pressed->ability = face;
    script::EventContext ev;
    ev.player = script_player;
    ev.order = rt_.vm().add_object(std::move(pressed));
    rt_.fire("ButtonPressed", [&](const script::EventReg& r) { return pressed_by(r, face, script_player); }, ev);
}

bool MissionScript::button_lit(int script_player, const std::string& face, const std::string& ability, int index) const {
    if (tech_disallowed_.empty()) return false;
    return tech_disallowed_.count(command_key(script_player, ability, index)) != 0 || tech_disallowed_.count(face_key(script_player, face)) != 0;
}

}
