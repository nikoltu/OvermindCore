#include "omc/sim/custom_resource.hpp"
#include "omc/sim/effect_shares.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/script_access.hpp"

namespace omc::sim {

bool RuleAccess::shield_given(const Unit& u) {
    if (u.script_state(kScriptInvulnerable)) return true;
    for (const BehaviorInstance& b : u.behaviors)
        if (b.invulnerable && !innate_switched_off(b)) return true;
    return false;
}

bool World::is_invulnerable(const Unit& u) const { return u.invulnerable_flag || RuleAccess::shield_given(u); }

bool RuleAccess::player_unharmed(const World& w, std::int32_t player) {
    return player >= 0 && player < 32 && (w.rules_.unharmed_mask >> player & 1u);
}

void RuleAccess::set_player_unharmed(World& w, std::int32_t player, bool on) {
    if (player < 0 || player > 31) return;
    if (on) w.rules_.unharmed_mask |= 1u << player;
    else w.rules_.unharmed_mask &= ~(1u << player);
}

bool RuleAccess::unharmed(const World& w, const Unit& u) {
    if (player_unharmed(w, u.player)) return true;
    if (!u.invulnerable_flag) return shield_given(u);
    return w.combat_.reaches_shielded != u.id || shield_given(u);
}

bool RuleAccess::weapon_kept_off(const World& w, const Unit& u, const Unit& o) {
    const std::uint32_t reach = kFilterShielded | (o.flying ? 2u : 1u);
    const bool first = u.wpn_damage.raw() > 0 && (u.wpn_target_filter & reach) == reach;
    const bool second = u.wpn2_damage.raw() > 0 && (u.wpn2_target_filter & reach) == reach;
    return !first && !second && w.out_of_weapons(o);
}

std::uint32_t RuleAccess::weapon_channel_target(const World& w, std::uint32_t id) {
    for (const PersistentInstance& p : w.effect_state_.persistents)
        if (p.weapon_hold && p.source == id && channel_runs(p)) return p.target;
    return kNoTarget;
}

bool RuleAccess::end_channel(World& w, std::uint32_t id, bool weapon_hold) {
    bool any = false;
    for (std::size_t i = 0; i < w.effect_state_.persistents.size(); ++i) {
        PersistentInstance& p = w.effect_state_.persistents[i];
        if (p.source != id || p.weapon_hold != weapon_hold || !channel_runs(p) || (p.of_weapon && !weapon_hold && !w.units_[id].alive)) continue;
        p.count = 0;
        p.initial_deferred = kNoEffect;
        p.expire_done = true;
        if (!any && !weapon_hold) ScriptAccess::tap_stage(w, {id, kNoAbility, kNoTarget, -1, kStageBail});
        any = true;
        if (p.final_effect < 0) continue;
        EffectContext ctx;
        ctx.source = p.source;
        ctx.target = p.target;
        ctx.origin = p.owner;
        ctx.sx = ctx.tx = p.x;
        ctx.sy = ctx.ty = p.y;
        ctx.cast_x = p.x;
        ctx.cast_y = p.y;
        ctx.has_cast_point = true;
        const EffectRef fi = p.final_effect;
        w.execute_effect(fi, ctx);
    }
    return any;
}

std::uint32_t RuleAccess::hold_weapon_channel(World& w, const Unit& u, std::uint32_t wanted) {
    if (!u.wpn_whole_tree && !u.wpn2_whole_tree) return wanted;
    const std::uint32_t held = weapon_channel_target(w, u.id);
    if (held == kNoTarget) return wanted;
    const bool ordered = !u.orders.empty() && u.orders.front().type == OrderType::Attack;
    if (held < w.units_.size() && wanted != kNoTarget && !w.attack_suppressed(u) && !power_disabled(u)) {
        const Unit& t = w.units_[held];
        const Fixed slop = u.wpn_range_slop.raw() > 0 ? u.wpn_range_slop : Fixed();
        const Fixed reach = u.wpn_range + w.weapon_range_bonus(u) + slop + u.radius + t.radius;
        const Fixed dx = t.x - u.x, dy = t.y - u.y;
        const bool open = t.alive && !t.loaded && !w.untargetable(t) && !w.hidden_from(u.player, t) && dx * dx + dy * dy <= reach * reach;
        if (open && (wanted == held || (!ordered && !w.are_allied(t.player, u.player) && !weapon_kept_off(w, u, t)))) return held;
    }
    end_channel(w, u.id, true);
    return wanted;
}

}
