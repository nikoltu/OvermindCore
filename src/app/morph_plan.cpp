#include "omc/app/morph_plan.hpp"

#include <optional>
#include <string>

#include "omc/data/catalog.hpp"

namespace omc::app {

std::optional<sim::BehaviorInstance> morph_behavior_instance(const data::Catalog& cat, const std::string& beh) {
    const auto bb = cat.behavior_buff(beh);
    if (!bb) return std::nullopt;
    sim::BehaviorInstance b;
    b.src = behavior_id_hash(beh);
    b.permanent = true;
    b.speed_mult = sim::Fixed::from_double(bb->move_speed_mult);
    b.root = bb->root;
    b.stun = bb->stun;
    b.suppress_attack = bb->suppress_attack;
    b.invulnerable = bb->invulnerable;
    b.uncommandable = bb->uncommandable;
    b.untargetable = bb->untargetable;
    b.suppress_cloak = bb->suppress_cloak;
    b.disable_abils = bb->disable_abils;
    b.disable_production = bb->disable_production;
    b.disable_research = bb->disable_research;
    b.disable_spawner = bb->disable_spawner;
    b.disable_morph = bb->disable_morph;
    b.disable_transport = bb->disable_transport;
    for (const std::string& a : bb->disabled_abils) b.disabled_abils.push_back(behavior_id_hash(a));
    for (const std::string& w : bb->disabled_weapons) b.disabled_weapons.push_back(behavior_id_hash(w));
    b.benign = bb->benign;
    b.passive = bb->passive;
    b.stasis = bb->stasis;
    return b;
}

}
