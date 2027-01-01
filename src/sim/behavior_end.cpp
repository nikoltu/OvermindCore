#include "omc/sim/script_access.hpp"
#include "omc/sim/world.hpp"

#include <cstdlib>

namespace omc::sim {

bool World::behavior_end_old() {
    static const bool kOld = std::getenv("OMC_BEHAVIOR_END_OLD") != nullptr;
    return kOld;
}

void World::set_down(Unit& u) {
    static const bool kOld = std::getenv("OMC_LIFT_NATURAL_FLYER_OLD") != nullptr;
    if (!u.lift_raised && !kOld) return;
    u.lift_raised = false;
    u.flying = false;
    u.air_expand = 0;
}

bool World::other_lift(const Unit& u, const BehaviorInstance* but) {
    for (const BehaviorInstance& o : u.behaviors)
        if (&o != but && o.lift && (o.permanent || o.timer.raw() > 0)) return true;
    return false;
}

bool World::carry_lift(Unit& to, const LiftPose& p) {
    if (!to.alive || !other_lift(to, nullptr)) return false;
    to.lift_h = p.h;
    to.lift_up = p.up;
    to.lift_down = p.down;
    to.lift_ramp = p.ramp;
    to.lift_hold_t = p.hold_t;
    to.lift_held = p.held;
    if (to.flying || to.land_early) return false;
    to.flying = to.lift_raised = true;
    return true;
}

void World::lift_expired(Unit& u, const BehaviorInstance& b) {
    static const bool kOld = std::getenv("OMC_LIFT_LAST_EXPIRE_OLD") != nullptr;
    if (kOld || !other_lift(u, &b)) set_down(u);
}

bool World::boost_end_old() {
    static const bool kOld = std::getenv("OMC_BOOST_END_OLD") != nullptr;
    return kOld;
}

void World::end_boost(Unit& u, BehaviorInstance& b) {
    const Fixed one = Fixed::from_int(1);
    if (boost_end_old() || b.rate_mult <= one) return;
    b.rate_mult = one;
    u.chrono_timer = Fixed();
    for (const BehaviorInstance& o : u.behaviors)
        if (o.rate_mult > one && o.timer > u.chrono_timer) {
            u.chrono_timer = o.timer;
            u.chrono_mult = o.rate_mult;
        }
}

void World::end_behavior(Unit& u, BehaviorInstance& b, bool moved) {
    const Fixed one = Fixed::from_int(1);
    behavior_stats_end(u, b);
    end_boost(u, b);
    if (b.atk_speed_mult.raw() > 0 && b.atk_speed_mult.raw() != one.raw()) {
        u.atk_speed_mult = u.atk_speed_mult / b.atk_speed_mult;
        b.atk_speed_mult = one;
    }
    if (behavior_end_old()) return;
    const bool lifted = b.lift, controlled = b.ctrl_orig_owner != -2;
    const int32_t owner = b.ctrl_orig_owner;
    b.lift = false;
    b.ctrl_orig_owner = -2;
    static const bool kChannelOld = std::getenv("OMC_LIFT_CHANNEL_END_OLD") != nullptr;
    if (lifted && !moved && !kChannelOld && b.caster < units_.size() && units_[b.caster].channel_target == u.id) {
        bool holds = false;
        for (const BehaviorInstance& o : u.behaviors) holds = holds || (o.lift && o.caster == b.caster);
        if (!holds) units_[b.caster].channel_lock = Fixed();
    }
    if (!u.alive || (!lifted && !controlled)) return;
    bool still_lifted = false, still_controlled = false;
    for (const BehaviorInstance& o : u.behaviors) {
        still_lifted = still_lifted || o.lift;
        still_controlled = still_controlled || o.ctrl_orig_owner != -2;
    }
    if (lifted && !still_lifted) set_down(u);
    if (controlled && !still_controlled) ScriptAccess::change_owner(*this, u, owner, true);
}

void World::start_moved_behavior(const Unit& from, Unit& to, BehaviorInstance& b) {
    if (!boost_end_old() && to.alive && b.rate_mult > Fixed::from_int(1)) {
        to.chrono_timer = b.timer;
        to.chrono_mult = b.rate_mult;
    }
    if (behavior_end_old() || !to.alive) return;
    if (b.ctrl_orig_owner != -2) {
        b.ctrl_orig_owner = to.player;
        for (const BehaviorInstance& o : to.behaviors)
            if (o.ctrl_orig_owner != -2) {
                b.ctrl_orig_owner = o.ctrl_orig_owner;
                break;
            }
        if (b.ctrl_caster < units_.size() && units_[b.ctrl_caster].alive)
            ScriptAccess::change_owner(*this, to, units_[b.ctrl_caster].player, false);
    }
    if (b.lift) {
        if (!to.flying && !to.land_early) {
            to.flying = to.lift_raised = true;
            to.orders.clear();
        }
        if (from.lift_h.raw() > 0) {
            if (to.lift_h.raw() <= 0) to.lift_hold_t = Fixed();
            to.lift_h = from.lift_h;
            to.lift_up = from.lift_up;
            to.lift_down = from.lift_down;
        }
    }
}

}
