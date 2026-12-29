#pragma once

#include "omc/app/control_groups.hpp"
#include "omc/sim/types.hpp"

namespace omc::sim {
class World;
}

namespace omc::app {

struct CameraPose {
    float x = 0, y = 0, zoom = 1;
};

class CameraBookmarks {
public:
    static constexpr int kSlots = 8;

    void save(int slot, const CameraPose& p) {
        if (ok(slot)) {
            slots_[slot] = p;
            set_[slot] = true;
        }
    }
    bool recall(int slot, CameraPose& out) const {
        if (ok(slot) && set_[slot]) {
            out = slots_[slot];
            return true;
        }
        return false;
    }
    bool is_set(int slot) const { return ok(slot) && set_[slot]; }

private:
    static bool ok(int s) { return s >= 0 && s < kSlots; }
    CameraPose slots_[kSlots];
    bool set_[kSlots] = {};
};

bool control_group_center(const ControlGroups& groups, int slot,
                                 const sim::World& w, float& cx, float& cy);

}
