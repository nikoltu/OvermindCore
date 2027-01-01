#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "omc/session/game_clock.hpp"
#include "omc/app/match.hpp"
#include "omc/sim/ruleset.hpp"
#include "omc/sim/world.hpp"

namespace omc::casc {
class Storage;
}
namespace omc::data {
class Catalog;
}

namespace omc::app {

class CastPolicy;
class MeleeModels;
class MeleeResearchDriver;

struct MeleeGameConfig {
    int human_player = -1;
    std::uint64_t seed = 1;
    int ai_period_ticks = 8;
    int ai_difficulty = 0;
    std::vector<int> slot_difficulty;
    bool no_victory = false;
    bool mission = false;
    std::uint32_t sim_revision = sim::kSimulationRevision;
    float pan_speed = 68.5f;
    float edge_margin = 6.0f;
    float orbit_speed = 1.6f;
    float orbit_mouse = 0.005f;
    float pan_mouse = 0.05f;
    float zoom_step = 2.5f;
    std::vector<int> human_slots;
};

struct MatchContext {
    explicit MatchContext(MeleeGameConfig config);
    MatchContext(const MatchContext&) = delete;
    MatchContext& operator=(const MatchContext&) = delete;

    MeleeGameConfig cfg;
    Match match;
    sim::World& world = match.world();
    const data::Catalog*& cat = match.catalog();
    std::unique_ptr<MeleeResearchDriver>& research = match.research();
    std::unique_ptr<CastPolicy>& casts = match.cast_policy();
    bool& upgrade_fold_new = match.upgrade_fold_new();
    bool& ai_paused = match.ai_paused();
    int& ai_injects = match.ai_injects();
    MeleeModels* models = nullptr;
    casc::Storage* store = nullptr;
    std::vector<std::uint32_t> selection;
    GameClock clock;
    double clock_ms = 0.0;
    PlayerCatalogs& player_catalogs = match.player_catalogs();
};

struct PlayerView : PlayerCatalogScope {
    PlayerView(const MatchContext& ctx, std::int32_t player) : PlayerCatalogScope(ctx.player_catalogs, ctx.cat, ctx.world, player) {}
};

}
