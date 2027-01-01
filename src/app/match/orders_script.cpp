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
    const PlayerView view(ctx_, u.player);
    const data::Catalog::Entry* e = cat_->find("CAbil", abil);
    if (!e || ability_off(id, abil)) return false;
    if (script_order_ruled_out(id, abil, e->tag, cmd)) return false;
    if (!script_order_classes_old())
        if (const std::optional<bool> done = script_class_order(id, abil, e->tag, cmd, target, has_point, px, py,
            queued)) return *done;
    if (e->tag == "CAbilMorph") return script_morph_order(id, abil, queued);
    const ScriptOrders::ScriptCommand order{id, abil, e->tag, cmd, target, has_point, px, py, queued,
                                            script_order_classes_old(), script_order_rules_old()};
    if (const auto done = script_orders_.toggle_cloak(ctx_, order_rules_, order)) return *done;
    if (const auto done = script_orders_.toggle_behavior(ctx_, order_rules_, order)) return *done;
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
    const bool cast = ScriptOrders::cast(ctx_, order).value_or(false);
    if (cast && cmd != 1 && cast_policy_) {
        const bool own = ability_target_mode(*cat_, abil) == AbilTargetMode::Instant;
        if (!own && has_point && target >= world_.units().size()) cast_policy_->announce_point(id, abil, px, py);
        else cast_policy_->announce(world_, id, abil, own ? id : target);
    }
    return cast;
}

bool MeleeGame::script_morph_order(std::uint32_t id, const std::string& abil, bool queued) {
    static const bool kQueuedOld = std::getenv("OMC_SCRIPT_QUEUED_MORPH_OLD") != nullptr;
    const sim::Unit& u = world_.units()[id];
    if (!kQueuedOld && (world_.is_burrowing(id) || (queued && !u.orders.empty()))) {
        sim::Order later;
        later.type = sim::OrderType::Deferred;
        later.ability = world_.intern_deferred("scriptmorph:" + abil);
        return world_.issue(id, later, queued, true, true);
    }
    const std::string variant = cat_->burrowed_variant(u.catalog_id);
    if (abil == cat_->burrow_ability(u.catalog_id)) return human_burrow(id, true);
    if (abil == cat_->unburrow_ability(u.catalog_id) || (!variant.empty() && abil == cat_->unburrow_ability(variant)))
        return human_burrow(id, false);
    static const bool kRestOld = std::getenv("OMC_SCRIPT_MORPH_REST_OLD") != nullptr;
    const std::int32_t prev = order_rules_.morph_as_player;
    order_rules_.morph_as_player = u.player < 0 ? kNeutralMorphCaster : u.player;
    std::vector<sim::Order> before;
    if (!kRestOld) before.swap(world_.unit(id).orders);
    const bool ok = human_morph(id, abil);
    if (!kRestOld && !ok) world_.unit(id).orders = std::move(before);
    if (!kRestOld && ok && world_.is_morphing(id)) world_.unit(id).morph_keep_orders = true;
    order_rules_.morph_as_player = prev;
    return ok;
}

bool MeleeGame::script_card_autocast(std::uint32_t unit, const std::string& abil, bool on) {
    static const bool kOld = std::getenv("OMC_SCRIPT_REPAIR_AUTOCAST_OLD") != nullptr;
    if (kOld || !cast_policy_ || unit >= world_.units().size()) return false;
    const std::int32_t owner = world_.units()[unit].player;
    if (!ctx_.match.is_human(owner) && (!ctx_.match.autocasts(owner) || (on && is_repair_ability(*cat_, abil)))) return false;
    cast_policy_->set_autocast(unit, abil, on);
    return true;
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
