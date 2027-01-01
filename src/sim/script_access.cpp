#include "omc/sim/script_access.hpp"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <map>

#include "omc/sim/rule_access.hpp"

namespace omc::sim {

Fixed ScriptAccess::ability_cooldown(const World& world, std::uint32_t caster, std::uint32_t tag) {
    Fixed out{};
    if (caster >= world.units_.size() || !tag) return out;
    for (std::size_t slot = 0; slot < world.abilities_.size(); ++slot) {
        if (world.abilities_[slot].abil_tag != tag) continue;
        const Fixed left = shared_cooldown(world, caster, int32_t(slot));
        if (left > out) out = left;
    }
    return out;
}

Fixed ScriptAccess::shared_cooldown(const World& world, std::uint32_t caster, std::int32_t slot) {
    const Fixed own = world.ability_cooldown_left(caster, slot);
    const std::uint32_t tag = slot >= 0 && std::size_t(slot) < world.abilities_.size() ? world.abilities_[std::size_t(slot)].cooldown_tag : 0u;
    const Fixed out = group_cooldown(world, caster, tag);
    return out > own ? out : own;
}

Fixed ScriptAccess::group_cooldown(const World& world, std::uint32_t caster, std::uint32_t tag) {
    Fixed out{};
    const auto group = [&world](std::int32_t k) {
        return k >= 0 && std::size_t(k) < world.abilities_.size() ? world.abilities_[std::size_t(k)].cooldown_tag : 0u;
    };
    if (tag == 0 || caster >= world.units_.size()) return out;
    const Unit& u = world.units_[caster];
    for (const auto& e : u.ability_cd)
        if (group(e.first) == tag && e.second > out) out = e.second;
    for (const auto& d : u.defer_cd)
        if (group(d.slot) == tag && d.duration > out) out = d.duration;
    return out;
}

void ScriptAccess::set_ability_cooldown(World& world, std::uint32_t caster, std::uint32_t tag, Fixed left) {
    if (caster >= world.units_.size() || !tag) return;
    std::uint32_t group = 0;
    for (const AbilityDef& a : world.abilities_)
        if (a.abil_tag == tag && a.cooldown_tag != 0) group = a.cooldown_tag;
    const auto tagged = [&world, tag, group](int32_t slot) {
        if (slot < 0 || std::size_t(slot) >= world.abilities_.size()) return false;
        const AbilityDef& a = world.abilities_[std::size_t(slot)];
        return a.abil_tag == tag || (group != 0 && a.cooldown_tag == group);
    };
    Unit& u = world.units_[caster];
    const bool none = left.raw() <= 0;
    bool set = false;
    for (auto it = u.ability_cd.begin(); it != u.ability_cd.end();) {
        if (!tagged(it->first)) {
            ++it;
            continue;
        }
        set = true;
        if (none) {
            it = u.ability_cd.erase(it);
        } else {
            it->second = left;
            ++it;
        }
    }
    if (none) {
        for (auto it = u.defer_cd.begin(); it != u.defer_cd.end();) it = tagged(it->slot) ? u.defer_cd.erase(it) : std::next(it);
        return;
    }
    for (std::size_t slot = 0; !set && slot < world.abilities_.size(); ++slot)
        if (world.abilities_[slot].abil_tag == tag) {
            world.arm_ability_cooldown(caster, int32_t(slot), left);
            set = true;
        }
}

std::int64_t ScriptAccess::queue_left(const World& world, std::uint32_t producer) {
    std::int64_t left = 0;
    for (const Pending& p : world.production_.pending)
        if (p.producer == producer) left += p.timer.raw();
    return left;
}

void ScriptAccess::set_ability_enabled(World& world, std::uint32_t unit, std::uint32_t tag, std::uint32_t orders, bool on) {
    if (unit >= world.units_.size() || !tag) return;
    Unit& u = world.units_[unit];
    const auto it = std::lower_bound(u.abils_off.begin(), u.abils_off.end(), tag);
    const bool off = it != u.abils_off.end() && *it == tag;
    if (on) {
        if (off) u.abils_off.erase(it);
        u.orders_off &= ~orders;
        return;
    }
    if (!off) u.abils_off.insert(it, tag);
    u.orders_off |= orders;
}

std::uint32_t ScriptAccess::target_in_reach(const World& world, const Unit& body) {
    const Fixed far = body.wpn_range > body.wpn2_range ? body.wpn_range : body.wpn2_range;
    return world.acquire_target(body, far + body.radius);
}

HeldBehavior ScriptAccess::behavior(const World& world, std::uint32_t unit, std::uint32_t tag) {
    HeldBehavior out;
    if (unit >= world.units_.size() || !tag) return out;
    const Unit& u = world.units_[unit];
    for (const BehaviorInstance& b : u.behaviors) {
        if (b.kind == World::kChargeBehaviorKind || (b.src ? b.src : b.present_src) != tag) continue;
        if (!b.permanent && b.timer.raw() <= 0) continue;
        ++(b.innate ? out.innate : out.applied);
        out.max_stack = b.max_stack;
    }
    const auto it = world.effect_state_.innate_behaviors.find(u.catalog_id);
    if (it != world.effect_state_.innate_behaviors.end())
        for (const EffectRef r : it->second)
            if (r >= 0 && std::size_t(r) < world.effects_.size() && world.effects_[std::size_t(r)].behavior_tag == tag) out.built = true;
    return out;
}

void ScriptAccess::credit_behavior(World& world, std::uint32_t unit, EffectRef ref, std::uint32_t caster, std::int32_t player) {
    static const bool kOld = std::getenv("OMC_SCRIPT_BEHAVIOR_CASTER_OLD") != nullptr;
    if (kOld || unit >= world.units_.size() || ref < 0 || std::size_t(ref) >= world.effects_.size()) return;
    const EffectNode& n = world.effects_[std::size_t(ref)];
    if (n.beh_self_caster) caster = unit;
    for (BehaviorInstance& b : world.units_[unit].behaviors) {
        if (b.innate || b.src != n.behavior_tag) continue;
        if (caster < world.units_.size()) b.caster = b.fx_caster = caster;
        b.fx_origin = player;
    }
    if (n.initial == kNoEffect) return;
    std::vector<BehaviorFx>& queue = world.effect_state_.behavior_fx;
    const auto fresh = std::find_if(queue.rbegin(), queue.rend(), [&](const BehaviorFx& f) { return f.ref == n.initial && f.holder == unit; });
    if (fresh == queue.rend()) return;
    if (caster < world.units_.size()) fresh->caster = caster;
    fresh->origin = player;
}

void ScriptAccess::hold_ground(World& world, std::uint32_t unit) {
    static const bool kOld = std::getenv("OMC_SCRIPT_CREATE_GROUND_OLD") != nullptr;
    if (kOld || unit >= world.units_.size()) return;
    const Unit& u = world.units_[unit];
    if (u.alive && !u.flying && u.speed.raw() == 0 && !u.footprint_offsets.empty() && u.resource_left <= 0 && !u.is_gas)
        world.register_footprint_block(unit);
}

int ScriptAccess::remove_innate(World& world, std::uint32_t unit, std::uint32_t tag) {
    static const bool kOld = std::getenv("OMC_SCRIPT_INNATE_REMOVE_OLD") != nullptr;
    if (kOld || unit >= world.units_.size() || !tag) return 0;
    Unit& u = world.units_[unit];
    const auto taken = [tag](const BehaviorInstance& b) { return b.innate && b.src == tag; };
    int removed = 0;
    for (BehaviorInstance& b : u.behaviors) {
        if (!taken(b)) continue;
        world.end_behavior(u, b);
        ++removed;
    }
    u.behaviors.erase(std::remove_if(u.behaviors.begin(), u.behaviors.end(), taken), u.behaviors.end());
    return removed;
}

void ScriptAccess::add_charges_used(World& world, std::int32_t player, const CastChargeSpec& spec, std::int64_t used) {
    ChargePool* p = &world.open_charge_pool(player, spec.link, spec.start, spec.max, spec.start_ticks, spec.use_ticks);
    World::advance_charge_pool(*p, world.tick_);
    p->count = std::int32_t(std::clamp<std::int64_t>(std::int64_t(p->count) - used, 0, std::max(p->max, 0)));
    if (p->count >= p->max) p->next_tick = -1;
    else if (p->next_tick < 0 && p->use_ticks > 0) p->next_tick = world.tick_ + p->use_ticks;
}

void ScriptAccess::spend_energy(World& world, std::uint32_t unit, Fixed amount) {
    if (unit >= world.units_.size() || amount.raw() <= 0) return;
    Unit& u = world.units_[unit];
    u.energy = u.energy > amount ? u.energy - amount : Fixed();
}

bool ScriptAccess::set_queue_progress(World& world, std::uint32_t producer, std::int32_t index, std::int32_t percent) {
    const auto left = [percent](Fixed total) { return Fixed::from_raw(std::int32_t(std::int64_t(total.raw()) * (100 - std::clamp(percent, 0, 100)) / 100)); };
    std::int32_t n = 0;
    for (auto& p : world.production_.pending)
        if (p.producer == producer && World::queue_entry(p) && n++ == index) {
            p.timer = left(p.total);
            return true;
        }
    for (auto& p : world.production_.research_pending)
        if (p.producer == producer && n++ == index) {
            p.timer = left(p.total);
            return true;
        }
    return false;
}

void ScriptAccess::set_building_progress(World& world, std::uint32_t unit, std::int32_t percent) {
    if (unit >= world.units_.size() || !world.units_[unit].constructing) return;
    Unit& u = world.units_[unit];
    const std::int64_t part = std::clamp(percent, 0, 100);
    const Fixed done = Fixed::from_raw(std::int32_t(part * Fixed::from_int(1).raw() / 100));
    const Fixed grown = done - u.build_progress;
    u.build_elapsed = Fixed::from_raw(std::int32_t(u.build_time.raw() * part / 100));
    u.build_progress = done;
    const Fixed life = (u.hp_max - u.build_hp0) * grown;
    u.hp = std::max(u.hp + life, Fixed::from_int(1));
    u.build_hp_acc = u.build_hp_acc + life;
    if (!u.build_sh_grows) return;
    const Fixed shields = (u.shields_max - u.build_sh0) * grown;
    u.shields = std::max(u.shields + shields, Fixed());
    u.build_sh_acc = u.build_sh_acc + shields;
}

void ScriptAccess::run_effect(World& world, EffectRef ref, const EffectContext& ctx) { world.execute_effect(ref, ctx); }

void ScriptAccess::destroy_effects(World& world, std::uint32_t src, Fixed x, Fixed y, Fixed radius, std::int32_t max_count) {
    if (src == 0) return;
    EffectNode n;
    n.kind = EffectKind::DestroyPersistent;
    n.destroy_src = src;
    n.destroy_count = std::max(max_count, 0);
    n.radius = radius.raw() > 0 ? radius : Fixed::from_raw(1);
    EffectContext ctx;
    ctx.sx = ctx.tx = x;
    ctx.sy = ctx.ty = y;
    world.effect_destroy_persistent(n, ctx, 0, true);
}

bool ScriptAccess::created_through(const World& world, EffectRef node, std::uint32_t ability, std::uint32_t behavior) {
    const auto leads_to = [](const EffectNode& n, EffectRef to) {
        for (const EffectRef r : {n.initial, n.periodic, n.expire, n.impact, n.final_effect, n.resp_handled, n.death_resp, n.refresh, n.issue_effect,
                                  n.missile_interrupt, n.missile_launch, n.missile_launch_fx})
            if (r == to) return true;
        return std::find(n.children.begin(), n.children.end(), to) != n.children.end() ||
               std::find(n.periodic_seq.begin(), n.periodic_seq.end(), to) != n.periodic_seq.end();
    };
    const EffectRef count = EffectRef(world.effects_.size());
    if (node < 0 || node >= count) return false;
    bool in_behavior = behavior == 0, nearest = true;
    for (EffectRef up = node + 1; up < count; ++up) {
        const EffectNode& n = world.effects_[std::size_t(up)];
        if (!leads_to(n, node)) continue;
        node = up;
        if (nearest && n.kind == EffectKind::ApplyBehavior) {
            in_behavior = in_behavior || n.behavior_tag == behavior;
            nearest = false;
        }
    }
    if (!in_behavior || ability == 0) return in_behavior;
    return std::any_of(world.abilities_.begin(), world.abilities_.end(),
                       [node, ability](const AbilityDef& a) { return a.root == node && a.abil_tag == ability; });
}

void ScriptAccess::carry_along(World& world) {
    for (Unit& u : world.units_) {
        if (!u.alive || !u.loaded || u.transport_id >= world.units_.size()) continue;
        const Unit& t = world.units_[u.transport_id];
        if (!t.alive || (u.x == t.x && u.y == t.y)) continue;
        u.x = t.x;
        u.y = t.y;
        world.grid_touch(u);
    }
}

void ScriptAccess::set_workers_last(World& world, std::uint32_t players) { world.rules_.workers_last_mask = players; }

static std::int64_t ticks_of(Fixed time) { return (std::int64_t(time.raw()) * kTicksPerSecond + Fixed::kOne - 1) / Fixed::kOne; }

static std::int64_t line_up(const World& world, std::uint32_t producer, std::vector<std::int64_t>& busy, std::int64_t ticks) {
    if (producer >= world.units().size()) return ticks;
    const Unit& u = world.units()[producer];
    if (u.train_slots <= 0) return ticks;
    const std::int32_t slots = std::max(1, u.train_slots + RuleAccess::queue_bonus(world, u, &BehaviorInstance::queue_count));
    if (busy.size() < std::size_t(slots)) {
        busy.push_back(ticks);
        return ticks;
    }
    std::int64_t& first = *std::min_element(busy.begin(), busy.end());
    first += ticks;
    return first;
}

std::vector<QueuedUnit> ScriptAccess::queued_units(const World& world) {
    std::vector<QueuedUnit> out;
    std::map<std::uint32_t, std::vector<std::int64_t>> busy;
    for (std::size_t k = 0; k < world.production_.pending.size(); ++k) {
        const auto& p = world.production_.pending[k];
        const std::int64_t own = ticks_of(p.timer);
        const std::int64_t ticks = World::queue_entry(p) ? line_up(world, p.producer, busy[p.producer], own) : own;
        out.push_back({k, p.producer, p.proto.player, p.proto.catalog_id, p.count > 1 ? p.count : 1, ticks});
    }
    return out;
}

std::int64_t ScriptAccess::train_ticks(const World& world, std::uint32_t producer, Fixed time, bool apart) {
    if (apart) return ticks_of(time);
    std::vector<std::int64_t> busy;
    for (const auto& p : world.production_.pending)
        if (p.producer == producer && World::queue_entry(p)) line_up(world, producer, busy, ticks_of(p.timer));
    return line_up(world, producer, busy, ticks_of(time));
}

void ScriptAccess::cancel_queued(World& world, std::size_t at) { world.cancel_pending_at(at); }

std::string ScriptAccess::queued_type(const World& world, std::uint32_t producer, std::int32_t index) {
    int32_t n = 0;
    for (const auto& p : world.production_.pending)
        if (p.producer == producer && World::queue_entry(p) && n++ == index) return p.proto.catalog_id;
    return {};
}

}
