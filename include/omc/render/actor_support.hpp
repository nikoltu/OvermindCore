#pragma once

#include <string>

namespace omc::render {

inline bool actor_head_raised(const std::string& head) {
    static const char* const kHeads[] = {
        "ActorCreation", "UnitBirth", "UnitConstruction", "UnitDeath", "ActorDestruction",
        "UnitMovementUpdate", "Behavior", "BehaviorLevel", "WeaponStart", "Abil", "AbilMorph",
        "Upgrade", "AbilTrain", "Signal", "TimerExpired", "AnimDone", "AnimBracketState",
        "StatusOn", "StatusOff", "Send", "Effect", "UnitFidget", "AbilTransport", "AbilCooldown", "WeaponStop", "TurretTarget", "AbilCharge", "UnitDeathCustomize"};
    for (const char* h : kHeads)
        if (head == h) return true;
    return false;
}

inline bool actor_filter_answered(const std::string& key) {
    static const char* const kKeys[] = {
        "HasStatus", "IsStatus", "ModelVariation", "At", "ExactSub", "MorphEdge", "FitMs",
        "AbilKey", "MorphFrom", "MorphTo", "Level", "ValidatePlayer", "AnimName", "TimerName",
        "ModelEventName", "AnimBracketExitReason", "WeaponTargetElevation", "WeaponTargetDistance",
        "AnimPlaying", "UnitWalking", "ValidateUnit", "ValidateEffect"};
    for (const char* k : kKeys)
        if (key == k) return true;
    return false;
}

}
