#pragma once

#include <cstdint>
#include <vector>

#include "omc/campaign/ground_state.hpp"
#include "omc/formats/m3.hpp"
#include "omc/render/scene.hpp"

namespace omc::app {

class GroundCut {
  public:
    void apply(formats::Model& model, const campaign::GroundState& state);
    void restore(formats::Model& model);
    void forget() { whole_.clear(); drawn_ = 0; }
    std::uint64_t version() const { return drawn_; }

  private:
    std::vector<std::uint16_t> whole_;
    std::uint64_t made_ = 0;
    std::uint64_t drawn_ = 0;
};

struct GroundCuts {
    formats::Model* ground = nullptr;
    formats::Model* roads = nullptr;
    GroundCut ground_cut, roads_cut;

    void apply(const campaign::GroundState& state);
    void restore();
    void forget();
};

std::vector<render::SceneInstance> cliffs_left(const std::vector<render::SceneInstance>& cliffs, const campaign::GroundState& state);

}
