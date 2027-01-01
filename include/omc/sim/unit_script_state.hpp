#pragma once

#include <cstdint>

namespace omc::sim {

enum ScriptValue : std::uint8_t {
    kScriptLifeMax,
    kScriptShieldsMax,
    kScriptEnergyMax,
    kScriptLifeRegen,
    kScriptShieldRegen,
    kScriptEnergyRegen,
    kScriptSpeed,
};

enum ScriptState : std::uint16_t {
    kScriptInvulnerable = 1u << 0,
    kScriptUnselectable = 1u << 1,
    kScriptUntargetable = 1u << 2,
    kScriptNoStatusBar = 1u << 3,
    kScriptNoTooltip = 1u << 4,
    kScriptNoSupply = 1u << 5,
    kScriptMoveSuppressed = 1u << 6,
    kScriptTurnSuppressed = 1u << 7,
    kScriptHighlighted = 1u << 8,
    kScriptNoFidget = 1u << 9,
    kScriptPausedWithAll = 1u << 10,
    kScriptFreeWhenShown = 1u << 11,
    kScriptShieldLifted = 1u << 12,
    kScriptSelectLifted = 1u << 13,
    kScriptTargetLifted = 1u << 14,
};

}
