#include "omc/ai/melee_ai.hpp"


#include "omc/ai/scout.hpp"
#include "omc/sim/world.hpp"

namespace omc::ai {

using sim::Fixed;
using sim::Order;
using sim::OrderType;
using sim::Unit;

void MeleeAI::run_scout(sim::World& w) {
    if (cfg_.num_scouts <= 0 || scout_done_) return;
    const std::size_t U = w.units().size();
    if (scout_ != sim::kNoTarget && (scout_ >= U || !w.unit(scout_).alive)) {
        scout_done_ = true;
        scout_ = sim::kNoTarget;
        return;
    }
    if (scout_ == sim::kNoTarget) {
        for (uint32_t id = 0; id < U; ++id) {
            const Unit& u = w.unit(id);
            if (u.alive && u.player == player_ && u.is_worker) { scout_ = id; break; }
        }
        if (scout_ == sim::kNoTarget) return;
        const Unit& sc = w.unit(scout_);
        Fixed lx = cfg_.enemy_x, ly = cfg_.enemy_y;
        {
            const Fixed dx = sc.x - cfg_.enemy_x, dy = sc.y - cfg_.enemy_y;
            const Fixed d = sim::isqrt(dx * dx + dy * dy);
            if (d.raw() > 0) {
                lx = cfg_.enemy_x + dx * Fixed::from_int(6) / d;
                ly = cfg_.enemy_y + dy * Fixed::from_int(6) / d;
            }
        }
        w.issue(scout_, Order{OrderType::Move, lx, ly, sim::kNoTarget});
        scout_at_start_ = true;
        {
            const Fixed dx = lx - sc.x, dy = ly - sc.y;
            const Fixed d = sim::isqrt(dx * dx + dy * dy);
            const int walk_ticks = sc.speed.raw() > 0 ? int((d / sc.speed).to_double() * sim::World::kTicksPerSecond) : 0;
            scout_leg_deadline_ = w.tick() + 2 * walk_ticks + 2 * sim::World::kTicksPerSecond;
        }
        return;
    }
    const Unit& s = w.unit(scout_);
    bool seen = false;
    if (scout_at_start_ && !s.orders.empty()) {
        const Fixed sight = s.sight.raw() > 0 ? s.sight : Fixed::from_int(8);
        const Fixed dx = cfg_.enemy_x - s.x, dy = cfg_.enemy_y - s.y;
        seen = dx * dx + dy * dy <= sight * sight;
    }
    bool stalled = false;
    if (!s.orders.empty()) {
        const Fixed dx = s.orders.front().tx - s.x, dy = s.orders.front().ty - s.y;
        const Fixed d2 = dx * dx + dy * dy;
        if (scout_best_d2_.raw() < 0 || d2 < scout_best_d2_) {
            scout_best_d2_ = d2;
            scout_no_progress_ = 0;
        } else if (++scout_no_progress_ >= 8) {
            stalled = true;
        }
        if (w.tick() >= scout_leg_deadline_) stalled = true;
    }
    if (!s.orders.empty() && !stalled && !seen) return;
    if (stalled || seen) w.stop(scout_);
    scout_best_d2_ = Fixed::from_int(-1);
    scout_no_progress_ = 0;
    if (s.is_worker || !has_bounds_) {
        scout_done_ = true;
        scout_ = sim::kNoTarget;
        return;
    }
    vision_.compute(w, player_, Fixed::from_int(10), Fixed::from_int(2), bounds_,
                    w.placement().configured() ? &w.placement() : nullptr);
    Fixed tx, ty;
    if (scout_target(vision_, bounds_, Fixed::from_int(2), s.x, s.y, tx, ty)) {
        const Fixed dx = tx - s.x, dy = ty - s.y;
        const Fixed d = sim::isqrt(dx * dx + dy * dy);
        const int walk_ticks = s.speed.raw() > 0 ? int((d / s.speed).to_double() * sim::World::kTicksPerSecond) : 0;
        scout_leg_deadline_ = w.tick() + 2 * walk_ticks + 2 * sim::World::kTicksPerSecond;
        w.issue(scout_, Order{OrderType::Move, tx, ty, sim::kNoTarget});
    } else {
        scout_done_ = true;
        scout_ = sim::kNoTarget;
    }
}

}
