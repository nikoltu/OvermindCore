#pragma once

#include <array>

#include "omc/data/site_ops.hpp"

namespace omc::render {

struct SceneInstance;

struct HostLook {
    bool visible = true;
    float opacity = 1.0f;
    std::array<float, 3> tint = {1.0f, 1.0f, 1.0f};
    std::array<float, 4> team = {0.0f, 0.0f, 0.0f, -1.0f};
    std::array<float, 4> team_emissive = {0.0f, 0.0f, 0.0f, -1.0f};
};

struct LookTie {
    data::Inherits inherits;
    HostLook look;
    bool taken = false;

    bool wants_host() const { return inherits.any() && !(taken && inherits.once); }
    void take(const HostLook& host);
    bool apply(SceneInstance& inst) const;
};

}
