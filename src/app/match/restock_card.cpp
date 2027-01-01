#include "match_internal.hpp"
#include "omc/rules/command_gate.hpp"

namespace omc::app {

void MeleeGame::wire_restocks() {
    RestockGates gates;
    gates.allowed = [this](std::uint32_t id, const std::string& abil, const std::string& command) {
        return rules::command_allowed(world_, world_.units()[id].player, abil, command) && script_command_open(id, abil, command);
    };
    gates.autocast = [this](std::uint32_t id, const std::string& abil, bool on) {
        return cast_policy_ ? cast_policy_->autocast_on(id, abil, on) : on;
    };
    enable_restocks(world_, *cat_, std::move(gates));
}

int MeleeGame::restock_selection(const std::string& abil_id) {
    int begun = 0;
    for (const std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (u.alive && u.player == cfg_.human_player && world_.restock(id, abil_id)) ++begun;
    }
    return begun;
}

void MeleeGame::mark_restocks(std::uint32_t lead, std::vector<AbilityCardEntry>& entries) const {
    if (lead >= world_.units().size()) return;
    for (AbilityCardEntry& e : entries) {
        const std::uint32_t tag = behavior_id_hash(e.ability);
        if (const float left = float(world_.restock_left(lead, tag).to_double()); left > e.cooldown) e.cooldown = left;
        if (const sim::UnitCharge* c = world_.unit_charge(tag); c && c->spec.max > 1) e.charges = world_.unit_charge_count(lead, tag);
    }
}

void MeleeGame::mark_spent(std::vector<AbilityCardEntry>& entries) const {
    static const bool kOld = std::getenv("OMC_SPENT_CHARGE_CARD_OLD") != nullptr;
    if (kOld || !cast_policy_ || !cat_) return;
    for (AbilityCardEntry& e : entries) {
        if (e.command == "Cancel" || e.ability.empty()) continue;
        bool empty = false, ready = false;
        for (const std::uint32_t id : selection_) {
            if (id >= world_.units().size() || !world_.units()[id].alive) continue;
            if (!cat_->unit_carries_ability(world_.units()[id].catalog_id, e.ability)) continue;
            if (cast_policy_->autocast_charged(world_, id, e.ability)) ready = true;
            else empty = true;
        }
        e.spent = empty && !ready;
    }
}

}
