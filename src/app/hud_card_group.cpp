#include "omc/app/melee_commands.hpp"
#include "omc/app/melee_game.hpp"

#include <cstdlib>

namespace omc::app {

static bool group_card_old() {
    static const bool v = std::getenv("OMC_GROUP_CARD_OLD") != nullptr;
    return v;
}

std::uint32_t MeleeGame::group_train_taker(std::uint32_t lead, const std::string& ability, const std::string& unit) const {
    if (group_card_old() || !cat_ || !card_unit_allowed(unit)) return sim::kNoTarget;
    for (const std::uint32_t id : producers_by_queue(lead))
        if (!morph_blocks_queue(id) && !unpowered_offer_blocked(id, ability) &&
            order_rules_.production.can_produce(*cat_, ability, unit, human_tech_state(id)))
            return id;
    return sim::kNoTarget;
}

std::uint32_t MeleeGame::group_warp_taker(std::uint32_t lead, const std::string& ability, const std::string& unit) const {
    if (group_card_old() || !cat_ || !card_unit_allowed(unit)) return sim::kNoTarget;
    for (const std::uint32_t id : producers_by_queue(lead))
        if (world_.warp_ready(id) && !unpowered_offer_blocked(id, ability) &&
            order_rules_.production.can_produce(*cat_, ability, unit, human_tech_state(id)))
            return id;
    return sim::kNoTarget;
}

std::uint32_t MeleeGame::armed_warp_gate() const {
    if (group_card_old() || !cat_ || armed_.warp_gate >= world_.units().size() || world_.warp_ready(armed_.warp_gate))
        return armed_.warp_gate;
    for (const data::Catalog::TrainProduct& wp : cat_->unit_warp_products(world_.units()[armed_.warp_gate].catalog_id))
        if (wp.unit == armed_.warp_unit) {
            const std::uint32_t id = group_warp_taker(armed_.warp_gate, wp.ability, wp.unit);
            return id == sim::kNoTarget ? armed_.warp_gate : id;
        }
    return armed_.warp_gate;
}

bool MeleeGame::research_unpowered(std::uint32_t id, const std::string& ability) const {
    return !group_card_old() && unpowered_offer_blocked(id, ability);
}

bool MeleeGame::group_research_open(std::uint32_t lead, const std::string& ability) const {
    if (group_card_old() || !cat_) return false;
    const data::Catalog::Entry* e = cat_->find("CAbil", ability);
    if (!e || e->tag != "CAbilResearch") return false;
    for (const std::uint32_t id : producers_by_queue(lead))
        if (!world_.research_disabled(world_.units()[id]) && !unpowered_offer_blocked(id, ability)) return true;
    return false;
}

bool MeleeGame::refuse_supply(const std::string& unit, int count) {
    static const bool kOld = std::getenv("OMC_CARD_SUPPLY_REFUSAL_OLD") != nullptr;
    if (kOld || card_refusal_old() || !cat_ || cfg_.human_player < 0) return false;
    if (world_.supply_room(cfg_.human_player, make_unit(*cat_, unit, cfg_.human_player).supply_uses, squad_supply(count))) return false;
    world_.report_error(cfg_.human_player, sim::CmdError::NotEnoughFood);
    return true;
}

}
