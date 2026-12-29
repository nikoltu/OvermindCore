#pragma once

#include <cstddef>

#include "mesh_cache.hpp"
#include "omc/render/scene.hpp"

namespace omc::render {

const char* material_trace();
void trace_material(const SceneInstance& inst, const SceneMesh& mesh, std::size_t d, const FxRecord& rec);

}
