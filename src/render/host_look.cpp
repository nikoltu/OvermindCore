#include "omc/render/host_look.hpp"

#include "omc/render/scene.hpp"

namespace omc::render {

void LookTie::take(const HostLook& host) {
    if (!wants_host()) return;
    look = host;
    taken = true;
}

bool LookTie::apply(SceneInstance& inst) const {
    if (!taken) return true;
    if (inherits.visibility && !look.visible) return false;
    if (inherits.opacity) inst.opacity *= look.opacity;
    if (inherits.tint)
        for (std::size_t k = 0; k < 3; ++k) inst.tint[k] *= look.tint[k];
    if (inherits.team) {
        inst.team = look.team;
        inst.team_emissive = look.team_emissive;
    }
    return inst.opacity > 0.0f;
}

}
