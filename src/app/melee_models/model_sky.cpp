#include "melee_models_internal.hpp"

#include <cstdlib>

namespace omc::app {

const formats::Model* MeleeModels::sky_model(casc::Storage& store, const std::string& model_id) {
    static const bool old = std::getenv("OMC_ROOM_SKY_MODEL_OLD") != nullptr;
    const formats::Model* plain = cmodel(store, model_id);
    if (plain || old || model_id.empty()) return plain;
    camera_model(store, model_id, std::string());
    const auto it = portraits_.find("camera_model:" + model_id + "|");
    return it == portraits_.end() || !it->second.model.vertex_count ? nullptr : &it->second.model;
}

}
