#include "omc/app/alerts.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "omc/sim/world.hpp"

namespace omc::app {

void AlertWatcher::observe(const sim::World& world, MessageLog& log, float dt) {
    fired_.clear();
    for (Active& a : active_) a.age += dt;
    active_.erase(std::remove_if(active_.begin(), active_.end(),
                                 [&](const Active& a) { return a.age >= overlap_.duration; }),
                  active_.end());

    const std::vector<sim::Unit>& units = world.units();
    if (shadows_.size() < units.size()) shadows_.resize(units.size());

    for (std::size_t i = 0; i < units.size(); ++i) {
        const sim::Unit& u = units[i];
        Shadow& s = shadows_[i];
        static const bool kMorphOld = std::getenv("OMC_ALERT_MORPH_OLD") != nullptr;
        static const bool kLifeCostOld = std::getenv("OMC_ALERT_LIFE_COST_OLD") != nullptr;
        if (u.player != player_ || !s.known) {
            s = Shadow{true, u.alive, u.hp, u.shields, u.x, u.y, u.catalog_id, u.life_paid};
            continue;
        }
        const bool reshaped = !kMorphOld && (u.catalog_id != s.type || world.is_morphing(std::uint32_t(i)));
        const bool paid = !kLifeCostOld && u.shields >= s.shields && u.hp < s.hp && s.hp - u.hp <= u.life_paid - s.paid;
        if (u.alive && !reshaped && !paid && (u.hp < s.hp || u.shields < s.shields)) {
            const bool authored = !u.catalog_id.empty();
            const AlertKind kind = (authored ? u.town_alert : u.speed.raw() == 0)
                                       ? AlertKind::AttackTown
                                       : AlertKind::AttackUnit;
            const float x = float(u.x.to_double()), y = float(u.y.to_double());
            if (admit(kind, x, y)) {
                log.emit(MsgZone::Alert, "Your forces are under attack", overlap_.life, true, x, y);
                active_.push_back({kind, x, y, 0.0f});
                fired_.push_back({kind, x, y});
            }
        }
        s = Shadow{true, u.alive, u.hp, u.shields, u.x, u.y, u.catalog_id, u.life_paid};
    }
}

}
