#include "omc/campaign/unit_thinking.hpp"

#include <cstdlib>

namespace omc::campaign {

namespace {

constexpr std::int64_t kThinkTicks = 16;
constexpr int kBeyondSight = 2;

bool can_think(const sim::World& world, const sim::Unit& u) {
    if (!u.alive || u.hidden || u.loaded || u.script_paused || u.constructing || u.burrowed || u.catalog_id.empty()) return false;
    if (!u.orders.empty() && u.orders.front().type == sim::OrderType::Cast) return false;
    return !world.is_channelling(u.id) && !world.is_morphing(u.id);
}

std::vector<std::uint32_t> seen_near(const sim::World& world, const sim::Unit& u) {
    std::vector<std::uint32_t> out;
    const sim::Fixed reach = u.sight + sim::Fixed::from_int(kBeyondSight);
    for (const sim::Unit& o : world.units()) {
        if (!o.alive || o.hidden || o.loaded || o.id == u.id) continue;
        const sim::Fixed dx = o.x - u.x, dy = o.y - u.y;
        if (dx > reach || -dx > reach || dy > reach || -dy > reach || dx * dx + dy * dy > reach * reach) continue;
        if (!world.are_allied(o.player, u.player) &&
            (!world.visible_to(u.player, o) || ((o.burrowed || o.cloaked_effective()) && !world.revealed_to(u.player, o.id))))
            continue;
        out.push_back(o.id);
    }
    return out;
}

void keep_orders(sim::World& world, std::uint32_t id, const std::vector<sim::Order>& before) {
    std::vector<sim::Order>& now = world.unit(id).orders;
    if (now.size() != 1 || now.front().type != sim::OrderType::Cast) return;
    for (const sim::Order& o : before)
        if (o.type != sim::OrderType::Cast) now.push_back(o);
}

}

bool UnitThinking::off() {
    static const bool old = std::getenv("OMC_UNIT_THINKING_OLD") != nullptr;
    return old;
}

bool UnitThinking::in_thought() const {
    static const bool old = std::getenv("OMC_THOUGHT_LOG_OLD") != nullptr;
    return in_thought_ && !old;
}

void UnitThinking::step(sim::World& world, const data::Catalog& cat, std::int64_t now, const Ways& ways) const {
    if (off()) return;
    const std::size_t count = world.units().size();
    for (std::size_t k = std::size_t(((-now) % kThinkTicks + kThinkTicks) % kThinkTicks); k < count; k += std::size_t(kThinkTicks)) {
        const std::uint32_t id = std::uint32_t(k);
        const sim::Unit& u = world.units()[k];
        if (!can_think(world, u) || !ways.ours(u)) continue;
        const std::string* written = ways.written(u);
        const std::string name = written ? *written : cat.scalar("CUnit", u.catalog_id, kThinkField).value_or("");
        if (name.empty()) continue;
        in_thought_ = true;
        const bool called = written && ways.call(name, id, seen_near(world, u));
        in_thought_ = false;
        if (called) continue;
        Cast c;
        if (!chooser_ || !chooser_(id, c)) continue;
        const std::vector<sim::Order> before = world.units()[k].orders;
        if (ways.cast(id, c)) keep_orders(world, id, before);
    }
}

}
