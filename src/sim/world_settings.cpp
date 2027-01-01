#include "omc/sim/world.hpp"

namespace omc::sim {

void World::set_unit_allowed(int32_t player, const std::string& unit_id, bool allowed) {
    const std::string key = std::to_string(player) + "|" + unit_id;
    if (allowed) rules_.unit_disallowed.erase(key);
    else rules_.unit_disallowed.insert(key);
}

bool World::unit_allowed(int32_t player, const std::string& unit_id) const {
    if (rules_.unit_disallowed.empty() || restrictions_off(player)) return true;
    return rules_.unit_disallowed.count(std::to_string(player) + "|" + unit_id) == 0;
}

void World::set_restrictions_enabled(int32_t player, bool enabled) {
    if (player < 0 || player > 31) return;
    if (enabled) rules_.restrictions_off_mask &= ~(1u << player);
    else rules_.restrictions_off_mask |= (1u << player);
}

void World::set_charges_paused(int32_t player, bool paused) {
    if (player < 0 || player > 31) return;
    if (paused) rules_.charge_paused_mask |= (1u << player);
    else rules_.charge_paused_mask &= ~(1u << player);
}

void World::set_cooldowns_paused(int32_t player, bool paused) {
    if (player < 0 || player > 31) return;
    if (paused) rules_.cooldown_paused_mask |= (1u << player);
    else rules_.cooldown_paused_mask &= ~(1u << player);
}

void World::set_supply_ceiling(int32_t p, Fixed ceiling) {
    if (p < 0) return;
    if (supply_ceiling_.size() <= std::size_t(p)) supply_ceiling_.resize(std::size_t(p) + 1, Fixed::from_int(200));
    supply_ceiling_[std::size_t(p)] = ceiling;
}

void World::set_stance(int32_t a, int32_t b, Stance st) {
    if (a < 0 || b < 0 || a >= 16 || b >= 16) return;
    stance_[std::size_t(a) * 16 + std::size_t(b)] = st;
    stance_any_ = true;
}

void World::set_spawn_offsets(int32_t proto, std::vector<std::pair<Fixed, Fixed>> offsets) {
    if (proto < 0) return;
    if (int32_t(effect_state_.spawn_offsets.size()) <= proto) effect_state_.spawn_offsets.resize(std::size_t(proto) + 1);
    effect_state_.spawn_offsets[std::size_t(proto)] = std::move(offsets);
}

void World::set_larva_egg_proto(int32_t proto) {
    egg_proto_ = (proto >= 0 && proto < int32_t(spawn_protos_.size())) ? proto : -1;
    rules_.larva_egg_morph = egg_proto_ >= 0;
}

void World::register_interceptor_external(const std::string& catalog_id, std::vector<Fixed> angles) {
    auto it = production_.interceptor_arm_reg.find(catalog_id);
    if (it != production_.interceptor_arm_reg.end()) it->second.ext_angles = std::move(angles);
}

void World::remove_script_revealer(int id) {
    if (id < 0 || std::size_t(id) >= map_.script_revealers.size()) return;
    map_.script_revealers[std::size_t(id)].removed = true;
    map_.script_revealers[std::size_t(id)].cells.clear();
}

void World::set_leash(bool on, Fixed radius, Fixed reset) {
    rules_.leash = on;
    rules_.leash_radius = radius;
    rules_.leash_reset = reset;
}

void World::set_call_for_help(Fixed radius, Fixed period) {
    rules_.help_radius = radius;
    rules_.help_period = period;
}

void World::register_watchtower(uint32_t tower_id, Fixed capture_radius, bool same_cliff, bool skip_uncommandable) {
    map_.watchtowers.push_back(Watchtower{tower_id, sq(capture_radius), -1, same_cliff, skip_uncommandable});
}

void World::set_wall_rules(bool corner, bool fit) {
    rules_.wall_corner = corner;
    rules_.wall_fit = fit;
}

}
