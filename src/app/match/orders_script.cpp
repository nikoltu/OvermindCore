#include "match_internal.hpp"

namespace omc::app {

bool MeleeGame::script_ability_order(std::uint32_t id, const std::string& abil, int cmd, std::uint32_t target,
                                     bool has_point, sim::Fixed px, sim::Fixed py, bool queued) {
    if (!cat_ || abil.empty() || id >= world_.units().size()) return false;
    struct Depth {
        int& d;
        explicit Depth(int& v) : d(v) { ++d; }
        ~Depth() { --d; }
    } depth(script_orders_.depth);
    const sim::Unit& u = world_.units()[id];
    if (!u.alive) return false;
    const data::Catalog::Entry* e = cat_->find("CAbil", abil);
    if (!e || ability_off(id, abil)) return false;
    if (script_order_ruled_out(id, abil, e->tag, cmd)) return false;
    if (!script_order_classes_old())
        if (const std::optional<bool> done = script_class_order(id, abil, e->tag, cmd, target, has_point, px, py,
            queued)) return *done;
    if (e->tag == "CAbilMorph") return script_morph_order(id, abil);
    const ScriptOrders::ScriptCommand order{id, abil, e->tag, cmd, target, has_point, px, py, queued,
                                            script_order_classes_old(), script_order_rules_old()};
    if (const auto done = script_orders_.toggle_cloak(ctx_, order)) return *done;
    if (const auto done = script_orders_.toggle_behavior(ctx_, order)) return *done;
    if (const auto done = ScriptOrders::repair(ctx_, order)) return *done;
    if (const auto done = ScriptOrders::fill_hangar(ctx_, order)) return *done;
    if (const auto done = ScriptOrders::land(ctx_, camera_, order)) return *done;
    if (const auto done = script_root_order(order)) return *done;
    if (const auto done = ScriptOrders::train(ctx_, order_rules_, order)) return *done;
    if (const auto done = ScriptOrders::warp_in(ctx_, order)) return *done;
    if (const auto done = ScriptOrders::load(ctx_, order)) return *done;
    if (const auto done = ScriptOrders::cancel_queue(ctx_, order)) return *done;
    if (const auto done = script_orders_.build(ctx_, order_rules_, order)) return *done;
    if (const auto done = ScriptOrders::harvest(ctx_, order)) return *done;
    return ScriptOrders::cast(ctx_, order).value_or(false);
}

bool MeleeGame::script_morph_order(std::uint32_t id, const std::string& abil) {
    const sim::Unit& u = world_.units()[id];
    const std::string variant = cat_->burrowed_variant(u.catalog_id);
    if (abil == cat_->burrow_ability(u.catalog_id)) return human_burrow(id, true);
    if (abil == cat_->unburrow_ability(u.catalog_id) || (!variant.empty() && abil == cat_->unburrow_ability(variant)))
        return human_burrow(id, false);
    const std::int32_t prev = order_rules_.morph_as_player;
    order_rules_.morph_as_player = u.player < 0 ? kNeutralMorphCaster : u.player;
    const bool ok = human_morph(id, abil);
    order_rules_.morph_as_player = prev;
    return ok;
}

std::optional<bool> MeleeGame::script_root_order(const ScriptOrders::ScriptCommand& order) {
    static const bool kScriptRootOld = std::getenv("OMC_SCRIPT_ROOT_OLD") != nullptr;
    const sim::Unit& u = world_.units()[order.unit];
    if (order.tag != "CAbilMorphPlacement" || kScriptRootOld || !order.has_point || u.flying || u.player < 0)
        return std::nullopt;
    bool carries = false;
    for (const std::string& ab : cat_->array_links("CUnit", u.catalog_id, "AbilArray"))
        if (ab == order.abil) carries = true;
    if (!carries || u.constructing || world_.is_morphing(order.unit)) return false;
    sim::Fixed x = order.x, y = order.y;
    if (!OrderRules::root_site(ctx_, camera_, u.player, order.abil, order.unit, x, y)) return false;
    if (!world_.issue(order.unit, sim::Order{sim::OrderType::Move, x, y, sim::kNoTarget}, false, true, true))
        return false;
    begin_root_walk(order.unit, order.abil, x, y);
    return true;
}

}
