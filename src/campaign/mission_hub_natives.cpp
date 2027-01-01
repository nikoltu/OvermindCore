#include <cstdlib>
#include <set>
#include <string>

#include "omc/campaign/mission_script.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

static std::string lower_case(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

static std::int32_t choice_by_name(const script::Vm& vm, const std::string& family, std::int64_t value,
                                   const std::vector<std::pair<std::string, std::int32_t>>& endings) {
    for (const script::GlobalInfo& g : vm.program().globals) {
        if (!g.is_const) continue;
        const std::string name = lower_case(g.name);
        const script::Value* v = name.find(family) == std::string::npos ? nullptr : vm.global(g.name);
        if (!v || v->i != value) continue;
        for (const auto& [end, choice] : endings)
            if (name.size() > end.size() && name.compare(name.size() - end.size(), end.size(), end) == 0) return choice;
    }
    return -1;
}

void MissionScript::bind_view_overrides() {
    script::Vm& vm = rt_.vm();
    if (!native_switch("OMC_FLYER_HELPER_OLD")) {
        vm.bind_since(script::kRunVersion, "UIFlyerHelperOverride", [this](NativeCall& c) {
            if (!(players_of(c.i(0)) & player_bit(1))) return Value{};
            const std::int32_t show = choice_by_name(rt_.vm(), "flyerhelper", c.i(1), {{"none", 0}, {"selected", 1}, {"always", 2}, {"all", 2}});
            if (show < 0) rt_.log("flyer_helper", "display " + std::to_string(c.i(1)) + " has no known name");
            else marks_.scene.items.flyer_show = show;
            return Value{};
        });
        vm.bind_since(script::kRunVersion, "UIFlyerHelperClearOverride", [this](NativeCall& c) {
            if (players_of(c.i(0)) & player_bit(1)) marks_.scene.items.flyer_show = -1;
            return Value{};
        });
    }
    if (native_switch("OMC_COLOUR_STYLE_OLD")) return;
    for (const script::NativeInfo& n : vm.program().natives) {
        if (n.name.rfind("UIUnitColorStyle", 0) != 0) continue;
        const bool clears = n.name.find("Clear") != std::string::npos;
        if (!clears && n.name.find("Override") == std::string::npos) continue;
        vm.bind_since(script::kRunVersion, n.name, [this, clears](NativeCall& c) {
            if (!(players_of(c.i(0)) & player_bit(1))) return Value{};
            const bool normal = !clears && choice_by_name(rt_.vm(), "colorstyle", c.i(1), {{"normal", 0}}) == 0;
            if (clears || normal) marks_.scene.items.own_colours = normal;
            else rt_.log("colour_style", "style " + std::to_string(c.i(1)) + " is not served");
            return Value{};
        });
    }
}

void MissionScript::bind_hub_natives() {
    bind_view_overrides();
    const char* old = std::getenv("OMC_STORY_NATIVES_OLD");
    if (old && *old && *old != '0') return;
    script::Vm& vm = rt_.vm();
    auto bind = [&](const char* name, script::NativeFn fn) {
        if (!vm.bound(name)) vm.bind_since(script::kRunVersion, name, std::move(fn));
    };
    for (const char* quiet : {"UnitSetCursor", "UISetGameMenuItemVisible", "GameSetBackground", "GameSetTransitionMap", "UISetHotkeyAllowed",
                              "UISetCommandAllowed", "TextTagShow", "StorySetChange", "StoryMode", "CampaignMode", "FogSetEnabled",
                              "CameraSetVerticalFieldOfView", "CameraUseHeightSmoothing", "UIClearMessages"})
        bind(quiet, [](NativeCall&) { return Value{}; });
    if (!native_switch("OMC_MENU_ITEMS_OLD"))
        vm.bind_since(script::kRunVersion, "UISetGameMenuItemVisible", [this](NativeCall& c) {
            if (players_of(c.i(0)) & player_bit(1)) marks_.scene.items.show(std::int32_t(c.i(1)), c.b(2));
            return Value{};
        });
    if (!native_switch("OMC_COMMAND_KINDS_OLD"))
        vm.bind_since(script::kRunVersion, "UISetCommandAllowed", [this, told = std::set<std::int64_t>()](NativeCall& c) mutable {
            if (!(players_of(c.i(0)) & player_bit(1))) return Value{};
            marks_.scene.items.allow(c.i(1), c.b(2));
            if (!MenuItems::served(c.i(1)) && told.insert(c.i(1)).second) rt_.log("command_kind", std::to_string(c.i(1)) + " is kept and not served");
            return Value{};
        });
    if (!native_switch("OMC_FORBIDDEN_WORDS_OLD"))
        vm.bind_since(script::kRunVersion, "UISetCommandDisallowedMessage", [this](NativeCall& c) {
            if (players_of(c.i(0)) & player_bit(1)) marks_.scene.items.refusal = c.s(1);
            return Value{};
        });
    bind("GameIsTestMap", [](NativeCall&) { return Value::of_bool(false); });
    bind("GameIsDebugOptionSet", [](NativeCall&) { return Value::of_bool(false); });
}

}
