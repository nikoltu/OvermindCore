
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <unordered_map>

#include "omc/app/adjust_terrain_place.hpp"
#include "omc/app/map_doodads.hpp"
#include "omc/app/race_melee_setup.hpp"
#include "omc/app/road_place.hpp"
#include "omc/app/splat_place.hpp"
#include "omc/app/terrain_doodad_place.hpp"
#include "omc/app/water_heights.hpp"
#include "omc/app/water_material.hpp"
#include "omc/data/actor_model.hpp"
#include "omc/platform/file.hpp"

#include "front_end_internal.hpp"

namespace omc::app {

void MatchLoad::invalidate_map_if_changed(const std::string& path) {
    if (!api_map_bytes.empty() || path != built_map_path) {
        map_built = false;
        pending_map_bytes.clear();
    }
}

void MatchLoad::plan_steps(bool synthetic, const std::vector<MeleeSlot>& slots) {
    load_plan.reset();
    load_plan.planned = true;
    const bool old_plan = load_plan_old();
    auto add = [&](LoadStep::Kind k, std::string arg, std::string label) {
        load_plan.steps.push_back(LoadStep{k, std::move(arg), std::move(label)});
    };
    if (!synthetic) {
        add(LoadStep::Kind::MapBytes, {}, "Reading the map archive");
        add(LoadStep::Kind::MapTerrain, {}, "Decoding terrain");
        add(LoadStep::Kind::MapCliffs, {}, "Placing cliffs");
        add(LoadStep::Kind::MapMesh, {}, "Building the terrain mesh");
        if (!old_plan) {
            add(LoadStep::Kind::MapPaint, {}, "Painting the terrain");
            add(LoadStep::Kind::MapWater, {}, "Placing water and roads");
        }
    }
    add(LoadStep::Kind::Layout, {}, "Loading the interface layout");
    add(LoadStep::Kind::Font, {}, "Loading fonts");
    for (const MeleeSlot& sl : slots) {
        const RaceUnits u = race_units(sl.race);
        std::string all;
        for (const char* tok : {u.hall, u.worker, u.producer, u.supply, u.army}) {
            if (!tok || !*tok) continue;
            if (old_plan) add(LoadStep::Kind::Model, tok, std::string("Loading ") + tok);
            all += std::string(tok) + "|";
        }
        if (!old_plan) add(LoadStep::Kind::Models, all, "Loading the units");
    }
    if (old_plan) return;
    static const char* const kStart[] = {"Seating the players", "Loading the units of the map", "Setting the heights", "Building the world", "Starting the mission",
                                         "Placing doodads",     "Reading the upgrades",         "Connecting the rules", "Starting the match"};
    static_assert(std::size(kStart) == std::size_t(StartStage::Count));
    for (int i = 0; i < int(StartStage::Count); ++i) {
        const std::string label = kStart[i];
        if (StartStage(i) != StartStage::Units) add(LoadStep::Kind::Start, std::to_string(i), label);
        else if (!synthetic)
            for (std::size_t part = 0; part < kNeutralParts; ++part) add(LoadStep::Kind::Neutrals, std::to_string(part), label);
    }
}

void MatchLoad::read_archive(casc::Storage& store, const std::string& mission, const platform::MapEntry* map) {
    if (!mission.empty() && api_map_bytes.empty()) {
        pending_map_bytes.clear();
    } else if (!api_map_bytes.empty()) {
        pending_map_bytes = std::move(api_map_bytes);
        api_map_bytes.clear();
    } else if (map->casc) {
        pending_map_bytes = store.read_by_name(map->path);
    } else {
        std::ifstream in(omc::platform::u8path(map->path), std::ios::binary);
        pending_map_bytes.assign(std::istreambuf_iterator<char>(in),
                                  std::istreambuf_iterator<char>());
    }
}

std::unordered_map<std::string, std::vector<std::uint8_t>> MatchLoad::archive_assets() const {
    std::unordered_map<std::string, std::vector<std::uint8_t>> ov;
    if (!std::getenv("OMC_NO_MAP_ASSETS") && !pending_map_bytes.empty()) {
        try {
            const formats::Mpq arc = formats::Mpq::open(pending_map_bytes);
            for (const std::string& name : arc.list()) {
                std::string key = name;
                for (char& c : key) c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
                if (key.compare(0, 7, "assets/") != 0) continue;
                try { ov.emplace(std::move(key), arc.read_file(name)); } catch (const std::exception&) {}
            }
        } catch (const std::exception&) {}
    }
    if (std::getenv("OMC_MAP_ASSETS_TRACE")) std::fprintf(stderr, "[mapassets] %zu files from the map archive\n", ov.size());
    return ov;
}

std::vector<std::uint8_t> MatchLoad::document_header(casc::Storage& store, const std::string& mission) const {
    if (pending_map_bytes.empty() && !mission.empty())
        return store.read_by_name(mission + "/DocumentHeader");
    const formats::Mpq arc = formats::Mpq::open(pending_map_bytes);
    return arc.read_file("DocumentHeader");
}

void MatchLoad::load_dependencies(casc::Storage& store, data::Catalog& cat, const std::string& mission) {
    cat.unload_dependencies();
    if (!std::getenv("OMC_NO_MAP_CAMPAIGN_UNITS") && !std::getenv("OMC_MAP_DEPENDENCY_OLD")) {
        try {
            const std::vector<std::string> deps =
                formats::parse_document_dependencies(document_header(store, mission));
            const std::size_t added = cat.load_dependencies(store, deps, !mission.empty(), mission);
            if (std::getenv("OMC_PLACED_DROP_TRACE"))
                std::fprintf(stderr, "[map-dependency] %zu declared, %zu data root(s) added (missing ids only)\n",
                             deps.size(), added);
        } catch (const std::exception&) {
        }
    } else if (!std::getenv("OMC_NO_MAP_CAMPAIGN_UNITS")) {
        try {
            const std::vector<std::uint8_t> hb = document_header(store, mission);
            std::string header(hb.begin(), hb.end());
            for (char& c : header) c = char(std::tolower(static_cast<unsigned char>(c)));
            int depth = 0;
            if (header.find("campaigns/liberty.sc2campaign") != std::string::npos) depth = std::max(depth, 1);
            if (header.find("campaigns/swarm.sc2campaign") != std::string::npos) depth = std::max(depth, 2);
            if (header.find("campaigns/void.sc2campaign") != std::string::npos) depth = std::max(depth, 3);
            static int loaded_depth = 0;
            if (depth > loaded_depth) {
                static const char* const kChain[] = {"campaigns/liberty.sc2campaign/base.sc2data",
                                                     "campaigns/swarm.sc2campaign/base.sc2data",
                                                     "campaigns/void.sc2campaign/base.sc2data"};
                std::vector<std::string> roots(kChain + loaded_depth, kChain + depth);
                cat.load_missing_only(store, roots);
                loaded_depth = depth;
                if (std::getenv("OMC_PLACED_DROP_TRACE"))
                    std::fprintf(stderr, "[map-campaign] dependency depth %d: %zu campaign root(s) added (missing ids only)\n", depth, roots.size());
            }
        } catch (const std::exception&) {
        }
    }
}

void MatchLoad::decode_map(casc::Storage& store, data::Catalog& cat, MeleeModels& models, const std::string& mission) {
    real_map = std::make_unique<formats::LoadedMap>(
        pending_map_bytes.empty() && !mission.empty()
            ? campaign::load_mission_map_full(store, mission)
            : formats::load_map_terrain(std::move(pending_map_bytes)));
    pending_map_bytes.clear();
    models.set_tileset(store, real_map->tileset);
    app::stamp_map_doodads(cat, *real_map);
    app::stamp_map_units(cat, *real_map);
    if (!std::getenv("OMC_NO_DOODAD_MODEL_SCALE")) {
        std::map<std::string, std::array<float, 3>> model_scale;
        for (formats::PlacedDoodad& d : real_map->objects.doodads) {
            auto it = model_scale.find(d.type);
            if (it == model_scale.end()) it = model_scale.emplace(d.type, data::resolve_doodad_model_scale(cat, d.type)).first;
            d.sx *= it->second[0];
            d.sy *= it->second[1];
            d.sz *= it->second[2];
        }
    }
}

void MatchLoad::read_environment(const data::Catalog& cat) {
    current_env = data::resolve_map_environment(cat, real_map->tileset);
    if (const std::vector<std::uint8_t>* lx = real_map->game_data_file("LightData.xml")) data::overlay_map_light(current_env, *lx);
    if (const std::vector<std::uint8_t>* tx = real_map->game_data_file("TerrainData.xml")) data::overlay_map_terrain(current_env, *tx, real_map->tileset);
    current_env.params["EngineZOffset"] = formats::engine_z_offset(*real_map);
    if (std::getenv("OMC_ENV_TRACE"))
        std::fprintf(stderr, "env: tileset %s -> light %s (%s) found=%d exposure=%.3f white=%.3f ambient=%.3f,%.3f,%.3f key=%d params=%zu\n",
                     real_map->tileset.c_str(), current_env.light_id.c_str(), current_env.resolution.c_str(),
                     int(current_env.found), current_env.hdr_exposure, current_env.hdr_white_point,
                     current_env.ambient_color[0], current_env.ambient_color[1], current_env.ambient_color[2],
                     int(current_env.key.present), current_env.params.size());
}

void MatchLoad::build_cliffs(casc::Storage& store) {
    real_cliffs = app::place_cliffs(store, *real_map);
    app::weld_cliff_seams(real_cliffs);
    app::apply_cliff_vertex_shade(real_cliffs, *real_map);
    app::apply_cliff_depth_gain(real_cliffs);
}

void MatchLoad::build_ground(casc::Storage& store, MeleeModels& models) {
    ground_cuts.forget();
    if (real_map->heightmap_raw.empty()) {
        real_ground = formats::Model{};
        real_water = formats::Model{};
        real_roads = formats::Model{};
        finish_map();
        return;
    }
    const bool vertex_ground = !real_map->cliff.empty();
    const bool cliff_ground = vertex_ground && !real_cliffs.instances.empty() && !std::getenv("OMC_NO_CLIFF_GROUND");
    const std::vector<std::uint8_t> cliff_cells = cliff_ground ? app::cliff_ground_cells(real_cliffs, *real_map) : std::vector<std::uint8_t>{};
    real_ground = vertex_ground ? formats::build_map_mesh_vertex(*real_map, 1.0f, cliff_ground ? &cliff_cells : nullptr)
                                 : formats::build_map_mesh_stepped(*real_map, 1.0f, 128, true);
    if (vertex_ground) app::flatten_adjusted_terrain(real_ground, store, models, *real_map);
    ground_piece_region = std::uint32_t(real_ground.regions.size());
    if (cliff_ground) app::append_cliff_ground(real_ground, real_cliffs, *real_map);
    if (vertex_ground) append_terrain_material_doodads(real_ground, store, models, *real_map);
}

void MatchLoad::trim_roads() {
    const float mw = float(real_map->cell_width()), mh = float(real_map->cell_height());
    formats::Model& rm = real_roads;
    for (const formats::M3Region& rg : rm.regions)
        for (std::uint32_t t = rg.first_index; t + 2 < rg.first_index + rg.num_indices && t + 2 < rm.indices.size(); t += 3) {
            float cx = 0.0f, cy = 0.0f;
            bool ok = true;
            for (int k = 0; k < 3; ++k) {
                const std::size_t v = std::size_t(rg.first_vertex) + rm.indices[t + std::uint32_t(k)];
                if (v * 3 + 1 >= rm.positions.size()) { ok = false; break; }
                cx += rm.positions[v * 3];
                cy += rm.positions[v * 3 + 1];
            }
            if (!ok) continue;
            cx /= 3.0f;
            cy /= 3.0f;
            if (cx < 0.0f || cy < 0.0f || cx > mw || cy > mh) rm.indices[t + 1] = rm.indices[t + 2] = rm.indices[t];
        }
}

void MatchLoad::trace_ground() const {
    auto zr = [](const formats::Model& m, float& lo, float& hi) {
        lo = 1e9f; hi = -1e9f;
        for (std::size_t v = 2; v < m.positions.size(); v += 3) { lo = std::min(lo, m.positions[v]); hi = std::max(hi, m.positions[v]); }
    };
    float gl, gh, wl, wh;
    zr(real_ground, gl, gh); zr(real_water, wl, wh);
    std::fprintf(stderr, "env: ground z %.2f..%.2f  water z %.2f..%.2f (%zu planes, type %s)\n", gl, gh, wl, wh,
                 real_map->water.planes.size(), real_map->water.planes.empty() ? "-" : real_map->water.planes.front().type.c_str());
}

void MatchLoad::build_water_and_roads(casc::Storage& store, MeleeModels& models) {
    const std::vector<std::uint8_t>* map_water_xml = real_map->game_data_file("WaterData.xml");
    const auto water_heights = water_type_heights(store, map_water_xml);
    real_water = formats::build_map_water(*real_map, 1.0f, 0.5f, &water_heights);
    real_water_rgba = {1.0f, 1.0f, 1.0f, 1.0f};
    real_roads = !std::getenv("OMC_ROAD_TERRAIN_SPEC")
                      ? build_map_roads(store, *real_map)
                      : build_map_roads(store, *real_map, float(current_env.param("TerrainSpecularExp", 100.0)),
                                        float(current_env.param("TerrainHDRSpecular", 1.0) / std::max(current_env.param("HDRSpecMultiplier", 1.0), 1e-3)));
    const double proj_spec_mult = current_env.param("HDRSpecMultiplier", 1.0);
    append_ground_overlay(real_roads, build_map_projectors(store, models, *real_map, float(current_env.param("TerrainSpecularExp", 100.0)),
                                                            float(current_env.param("TerrainHDRSpecular", 1.0) / (proj_spec_mult > 0.0 ? proj_spec_mult : 1.0))));
    if (!std::getenv("OMC_ROAD_OVERHANG")) trim_roads();
    if (std::getenv("OMC_ENV_TRACE")) trace_ground();
    if (!real_map->water.planes.empty()) {
        const auto mats = water_type_materials(store, map_water_xml);
        const auto it = mats.find(real_map->water.planes.front().type);
        if (it != mats.end())
            real_water_rgba = {it->second.color[0], it->second.color[1], it->second.color[2], it->second.color[3]};
    }
    finish_map();
}

void MatchLoad::finish_map() {
    map_built = true;
    built_map_path = match_map_path;
}

void MatchLoad::drop_map() {
    real_map.reset();
    real_cliffs = CliffField{};
    real_doodads.clear();
    real_fluff.clear();
    api_map_bytes.clear();
    pending_map_bytes.clear();
    map_built = false;
}

}
