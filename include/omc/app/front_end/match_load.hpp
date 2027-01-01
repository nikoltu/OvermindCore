#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/app/cliff_place.hpp"
#include "omc/app/effect_models_ahead.hpp"
#include "omc/app/front_end/load_worker.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/melee_models.hpp"
#include "omc/app/platform.hpp"
#include "omc/data/environment.hpp"
#include "omc/formats/m3.hpp"
#include "omc/formats/map_archive.hpp"

namespace omc::app {

struct LoadStep {
    enum class Kind { MapBytes, MapTerrain, MapCliffs, MapMesh, MapPaint, MapWater, Start, Neutrals, Models, Model, Layout,
                      Console, Font, Icon };
    Kind kind = Kind::MapBytes;
    std::string arg;
    std::string label;
};

enum class StartStage { Setup, Units, Game, World, Mission, Doodads, Upgrades, Rules, Finish, Count };

struct MatchStart;

struct LoadPlan {
    std::shared_ptr<MatchStart> start;
    std::vector<LoadStep> steps;
    std::size_t done = 0;
    bool planned = false;
    std::string label;
    enum class Result { Done, Waiting, NoMap, NoMatch };
    Result result = Result::Done;
    int warmed = 0;
    int missing = 0;
    float frac() const {
        return steps.empty() ? 0.0f : float(done) / float(steps.size());
    }
    void reset() { *this = LoadPlan{}; }
};

struct MatchLoad {
    void restart() {
        loading_frames = 0;
        load_plan.reset();
        quit_asked = false;
    }
    void invalidate_map_if_changed(const std::string& path);
    void plan_steps(bool synthetic, const std::vector<MeleeSlot>& slots);

    void read_archive(casc::Storage& store, const std::string& mission, const platform::MapEntry* map);
    std::unordered_map<std::string, std::vector<std::uint8_t>> archive_assets() const;
    std::vector<std::uint8_t> document_header(casc::Storage& store, const std::string& mission) const;
    void load_dependencies(casc::Storage& store, data::Catalog& cat, const std::string& mission);
    void decode_map(casc::Storage& store, data::Catalog& cat, MeleeModels& models, const std::string& mission);
    void read_environment(const data::Catalog& cat);
    void build_cliffs(casc::Storage& store);
    void build_ground(casc::Storage& store, MeleeModels& models);
    void build_water_and_roads(casc::Storage& store, MeleeModels& models);
    void trim_roads();
    void trace_ground() const;
    void finish_map();
    void settle_doodads(const data::Catalog& cat, const std::vector<float>& th, float z_off);
    void add_shoreline(casc::Storage& store);
    void scatter_fluff(const data::Catalog& cat, const std::vector<float>& th, float z_off);
    void trace_heights(const char* box, float voff) const;
    void drop_map();
    void release() {
        real_map.reset();
        ground_cuts.forget();
        real_ground = formats::Model{};
        real_doodads.clear();
        real_fluff.clear();
        real_cliffs = CliffField{};
        map_built = false;
        pending_map_bytes.clear();
        load_plan.reset();
        effects_ahead.clear();
    }

    std::uint64_t match_seed = 0;
    float loading_ms = 0.0f;
    float step_ms = 0.0f, bar = 0.0f;
    std::chrono::steady_clock::time_point step_since;
    bool quit_asked = false;
    data::EnvLight shown_env;
    std::unordered_map<std::string, std::vector<std::uint8_t>> archive_files;
    std::future<std::unique_ptr<data::UpgradeCatalog>> upgrades_ahead;
    int loading_frames = 0;
    LoadPlan load_plan;
    bool map_built = false;
    std::string built_map_path;
    std::vector<std::uint8_t> pending_map_bytes;
    std::string match_map_path;
    std::string match_error;
    bool match_any_pair = false;
    std::unique_ptr<formats::LoadedMap> real_map;
    std::vector<std::uint8_t> api_map_bytes;
    data::EnvLight current_env;
    formats::Model real_ground;
    std::uint32_t ground_piece_region = 0xffffffffu;
    formats::Model real_water;
    formats::Model real_roads;
    GroundCuts ground_cuts;
    std::array<float, 4> real_water_rgba = {1.0f, 1.0f, 1.0f, 1.0f};
    std::vector<formats::PlacedDoodad> real_doodads;
    std::vector<formats::PlacedDoodad> real_fluff;
    CliffField real_cliffs;
    EffectModelsAhead effects_ahead;
    LoadWorker worker;
};

}
