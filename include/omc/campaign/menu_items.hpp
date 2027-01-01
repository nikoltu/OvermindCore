#pragma once

#include <cstdint>
#include <map>
#include <string>

namespace omc::script {
class StateWriter;
class StateReader;
}

namespace omc::campaign {

enum class CommandKind : std::int32_t { Buttons = 0, Hotkeys = 1, SmartClick = 2, Modifiers = 3, InfoPanel = 4, Minimap = 5, Pings = 6, SmartAttack = 7, Inventory = 8, Count };

struct MenuItems {
    static constexpr std::int32_t kAny = -1, kAbort = 0, kRestart = 16, kLevels = 18, kLast = 23;

    std::map<std::int32_t, bool> asked;
    std::uint32_t commands_off = 0;
    std::int32_t flyer_show = -1;
    bool own_colours = false;
    std::string refusal;

    void show(std::int32_t item, bool on);
    bool shown(std::int32_t item, bool unasked) const {
        const auto it = asked.find(item);
        return it == asked.end() ? unasked : it->second;
    }
    void allow(std::int64_t kind, bool on);
    bool off(CommandKind kind) const { return (commands_off >> std::int32_t(kind)) & 1u; }
    static bool served(std::int64_t kind);
    bool empty() const { return asked.empty() && !commands_off && flyer_show < 0 && !own_colours && refusal.empty(); }
    void save(script::StateWriter& w) const;
    void restore(script::StateReader& r);
};

}
