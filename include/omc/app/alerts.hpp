#pragma once

#include <string>
#include <vector>

#include "omc/app/hud_messages.hpp"
#include "omc/core/fixed.hpp"
#include "omc/sim/types.hpp"

namespace omc::sim {
class World;
}

namespace omc::app {

enum class AlertKind { AttackUnit, AttackTown, UpgradeComplete, BuildComplete, ResourceExhausted };
struct AlertFired {
    AlertKind kind = AlertKind::AttackUnit;
    float x = 0.0f, y = 0.0f;
};

struct MatchBytes;

class AlertWatcher {
    friend struct MatchBytes;
public:
    explicit AlertWatcher(int player = 0) : player_(player) {}
    const std::vector<AlertFired>& fired() const { return fired_; }

    void set_player(int p) { player_ = p; }

    struct Overlap {
        float duration = 15.0f, local_radius = 15.0f, life = 15.0f;
        int local_count = 1, global_count = 2;
    };
    void set_overlap(const Overlap& o) { overlap_ = o; }

    void observe(const sim::World& world, MessageLog& log, float dt);

private:
    struct Shadow {
        bool known = false;
        bool alive = true;
        sim::Fixed hp, shields, x, y;
        std::string type;
        sim::Fixed paid;
    };
    struct Active {
        AlertKind kind;
        float x, y, age;
    };
    std::vector<AlertFired> fired_;

    bool admit(AlertKind kind, float x, float y) const {
        int local = 0, global = 0;
        const float r2 = overlap_.local_radius * overlap_.local_radius;
        for (const Active& a : active_) {
            if (a.kind != kind) continue;
            ++global;
            if ((a.x - x) * (a.x - x) + (a.y - y) * (a.y - y) <= r2) ++local;
        }
        return local < overlap_.local_count && global < overlap_.global_count;
    }

    int player_;
    std::vector<Shadow> shadows_;
    std::vector<Active> active_;
    Overlap overlap_;
};

}
