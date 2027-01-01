#include <algorithm>
#include <cstdlib>

#include "omc/sim/rule_access.hpp"
#include "omc/sim/script_access.hpp"

namespace omc::sim {

void ScriptAccess::change_owner(World& world, Unit& u, std::int32_t to, bool take_upgrades) {
    static const bool kOld = std::getenv("OMC_OWNER_UPGRADES_OLD") != nullptr;
    static const bool kSelectionOld = std::getenv("OMC_OWNER_SELECTION_OLD") != nullptr;
    static const bool everywhere = std::getenv("OMC_OWNER_SELECTION_MELEE_OLD") != nullptr;
    if (!kSelectionOld && (world.events_.event_tap || everywhere) && to != u.player && u.player >= 0 && world.events_.selection_handoffs.size() < 4096)
        world.events_.selection_handoffs.push_back({u.id, kNoTarget, true, u.player});
    if (kOld || to == u.player) {
        u.player = to;
        return;
    }
    if (!u.upgrades_named) {
        const std::vector<std::string>& had = world.researched(u.player);
        u.upgrades_held.assign(had.begin(), had.begin() + std::ptrdiff_t(RuleAccess::upgrades_below(world, u.player, u.upgrades_folded)));
        u.upgrades_named = true;
    }
    u.player = to;
    u.upgrades_folded = take_upgrades ? 0 : RuleAccess::upgrade_level(world, to);
    if (take_upgrades && world.rules_.unit_refold) world.rules_.unit_refold(u);
}

}
