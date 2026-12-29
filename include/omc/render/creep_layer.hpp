#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "omc/formats/m3.hpp"
#include "omc/sim/creep.hpp"

namespace omc::casc {
class Storage;
}

namespace omc::render {

void set_model_diffuse(formats::Model& m, const std::string& diffuse_path);

const std::vector<std::string>& creep_texture_candidates();

std::string resolve_creep_diffuse(const casc::Storage& store);

formats::Model build_creep_model(const sim::CreepGrid& grid,
                                 const std::function<float(float, float)>& ground_z,
                                 float z_offset, float uv_tiles_per_cell,
                                 const std::string& diffuse_path, int fringe_cells = 0,
                                 float map_w = 0.0f, float map_h = 0.0f, float uv_angle = 0.0f);

void drape_creep_model(formats::Model& creep, const sim::CreepGrid& grid, const formats::Model& ground, std::uint32_t first_region,
                       float z_offset, float uv_tiles, float map_w, float map_h, float uv_angle);

std::vector<std::uint8_t> creep_model_cells(const formats::Model& model, const sim::CreepGrid& grid);

std::vector<std::uint8_t> creep_grid_cells(const sim::CreepGrid& grid);

}
