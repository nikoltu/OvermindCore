#include <algorithm>

#include "omc/campaign/mission_script.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

std::int64_t MissionScript::mission_time() const {
    const std::int64_t now = natives_.time_paused_at >= 0 ? natives_.time_paused_at : rt_.vm().now();
    return now - natives_.time_paused;
}

void MissionScript::bind_time_natives() {
    script::Vm& vm = rt_.vm();
    bind_room("GameSetMissionTimePaused", [this](NativeCall& c) {
        const std::int64_t now = rt_.vm().now();
        if (c.b(0) == (natives_.time_paused_at >= 0)) return Value{};
        if (c.b(0)) {
            natives_.time_paused_at = now;
        } else {
            natives_.time_paused += now - natives_.time_paused_at;
            natives_.time_paused_at = -1;
        }
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "GameGetMissionTime",
                  [this](NativeCall&) { return Value::of_fixed(double(mission_time()) / script::Vm::kTicksPerSecond); });
    bind_room("GameSetSeedLocked", [this](NativeCall& c) {
        natives_.seed_locked = c.b(0);
        return Value{};
    });
    bind_room("GameSetSpeedValueMinimum", [this](NativeCall& c) {
        const std::int64_t speed = c.i(0);
        if (speed < 0 || speed > 4) return Value{};
        natives_.speed_minimum = int(speed);
        const int asked = rt_.speed_request() >= 0 ? rt_.speed_request() : rt_.game_speed();
        if (asked < natives_.speed_minimum) rt_.request_game_speed(natives_.speed_minimum);
        return Value{};
    });
    if (vm.bound("GameSetSpeedValue"))
        vm.bind_since(script::kRunVersion, "GameSetSpeedValue", [this](NativeCall& c) {
            const std::int64_t speed = c.i(0);
            if (speed >= 0 && speed <= 4) rt_.request_game_speed(std::max(int(speed), natives_.speed_minimum));
            return Value{};
        });
    bind_room("AITimeIsPaused", [this](NativeCall&) { return Value::of_bool(natives_.ai_time_paused); });
}

void MissionScript::bind_small_natives() {
    if (!native_switch("OMC_MISSION_ANSWERS_OLD"))
        for (const char* name : {"UserDataInstanceCount", "CurrentDateTimeGet", "UserDataInstance", "UserDataGetString"})
            bind_room(name, [](NativeCall&) { return Value{}; });
    bind_room("DateTimeIsAfter", [](NativeCall& c) { return Value::of_bool(c.i(0) > c.i(1)); });
    bind_room("DateTimeIsBefore", [](NativeCall& c) { return Value::of_bool(c.i(0) < c.i(1)); });
    bind_room("UnitClearInfoText", [this](NativeCall& c) {
        natives_.info_text.erase(c.i(0));
        return Value{};
    });
}

}
