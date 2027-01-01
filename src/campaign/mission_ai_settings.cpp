#include "omc/campaign/mission_script.hpp"
#include "omc/sim/script_access.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr int kAiFlags = 36;
constexpr int kAiFlagWorkerTargets = 12;
constexpr int kHardLevel = 3;

bool flags_old() {
    static const bool old = native_switch("OMC_AI_FLAGS_OLD");
    return old;
}

}

bool MissionScript::ai_flag(int script_player, int flag) const {
    if (!campaign_ai(script_player)) return false;
    const auto it = ai_settings_.find(script_player);
    if (!flags_old() && it != ai_settings_.end() && (it->second.known >> flag & 1u)) return (it->second.on >> flag & 1u) != 0;
    return difficulty_ >= kHardLevel;
}

void MissionScript::apply_ai_targets() {
    static const bool old = native_switch("OMC_AI_WORKER_TARGET_OLD");
    std::uint32_t players = 0;
    for (const int p : campaign_ai_)
        if (const int w = world_player(p); !old && w >= 0 && w < 32 && !ai_flag(p, kAiFlagWorkerTargets)) players |= 1u << w;
    sim::ScriptAccess::set_workers_last(world_, players);
}

void MissionScript::bind_ai_settings() {
    rt_.vm().bind_since(script::kRunVersion, "AISetDifficulty", [this](NativeCall& c) {
        if (c.i(1) < 0 || c.i(1) >= kAiFlags) return Value{};
        AiSettings& s = ai_settings_[int(c.i(0))];
        const std::uint64_t bit = std::uint64_t(1) << c.i(1);
        s.known |= bit;
        s.on = c.b(2) ? s.on | bit : s.on & ~bit;
        apply_ai_targets();
        return Value{};
    });
    if (!native_switch("OMC_AI_ANSWERS_OLD")) bind_ai_answers();
    bind_harvest();
    if (!GuardPosts::old()) GuardPosts::bind(*this);
}

void MissionScript::bind_ai_answers() {
    script::Vm& vm = rt_.vm();
    for (const char* name :
         {"AIDisableAllScouting", "AISetNumScouts", "AIAddHealer", "AITransportIgnore", "AITransportSetPanic", "AITransportSetReturn",
          "AIReqCountAsBuiltObject", "AIReqAddSpecialMaker", "AITechCountFixupSingle", "AITechCountFixupEither", "AITechCountFixupInOrder",
          "AIToggleBulliesInRegion", "AINearestTownBullyRebuild", "AIClearAllBullies", "AIInitCampaignTowns",
          "AIHarvestRate", "AISetMaxBestAttackersLimit", "AISetSpawnerTargettingDelay", "AIGetGatherLocation"})
        vm.bind_since(script::kRunVersion, name, [](NativeCall&) { return Value{}; });
    vm.bind_since(script::kRunVersion, "AISetAPM", [this](NativeCall& c) {
        ai_settings_[int(c.i(0))].actions_per_minute = int(c.i(1));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "AISetUnitForceMover", [this](NativeCall& c) {
        const std::int64_t h = c.i(0);
        const sim::Unit* u = unit(h);
        if (!u) return Value{};
        for (auto& [player, settings] : ai_settings_) settings.movers.erase(h);
        if (c.b(1)) ai_settings_[script_player(u->player)].movers.insert(h);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "AIIsCampaign", [this](NativeCall& c) { return Value::of_bool(campaign_ai(int(c.i(0)))); });
    vm.bind_since(script::kRunVersion, "AIGivingUp", [](NativeCall&) { return Value::of_bool(false); });
    vm.bind_since(script::kRunVersion, "DifficultyAPM", [](NativeCall&) { return Value::of_int(0); });
    std::uint32_t bit = 1;
    for (const char* name : {"CatWorkersNormalPrio", "CatSortBuildingsPrio", "CatSpecialHighPrio", "CatSplashHighPrio", "CatTimedLowPrio",
                             "TieBreakHealers", "TieBreakLowHP", "TieBreakBonusDamage", "TieBreakInjured", "TieBreakDetector", "TieBreakRange"}) {
        vm.bind_since(script::kRunVersion, std::string("AICombatDiffFlag") + name, [this, bit](NativeCall& c) {
            const auto it = ai_settings_.find(int(c.i(0)));
            if (c.i(1) != 0 && c.i(1) != 1) return Value::of_bool(it != ai_settings_.end() && (it->second.combat & bit));
            std::uint32_t& flags = ai_settings_[int(c.i(0))].combat;
            flags = c.i(1) == 1 ? flags | bit : flags & ~bit;
            return Value::of_bool(c.i(1) == 1);
        });
        bit <<= 1;
    }
}

}
