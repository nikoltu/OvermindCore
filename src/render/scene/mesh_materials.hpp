#pragma once

#include "mesh_cache.hpp"

namespace omc::render {

void mesh_mask_rows(SceneMesh& mesh, const formats::Model& m, const TextureCache& textures);
void mesh_fresnel_rows(SceneMesh& mesh, const formats::Model& m);
void mesh_uv_rows(SceneMesh& mesh, const formats::Model& m);
void mesh_mask_levels(SceneMesh& mesh, const formats::Model& m);
void mesh_env_rows(SceneMesh& mesh, const formats::Model& m, const TextureCache& textures);
void mesh_uv_sources(SceneMesh& mesh, const formats::Model& m);
void mesh_axis_clamps(SceneMesh& mesh, const formats::Model& m);
void mesh_specular_rows(SceneMesh& mesh, const formats::Model& m);
bool mask_place_now(const SceneInstance& inst, const SceneMesh& mesh, std::size_t d, float xf[4], float at[4]);
void mask2_place_now(const SceneInstance& inst, const SceneMesh& mesh, std::size_t d, float at[2]);

}
