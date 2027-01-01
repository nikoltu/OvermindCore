#include "omc/rules/custom_resource.hpp"

#include "omc/data/catalog.hpp"
#include "omc/rules/ability.hpp"
#include "omc/sim/custom_resource.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

static bool custom_resource(const data::Catalog& cat, const std::string& unit_id, std::string& type) {
    type = cat.scalar("CUnit", unit_id, "ResourceType").value_or("");
    return !type.empty() && type != "Minerals" && type != "Vespene" && !sim::harvest_stages_old();
}

void set_custom_resource(const data::Catalog& cat, const std::string& unit_id, sim::Unit& u) {
    std::string type;
    if (u.resource_left <= 0 || !custom_resource(cat, unit_id, type)) return;
    u.resource_kind = behavior_id_hash(type);
    const std::string carry = cat.resource_carry_behavior(unit_id);
    u.resource_buff = carry.empty() ? 0 : behavior_id_hash(carry);
}

std::map<std::uint32_t, sim::EffectRef> build_carry_behaviors(const data::Catalog& cat, sim::World& world) {
    std::map<std::uint32_t, sim::EffectRef> out;
    std::string type;
    for (const std::string& unit : cat.ids("CUnit")) {
        const data::Catalog::Entry* e = cat.find("CUnit", unit);
        if (!e || e->is_default || !custom_resource(cat, unit, type)) continue;
        const std::string carry = cat.resource_carry_behavior(unit);
        if (carry.empty() || out.count(behavior_id_hash(carry))) continue;
        if (const sim::EffectRef r = behavior_effect(cat, world, carry); r >= 0) out.emplace(behavior_id_hash(carry), r);
    }
    return out;
}

}
