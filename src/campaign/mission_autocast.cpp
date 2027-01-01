#include <cstdlib>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/rules/repair_ability.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

namespace {

constexpr std::int64_t kRepairScanTicks = 4;

bool waits_for_repair(const sim::Unit& u) {
    const sim::OrderType order = u.orders.empty() ? sim::OrderType::Idle : u.orders.front().type;
    return (order == sim::OrderType::Idle || order == sim::OrderType::AttackMove || order == sim::OrderType::Patrol) && !u.constructing &&
           u.construct_target == sim::kNoTarget && u.mine_cd.raw() <= 0;
}

}

MissionScript::RepairScan MissionScript::scan_repair(std::uint32_t id, const Autocast& ac) {
    static const bool kOld = std::getenv("OMC_SCRIPT_REPAIR_AUTOCAST_OLD") != nullptr;
    const data::Catalog::Entry* e = cat_->find("CAbil", ac.ability);
    if (kOld || !e || (e->tag != "CAbilRepair" && !app::is_repair_ability(*cat_, ac.ability))) return RepairScan::Other;
    if (card_autocast_ && card_autocast_(id, ac.ability, true)) return RepairScan::OnCard;
    const sim::Unit& u = world_.units()[id];
    if (rt_.vm().now() % kRepairScanTicks != 0 || u.hidden || u.loaded || !waits_for_repair(u)) return RepairScan::Done;
    const sim::Fixed range = sim::Fixed::from_double(ac.range) + u.radius;
    std::uint32_t best = sim::kNoTarget;
    sim::Fixed nearest;
    for (const sim::Unit& o : world_.units()) {
        if (o.loaded || o.hidden || !world_.repair_target_ok(id, o.id) || world_.is_invulnerable(o)) continue;
        if ((o.attributes & ac.req_attr) != ac.req_attr || (o.attributes & ac.exc_attr) != 0) continue;
        const std::uint8_t plane = o.flying ? 2 : 1;
        if ((ac.req_plane != 0 && (ac.req_plane & plane) == 0) || (ac.exc_plane & plane) != 0) continue;
        const sim::Fixed dx = o.x - u.x, dy = o.y - u.y, reach = range + o.radius;
        const sim::Fixed d2 = dx * dx + dy * dy;
        if (d2 > reach * reach || (best != sim::kNoTarget && d2 >= nearest)) continue;
        best = o.id;
        nearest = d2;
    }
    if (best == sim::kNoTarget) return RepairScan::Done;
    const std::vector<sim::Order> before = u.orders;
    sim::Order repair;
    repair.type = sim::OrderType::Repair;
    repair.target = best;
    if (!world_.issue(id, repair, false, true, true)) return RepairScan::Done;
    for (const sim::Order& o : before) world_.issue(id, o, true, true, true);
    ++wstats_.autocasts_fired;
    rt_.log("autocast_fired", ac.ability);
    return RepairScan::Done;
}

}
