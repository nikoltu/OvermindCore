#include "omc/ai/melee_ai.hpp"

#include <algorithm>
#include <cstdlib>
#include <vector>

#include "omc/ai/defense.hpp"
#include "omc/sim/world.hpp"

namespace omc::ai {

using sim::Fixed;
using sim::Order;
using sim::OrderType;
using sim::Unit;

int32_t MeleeAI::target_player(const sim::World& w, bool* several) const {
    int32_t best_player = -1, first = -1;
    std::int64_t best = -1;
    if (several) *several = false;
    for (const Unit& u : w.units()) {
        if (!u.alive || u.player < 0 || u.player == player_) continue;
        if (w.are_allied(u.player, player_) || w.player(u.player).defeated) continue;
        if (first < 0) first = u.player;
        else if (several && u.player != first) *several = true;
        const std::int64_t dx = std::int64_t(u.x.raw()) - cfg_.enemy_x.raw(), dy = std::int64_t(u.y.raw()) - cfg_.enemy_y.raw();
        const std::int64_t d2 = dx * dx + dy * dy;
        if (best < 0 || d2 < best) {
            best = d2;
            best_player = u.player;
        }
    }
    return best_player;
}

bool MeleeAI::enemy_target(const sim::World& w, Fixed& tx, Fixed& ty) const {
    Fixed sx, sy;
    int n = 0;
    bool several = false;
    const int32_t foe = cfg_.match_players > 2 ? target_player(w, &several) : -1;
    for (const Unit& u : w.units()) {
        if (!u.alive || u.player < 0 || u.player == player_) continue;
        if (w.are_allied(u.player, player_) || w.player(u.player).defeated || (several && u.player != foe)) continue;
        sx = sx + u.x;
        sy = sy + u.y;
        ++n;
    }
    if (n == 0) return false;
    Fixed inv = Fixed::from_int(n);
    tx = sx / inv;
    ty = sy / inv;
    return true;
}

bool MeleeAI::wave_target(const sim::World& w, const std::vector<uint32_t>& army, Fixed& tx, Fixed& ty) {
    Fixed mx, my;
    if (!enemy_target(w, mx, my)) return false;
    bool several = false;
    const int32_t foe = cfg_.match_players > 2 ? target_player(w, &several) : -1;
    bool anywhere[2] = {false, false};
    std::vector<int32_t> regions[2];
    for (uint32_t id : army) {
        const Unit& u = w.units()[id];
        const int32_t r = u.flying || u.walks_cliffs || u.can_jump ? -1 : region_at(w, u.x, u.y);
        for (int plane = 0; plane < 2; ++plane) {
            if (!can_hit(u, plane != 0)) continue;
            if (r < 0) anywhere[plane] = true;
            else if (std::find(regions[plane].begin(), regions[plane].end(), r) == regions[plane].end()) regions[plane].push_back(r);
        }
    }
    bool found = false, found_key = false;
    std::int64_t best = 0;
    for (const Unit& e : w.units()) {
        if (!e.alive || aboard(e) || e.player < 0 || w.are_allied(e.player, player_) || w.player(e.player).defeated) continue;
        if (several && e.player != foe) continue;
        const bool key = w.defeat_rule_authored() ? e.prevent_defeat : e.speed.raw() == 0;
        if (found_key && !key) continue;
        const std::int64_t dx = std::int64_t(e.x.raw()) - mx.raw(), dy = std::int64_t(e.y.raw()) - my.raw();
        const std::int64_t d2 = dx * dx + dy * dy;
        if (found && found_key == key && d2 >= best) continue;
        const int plane = e.flying ? 1 : 0;
        if (!anywhere[plane]) {
            if (regions[plane].empty()) continue;
            const int32_t r = region_at(w, e.x, e.y);
            if (r >= 0 && std::find(regions[plane].begin(), regions[plane].end(), r) == regions[plane].end()) continue;
        }
        found = true;
        found_key = key;
        best = d2;
        tx = e.x;
        ty = e.y;
    }
    return found;
}

void MeleeAI::run_army(sim::World& w) {
    const int count = army_size(w);
    int desired = cfg_.army_threshold;
    int launch_at = cfg_.army_threshold;
    if (!cfg_.wave_phases.empty()) {
        const MeleeConfig::WavePhase& ph = cfg_.wave_phases[std::min(wave_phase_, cfg_.wave_phases.size() - 1)];
        desired = ph.desired_army;
        if (wave_phase_start_tick_ < 0) wave_phase_start_tick_ = w.tick();
        const bool elapsed = w.tick() - wave_phase_start_tick_ >= ph.attack_duration_s * sim::World::kTicksPerSecond;
        launch_at = elapsed ? std::max(1, desired / 2) : desired;
        const int since_combat = w.tick() - w.player(player_).last_combat_tick;
        if (count > 0 && since_combat >= (600 - 2 * count) * sim::World::kTicksPerSecond) launch_at = std::min(launch_at, count);
    }
    if (!attacking_ && count >= launch_at) {
        int32_t enemy = cfg_.match_players > 2 ? target_player(w) : -1;
        if (cfg_.match_players <= 2) {
            for (const Unit& u : w.units())
                if (u.alive && u.player >= 0 && u.player != player_ && !w.are_allied(u.player, player_) &&
                    !w.player(u.player).defeated) {
                    enemy = u.player;
                    break;
                }
        }
        const std::int64_t mine = army_power_raw(w, player_);
        const std::int64_t theirs = enemy >= 0 ? army_power_raw(w, enemy) : 0;
        if (should_engage_raw(mine, theirs, cfg_.attack_caution)) {
            attacking_ = true;
            launched_desired_ = desired;
            if (!cfg_.wave_phases.empty()) {
                if (wave_phase_ + 1 < cfg_.wave_phases.size()) ++wave_phase_;
                wave_phase_start_tick_ = w.tick();
            }
        }
    } else if (attacking_ && count < std::max(1, (launched_desired_ > 0 ? launched_desired_ : desired) / 2)) {
        attacking_ = false;
    }

    if (hunt_) {
        if (w.tick() - hunt_scan_tick_ >= sim::World::kTicksPerSecond) {
            hunt_scan_tick_ = w.tick();
            run_hunt_scan(w);
        }
        int32_t foe = cfg_.match_players > 2 ? target_player(w) : -1;
        if (cfg_.match_players <= 2)
            for (const Unit& u : w.units())
                if (u.alive && u.player >= 0 && u.player != player_ && !w.are_allied(u.player, player_) &&
                    !w.player(u.player).defeated) {
                    foe = u.player;
                    break;
                }
        static const bool kWorkersOld = std::getenv("OMC_AI_HUNT_WORKERS_OLD") != nullptr;
        PowerScope soldiers;
        soldiers.workers = kWorkersOld;
        const std::int64_t mine = army_power_raw(w, player_, soldiers);
        const std::int64_t theirs = foe >= 0 ? army_power_raw(w, foe, soldiers) : 0;
        const std::int64_t triple = power_wrap_old() ? std::int64_t(std::int32_t(std::uint32_t(theirs * 3))) : theirs * 3;
        const bool committed = attacking_ || w.supply_used(player_) >= Fixed::from_int(150);
        hunting_ = committed && count > 0 && foe >= 0 && mine > 0 &&
                   (triple <= mine || (hunting_ && gather_.busy() && theirs <= mine / 2));
        if (hunting_) {
            std::vector<uint32_t> army;
            for (const Unit& u : w.units())
                if (is_army(u) && !evicting(u)) army.push_back(u.id);
            run_hunt(w, army);
            return;
        }
    }

    Fixed tx = cfg_.enemy_x, ty = cfg_.enemy_y;
    if (!enemy_target(w, tx, ty)) {
        tx = cfg_.enemy_x;
        ty = cfg_.enemy_y;
    }
    static const bool kWaveMeanOld = std::getenv("OMC_AI_WAVE_MEAN_OLD") != nullptr;
    if (attacking_ && !kWaveMeanOld) {
        std::vector<uint32_t> wave;
        for (const Unit& u : w.units())
            if (is_army(u)) wave.push_back(u.id);
        wave_target(w, wave, tx, ty);
    }

    auto needs = [](const Unit& u, OrderType want) {
        return u.orders.empty() || u.orders.front().type != want;
    };

    if (cfg_.smart_combat && attacking_) {
        combat_.retreat_hp_frac = cfg_.flee_damage ? Fixed::from_ratio(1, 3) : Fixed();
        std::vector<uint32_t> army;
        for (const Unit& u : w.units())
            if (is_army(u) && !evicting(u)) army.push_back(u.id);

        Fixed adv_x = tx, adv_y = ty;
        static const bool kHiddenOld = std::getenv("OMC_AI_HIDDEN_FOE_OLD") != nullptr;
        uint32_t threat_enemy = sim::kNoTarget;
        const uint32_t base = kHiddenOld ? threatened_base(w, player_, cfg_.defense_radius, threat_enemy)
                                         : intruder_at_base(w, player_, cfg_.defense_radius, army);
        if (base != sim::kNoTarget) {
            adv_x = w.unit(base).x;
            adv_y = w.unit(base).y;
        }

        if (combat_.command(w, army, player_, cfg_.rally_x, cfg_.rally_y) ==
            CombatController::Stance::Idle) {
            for (uint32_t id : army)
                if (needs(w.unit(id), OrderType::AttackMove))
                    w.issue(id, Order{OrderType::AttackMove, adv_x, adv_y, sim::kNoTarget});
        }
        return;
    }

    for (const Unit& u : w.units()) {
        if (!is_army(u) || evicting(u)) continue;
        const uint32_t id = u.id;
        if (attacking_) {
            if (needs(u, OrderType::AttackMove))
                w.issue(id, Order{OrderType::AttackMove, tx, ty, sim::kNoTarget});
            continue;
        }
        Fixed dx = cfg_.rally_x - u.x, dy = cfg_.rally_y - u.y;
        Fixed d2 = dx * dx + dy * dy;
        Fixed arrive = u.radius + Fixed::from_int(1);
        if (d2 <= arrive * arrive) {
            static const bool kRallyHoldOld = std::getenv("OMC_AI_RALLY_HOLD_OLD") != nullptr;
            if (kRallyHoldOld) {
                if (needs(u, OrderType::HoldPosition))
                    w.issue(id, Order{OrderType::HoldPosition, Fixed(), Fixed(),
                                      sim::kNoTarget});
            } else if (!u.orders.empty()) {
                w.stop(id);
            }
        } else if (needs(u, OrderType::Move)) {
            w.issue(id, Order{OrderType::Move, cfg_.rally_x, cfg_.rally_y,
                              sim::kNoTarget});
        }
    }
}

}
