#include <cstdlib>

#include "omc/campaign/mission_script.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

void MissionScript::bind_hub_natives() {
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
    bind("GameIsTestMap", [](NativeCall&) { return Value::of_bool(false); });
    bind("GameIsDebugOptionSet", [](NativeCall&) { return Value::of_bool(false); });
}

}
