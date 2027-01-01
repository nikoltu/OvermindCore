#include "omc/app/ground_cut.hpp"

#include <algorithm>

namespace omc::app {

void GroundCut::apply(formats::Model& model, const campaign::GroundState& state) {
    restore(model);
    if (state.hidden_cells.empty()) return;
    whole_ = model.indices;
    const std::size_t vertices = model.positions.size() / 3;
    for (const formats::M3Region& r : model.regions) {
        const std::size_t end = std::min(std::size_t(r.first_index) + r.num_indices, model.indices.size());
        for (std::size_t t = r.first_index; t + 2 < end; t += 3) {
            float x = 0.0f, y = 0.0f;
            bool ok = true;
            for (std::size_t k = 0; k < 3; ++k) {
                const std::size_t v = std::size_t(r.first_vertex) + whole_[t + k];
                if (v >= vertices) { ok = false; break; }
                x += model.positions[v * 3];
                y += model.positions[v * 3 + 1];
            }
            if (ok && state.cell_hidden(x / 3.0f, y / 3.0f)) model.indices[t + 1] = model.indices[t + 2] = model.indices[t];
        }
    }
    drawn_ = ++made_;
}

void GroundCut::restore(formats::Model& model) {
    if (!whole_.empty() && whole_.size() == model.indices.size()) model.indices = std::move(whole_);
    forget();
}

void GroundCuts::apply(const campaign::GroundState& state) {
    if (ground) ground_cut.apply(*ground, state);
    if (roads) roads_cut.apply(*roads, state);
}

void GroundCuts::restore() {
    if (ground) ground_cut.restore(*ground);
    if (roads) roads_cut.restore(*roads);
}

void GroundCuts::forget() {
    ground_cut.forget();
    roads_cut.forget();
}

std::vector<render::SceneInstance> cliffs_left(const std::vector<render::SceneInstance>& cliffs, const campaign::GroundState& state) {
    std::vector<render::SceneInstance> out;
    for (const render::SceneInstance& c : cliffs) {
        const float lx = c.model ? (c.model->bounds_min[0] + c.model->bounds_max[0]) * 0.5f : 0.0f;
        const float ly = c.model ? (c.model->bounds_min[1] + c.model->bounds_max[1]) * 0.5f : 0.0f;
        const auto& m = c.world.m;
        if (!state.cell_hidden(m[0] * lx + m[4] * ly + m[12], m[1] * lx + m[5] * ly + m[13])) out.push_back(c);
    }
    return out;
}

}
