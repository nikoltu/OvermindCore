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

inline bool actor_filter_carried(const std::string& head, const std::string& key, bool negated) {
    if (key == "ValidateUnit") return head == "Abil" || (!negated && (head == "ActorCreation" || head == "WeaponStart"));
    if (key == "ValidatePlayer") return !negated && head == "ActorCreation";
    if (key == "ValidateEffect") return head == "Effect";
    if (key == "At") return head == "Effect" || head == "Behavior" || head == "Abil";
    if (key == "Level") return head == "BehaviorLevel";
    if (key == "AbilTrainProduced") return head == "AbilTrain";
    if (key == "TimerName") return head == "TimerExpired";
    if (key == "AnimName") return head == "AnimDone" || head == "AnimBracketState";
    if (key == "AnimBracketExitReason") return head == "AnimBracketState";
    if (key == "WeaponTargetElevation" || key == "WeaponTargetDistance") return head == "WeaponStart";
    if (key == "MorphEdge") return head == "AbilMorph" || head == "UnitBirth";
    if (key == "AbilKey" || key == "MorphFrom" || key == "MorphTo" || key == "FitMs") return head == "AbilMorph";
    if (key == "ExactSub" || key == "ModelEventName") return false;
    return actor_filter_answered(key);
}

}
