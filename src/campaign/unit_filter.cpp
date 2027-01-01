#include "omc/campaign/unit_filter.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/data/catalog.hpp"
#include "omc/sim/weapon.hpp"

namespace omc::campaign {

namespace {

bool env_flag(const char* name) {
    const char* e = std::getenv(name);
    return e && *e && *e != '0';
}

bool shielded_from_harm(const sim::Unit& u) {
    static const bool old = env_flag("OMC_FILTER_SHIELDED_OLD");
    if (u.invulnerable_flag || u.script_state(sim::kScriptInvulnerable)) return true;
    return !old && std::any_of(u.behaviors.begin(), u.behaviors.end(),
                               [](const sim::BehaviorInstance& b) { return b.invulnerable && !sim::innate_switched_off(b); });
}

bool shown_as(const sim::Unit& u, bool sim::BehaviorInstance::*kind) {
    return std::any_of(u.behaviors.begin(), u.behaviors.end(),
                       [kind](const sim::BehaviorInstance& b) { return b.*kind && !sim::innate_switched_off(b); });
}

int nature_flag(const sim::Unit& u, int k) {
    switch (k) {
        case 10: return (u.attributes & sim::kAttrRobotic) ? 1 : 0;
        case 15: return (u.attributes & sim::kAttrHover) ? 1 : 0;
        case 16: return u.heroic || (u.attributes & sim::kAttrHeroic) ? 1 : 0;
        case 17: return shown_as(u, &sim::BehaviorInstance::summoned) ? 1 : 0;
        case 24: return !u.commandable || shown_as(u, &sim::BehaviorInstance::uncommandable) ? 1 : 0;
        case 41: return shown_as(u, &sim::BehaviorInstance::benign) ? 1 : 0;
        case 42: return shown_as(u, &sim::BehaviorInstance::passive) ? 1 : 0;
        default: return -1;
    }
}

int thing_flag(const sim::Unit& u, int k) {
    switch (k) {
        case 22: return u.destructible ? 1 : 0;
        case 23: return 0;
        case 32: return shown_as(u, &sim::BehaviorInstance::stasis) ? 1 : 0;
        case 37: return u.deals_no_damage ? 1 : 0;
        default: return -1;
    }
}

int uncommandable_flag(const sim::Unit& u, const data::Catalog* cat) {
    if (env_flag("OMC_FILTER_UNCOMMANDABLE_OLD")) return -1;
    return (cat && cat->unit_flag(u.catalog_id, "Uncommandable")) || shown_as(u, &sim::BehaviorInstance::uncommandable) ? 1 : 0;
}

int filter_flag(const sim::Unit& u, int k) {
    static const bool things_old = env_flag("OMC_FILTER_THINGS_OLD");
    if (const int thing = things_old ? -1 : thing_flag(u, k); thing >= 0) return thing;
    static const bool nature_old = env_flag("OMC_FILTER_NATURE_OLD");
    const int nature = nature_old ? -1 : nature_flag(u, k);
    if (nature >= 0) return nature;
    const bool structure = (u.attributes & sim::kAttrStructure) != 0;
    static const bool few_old = env_flag("OMC_FILTER_FEW_OLD");
    if (!few_old) {
        switch (k) {
            case 19: return u.resource_raw ? 1 : 0;
            case 20: return u.resource_left > 0 && !u.resource_raw ? 1 : 0;
            case 25: return u.energy_max.raw() > 0 ? 1 : 0;
            case 26: return u.shields_max.raw() > 0 ? 1 : 0;
            case 27: return u.prevent_defeat ? 1 : 0;
            case 33: return u.constructing ? 1 : 0;
            case 39: return u.energy.raw() > 0 ? 1 : 0;
            case 40: return u.shields.raw() > 0 ? 1 : 0;
            case 43: return u.detector ? 1 : 0;
            default: break;
        }
    }
    switch (k) {
        case 5: case 58: return u.flying ? 1 : 0;
        case 6: return u.flying ? 0 : 1;
        case 7: return (u.attributes & sim::kAttrLight) ? 1 : 0;
        case 8: return (u.attributes & sim::kAttrArmored) ? 1 : 0;
        case 9: return (u.attributes & sim::kAttrBiological) ? 1 : 0;
        case 11: return (u.attributes & sim::kAttrMechanical) ? 1 : 0;
        case 12: return (u.attributes & sim::kAttrPsionic) ? 1 : 0;
        case 13: return (u.attributes & sim::kAttrMassive) ? 1 : 0;
        case 14: return structure ? 1 : 0;
        case 18: return u.is_worker ? 1 : 0;
        case 21: return 0;
        case 29: return u.burrowed ? 1 : 0;
        case 30: return u.cloaked_effective() ? 1 : 0;
        case 34: return u.alive ? 0 : 1;
        case 36: {
            static const bool cargo_old = env_flag("OMC_FILTER_CARGO_OLD");
            return u.hidden || (u.loaded && !cargo_old) ? 1 : 0;
        }
        case 38: return shielded_from_harm(u) ? 1 : 0;
        case 56: return structure ? 0 : 1;
        case 57: return (!structure && !u.flying) ? 1 : 0;
        default: return -1;
    }
}

}

bool passes_filter(const sim::Unit& u, const UnitFilterObj* f, const data::Catalog* cat) {
    if (!f) return true;
    const int uncommandable = ((f->req[0] | f->exc[0]) >> 24) & 1u ? uncommandable_flag(u, cat) : -1;
    for (int k = 0; k < 64; ++k) {
        const bool req = (f->req[k / 32] >> (k % 32)) & 1u, exc = (f->exc[k / 32] >> (k % 32)) & 1u;
        if (!req && !exc) continue;
        const int v = k == 24 && uncommandable >= 0 ? uncommandable : filter_flag(u, k);
        if (v < 0) continue;
        if (req && v == 0) return false;
        if (exc && v == 1) return false;
    }
    return true;
}

}
