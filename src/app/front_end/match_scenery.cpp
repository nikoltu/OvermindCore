#include "omc/app/front_end/match_load.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

#include "omc/app/shoreline_place.hpp"
#include "omc/app/water_heights.hpp"

namespace omc::app {

void MatchLoad::trace_heights(const char* box, float voff) const {
    int bx0 = 0, bx1 = 0, by0 = 0, by1 = 0;
    if (std::sscanf(box, "%d,%d,%d,%d", &bx0, &bx1, &by0, &by1) == 4) {
        std::map<std::pair<int, int>, float> zs;
        for (std::size_t i = 0; i + 2 < real_ground.positions.size(); i += 3) {
            const float px = real_ground.positions[i], py = real_ground.positions[i + 1];
            const int ix = int(std::lround(px)), iy = int(std::lround(py));
            if (std::fabs(px - float(ix)) > 1e-3f || std::fabs(py - float(iy)) > 1e-3f) continue;
            if (ix < bx0 || ix > bx1 || iy < by0 || iy > by1) continue;
            zs.emplace(std::make_pair(ix, iy), real_ground.positions[i + 2] + voff);
        }
        float wmin = 1e9f, wmax = -1e9f;
        for (std::size_t i = 2; i < real_water.positions.size(); i += 3) {
            wmin = std::min(wmin, real_water.positions[i] + voff);
            wmax = std::max(wmax, real_water.positions[i] + voff);
        }
        std::fprintf(stderr, "[ground] water plane z %.3f .. %.3f (offset %.3f)\n", double(wmin), double(wmax), double(voff));
        for (int y = by1; y >= by0; --y) {
            std::fprintf(stderr, "[ground] %3d", y);
            for (int x = bx0; x <= bx1; ++x) {
                auto it = zs.find({x, y});
                std::fprintf(stderr, " %5.2f", it == zs.end() ? -99.0 : double(it->second));
            }
            std::fprintf(stderr, "\n");
        }
    }
}

void MatchLoad::settle_doodads(const data::Catalog& cat, const std::vector<float>& th, float z_off) {
    real_doodads = real_map->objects.doodads;
    const auto& cm = real_map->cliff;
    std::map<std::string, float> actor_scale;
    const bool no_actor_scale = std::getenv("OMC_DOODAD_ACTOR_SCALE") == nullptr;
    for (formats::PlacedDoodad& d : real_doodads) {
        if (!no_actor_scale) {
            auto it = actor_scale.find(d.type);
            if (it == actor_scale.end()) {
                float s = 1.0f;
                if (cat.find("CActorDoodad", d.type))
                    for (const core::XmlNode& n : cat.resolved("CActorDoodad", d.type)) {
                        if (n.name != "RandomScaleRange") continue;
                        const std::string* v = n.attr("value");
                        float a = 1.0f, b = 1.0f;
                        if (v && std::sscanf(v->c_str(), "%f,%f", &a, &b) == 2) s = (a == b && a > 0.0f) ? a : 1.0f;
                    }
                it = actor_scale.emplace(d.type, s).first;
            }
            d.sx *= it->second;
            d.sy *= it->second;
            d.sz *= it->second;
        }
        const int cx = int(d.x), cy = int(d.y);
        if (!th.empty() && !cm.empty() && cx >= 0 && cy >= 0 && std::uint32_t(cx) < cm.width &&
            std::uint32_t(cy) < cm.height) {
            const std::size_t L = std::size_t(cm.levels[std::size_t(cy) * cm.width + cx]);
            static const char* kZAuthored = std::getenv("OMC_DOODAD_Z_AUTHORED");
            const bool z_authored = kZAuthored && d.type.compare(0, std::strlen(kZAuthored), kZAuthored) == 0;
            if (z_authored) {
                static int shown = 0;
                if (shown++ < 6) std::fprintf(stderr, "[doodadz] %s at %.2f %.2f authored %.3f offset %.3f tier %.3f\n", d.type.c_str(), double(d.x), double(d.y), double(d.z), double(z_off), double(th[L < th.size() ? L : th.size() - 1]));
            }
            d.z = (d.height_absolute || z_authored) ? d.z - z_off : th[L < th.size() ? L : th.size() - 1];
        } else {
            d.z = 0.0f;
        }
    }
}

void MatchLoad::add_shoreline(casc::Storage& store) {
    const std::vector<std::uint8_t>* sw = real_map->game_data_file("WaterData.xml");
    static const float kShoreSpacing = std::getenv("OMC_SHORELINE_SPACING") ? float(std::atof(std::getenv("OMC_SHORELINE_SPACING"))) : 2.0f;
    const auto shore = shoreline_placements(*real_map, water_type_heights(store, sw), store, sw, kShoreSpacing);
    real_doodads.insert(real_doodads.end(), shore.begin(), shore.end());
    if (std::getenv("OMC_SHORELINE_TRACE")) {
        std::fprintf(stderr, "[shoreline] %zu instances\n", shore.size());
        for (std::size_t k = 0; k < shore.size() && k < 12; ++k)
            std::fprintf(stderr, "[shoreline]   %s at (%.2f, %.2f, z %.2f) facing %.2f\n", shore[k].type.c_str(), double(shore[k].x), double(shore[k].y),
                         double(shore[k].z), double(shore[k].rotation));
    }
}

void MatchLoad::scatter_fluff(const data::Catalog& cat, const std::vector<float>& th, float z_off) {
    real_fluff.clear();
    if (!real_map->fluff.empty() && !std::getenv("OMC_NO_FLUFF")) {
        struct FluffRow { std::string model; float prob = 0.0f; bool random_rotation = false; int variations = 1; float smin = 1.0f, smax = 1.0f; };
        std::vector<std::vector<FluffRow>> rows(real_map->tileset_textures.size());
        for (std::size_t s = 0; s < rows.size(); ++s) {
            const std::string& tex = real_map->tileset_textures[s];
            if (tex.empty() || !cat.find("CTerrainTex", tex)) continue;
            for (const core::XmlNode& n : cat.resolved("CTerrainTex", tex)) {
                if (n.name != "DoodadEntry") continue;
                FluffRow r;
                for (const core::XmlNode& c : n.children) {
                    const std::string v = c.attr_or("value", "");
                    if (c.name == "Model") r.model = v;
                    else if (c.name == "Probability") r.prob = std::strtof(v.c_str(), nullptr);
                    else if (c.name == "RandomRotation") r.random_rotation = v != "0";
                }
                if (r.model.empty() || r.prob <= 0.0f || !cat.find("CModelFoliage", r.model)) continue;
                for (const core::XmlNode& f : cat.resolved("CModelFoliage", r.model)) {
                    const std::string v = f.attr_or("value", "");
                    if (f.name == "VariationCount") r.variations = std::max(1, std::atoi(v.c_str()));
                    else if (f.name == "ScaleMin") r.smin = std::strtof(v.c_str(), nullptr);
                    else if (f.name == "ScaleMax") r.smax = std::strtof(v.c_str(), nullptr);
                }
                rows[s].push_back(std::move(r));
            }
            if (std::getenv("OMC_ENV_TRACE")) {
                std::fprintf(stderr, "fluff: slot %zu '%s' found %d rows %zu\n", s, tex.c_str(), int(cat.find("CTerrainTex", tex) != nullptr), rows[s].size());
                for (const FluffRow& r : rows[s])
                    std::fprintf(stderr, "fluff:   row '%s' probability %.3f variations %d scale %.3f .. %.3f\n", r.model.c_str(), double(r.prob), r.variations,
                                 double(r.smin), double(r.smax));
            }
        }
        const auto hash01 = [](std::uint32_t i, std::uint32_t salt) {
            std::uint32_t h = i * 0x9E3779B1u ^ (salt * 0x85EBCA6Bu);
            h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
            return float(h & 0xFFFFFFu) / float(0x1000000);
        };
        real_fluff.reserve(real_map->fluff.size());
        for (std::size_t i = 0; i < real_map->fluff.size(); ++i) {
            const formats::LoadedMap::FluffDoodad& f = real_map->fluff[i];
            if (std::size_t(f.slot) >= rows.size() || rows[f.slot].empty()) continue;
            const std::vector<FluffRow>& rs = rows[f.slot];
            static const bool kWeights = std::getenv("OMC_FLUFF_WEIGHTS") != nullptr;
            const FluffRow* row = nullptr;
            if (kWeights) {
                float total = 0.0f;
                for (const FluffRow& r : rs) total += r.prob;
                float pick = hash01(std::uint32_t(i), 1) * total;
                row = &rs.back();
                for (const FluffRow& r : rs) {
                    if (pick < r.prob) { row = &r; break; }
                    pick -= r.prob;
                }
            } else {
                for (std::size_t k = 0; k < rs.size(); ++k)
                    if (hash01(std::uint32_t(i), 16 + std::uint32_t(k)) < rs[k].prob) { row = &rs[k]; break; }
            }
            if (!row) continue;
            formats::PlacedDoodad d;
            d.type = row->model;
            d.x = f.x;
            d.y = f.y;
            d.z = formats::vertex_ground_bilinear(*real_map, th, z_off, f.x, f.y);
            d.rotation = row->random_rotation ? hash01(std::uint32_t(i), 2) * 6.2831853f : 0.0f;
            d.variation = std::min(row->variations - 1, int(hash01(std::uint32_t(i), 3) * float(row->variations)));
            d.sx = d.sy = d.sz = row->smin + (row->smax - row->smin) * hash01(std::uint32_t(i), 4);
            real_fluff.push_back(std::move(d));
        }
    }
    if (std::getenv("OMC_ENV_TRACE"))
        std::fprintf(stderr, "fluff: %zu records, %zu texture slots, %zu resolved\n", real_map->fluff.size(), real_map->tileset_textures.size(), real_fluff.size());
}

}
