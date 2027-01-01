#include "omc/sim/effect_shares.hpp"
#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/sim/custom_resource.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/script_access.hpp"
#include "omc/sim/weapon.hpp"

namespace omc::sim {

bool World::cast_cost_payable(const Unit& u, const Order& o) const {
    if (!o.pay_due) return true;
    const CastCost& c = o.pay;
    if (ScriptAccess::shared_cooldown(*this, u.id, int32_t(o.ability)).raw() > 0) return false;
    if (c.life.raw() > 0 && u.hp <= c.life) return false;
    if (c.energy.raw() > 0 && u.energy < c.energy) return false;
    if (c.charge >= 0 && std::size_t(c.charge) < effect_state_.cast_charges.size()) {
        const CastChargeSpec& ch = effect_state_.cast_charges[std::size_t(c.charge)];
        if (charge_pool_count(u.player, ch.link, ch.start, ch.max, ch.start_ticks, ch.use_ticks) <
            std::max<int32_t>(1, c.charge_use))
            return false;
    }
    return true;
}

bool World::effect_would_pass(EffectRef ref, const EffectContext& ctx, int depth) const {
    if (depth > kMaxEffectDepth || ref < 0 || ref >= EffectRef(effects_.size())) return true;
    const EffectNode& n = effects_[ref];
    for (const std::uint16_t r : n.validator_roots)
        if (!validator_passes(n.validators, r, ctx)) return false;
    if (n.kind != EffectKind::Switch) return true;
    const size_t ncase = n.switch_case_roots.size();
    for (size_t i = 0; i < ncase && i < n.children.size(); ++i)
        if (validator_passes(n.switch_ops, n.switch_case_roots[i], ctx, false))
            return effect_would_pass(n.children[i], ctx, depth + 1);
    return n.children.size() > ncase ? effect_would_pass(n.children[ncase], ctx, depth + 1) : true;
}

bool World::pay_cast_cost(Unit& u, Order& o) {
    if (!o.pay_due) return true;
    static const bool kBlindPreflightOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    const int32_t shape = o.ability < abilities_.size() ? RuleAccess::cast_variant(*this, u, int32_t(o.ability)) : -1;
    if (!kBlindPreflightOld && shape >= 0 && o.target < units_.size()) {
        EffectContext pc;
        pc.source = u.id;
        pc.target = o.target;
        pc.origin = u.player;
        pc.sx = u.x;
        pc.sy = u.y;
        pc.tx = units_[o.target].x;
        pc.ty = units_[o.target].y;
        if (!effect_would_pass(abilities_[std::size_t(shape)].root, pc, 0)) return false;
    }
    if (!cast_cost_payable(u, o)) return false;
    const CastCost c = o.pay;
    o.pay_due = false;
    if (c.life.raw() > 0) spend_life(u.id, c.life);
    if (c.energy.raw() > 0) spend_energy(u.id, c.energy);
    if (c.charge >= 0 && std::size_t(c.charge) < effect_state_.cast_charges.size()) {
        const CastChargeSpec ch = effect_state_.cast_charges[std::size_t(c.charge)];
        charge_pool_take(u.player, ch.link, ch.start, ch.max, ch.start_ticks, ch.use_ticks,
                         std::max<int32_t>(1, c.charge_use));
    }
    if (c.cooldown.raw() > 0) arm_cast_cooldown(u, o.ability, c.cooldown);
    return true;
}

namespace {

bool cast_phase_old() {
    static const bool kCastPhaseOld = std::getenv("OMC_CAST_PHASE_OLD") != nullptr;
    return kCastPhaseOld;
}

bool cost_at_cast() {
    static const bool kCostAtCast = !cast_phase_old() && std::getenv("OMC_CAST_COST_INTRO_OLD") == nullptr;
    return kCostAtCast;
}

bool is_point_self(EffectKind k) {
    return k == EffectKind::Teleport || k == EffectKind::CreatePersistent ||
           k == EffectKind::CreateUnit || k == EffectKind::Morph ||
           k == EffectKind::Reveal ||
           k == EffectKind::EnumArea ||
           k == EffectKind::PhaseShift ||
           k == EffectKind::DestroyPersistent ||
           k == EffectKind::UseCalldown ||
           k == EffectKind::IssueOrder;
}

}

struct World::Cast {
    World& world;
    Unit& u;
    const Fixed dt;
    Order& o;
    const uint32_t abil_ix;
    const std::size_t shape;
    const AbilityDef& ab;
    EffectContext ctx;

    Cast(World& in, Unit& caster, Fixed step)
        : world(in), u(caster), dt(step), o(u.orders.front()), abil_ix(o.ability),
          shape(std::size_t(RuleAccess::cast_variant(in, caster, int32_t(o.ability)))), ab(in.abilities_[shape]) {
        ctx.source = u.id;
        ctx.origin = u.player;
        ctx.sx = u.x;
        ctx.sy = u.y;
        ctx.tx = o.tx;
        ctx.ty = o.ty;
        ctx.cast_x = o.tx;
        ctx.cast_y = o.ty;
        ctx.has_cast_point = o.target == kNoTarget;
        ctx.target = o.target;
        ctx.range = ab.range;
    }

    void drop() { u.orders.erase(u.orders.begin()); }

    void walk(Fixed x, Fixed y, Fixed step) {
        ScriptAccess::tap_stage(world, {u.id, abil_ix, o.target, -1, kStageApproach});
        world.move_unit_toward(u, x, y, step);
    }

    void end_if_done(uint32_t id, std::uint8_t from) {
        if (id >= world.units_.size()) return;
        const Unit& c = world.units_[id];
        if (c.alive && !cast_phase_old() && from <= 2 && ab.cast_outro.raw() > 0) return;
        if (c.alive && (world.is_channelling(id) || c.channel_lock.raw() > 0)) return;
        ScriptAccess::tap_stage(world, {id, abil_ix, kNoTarget, -1, kStageFinish});
    }

    void hold_after(uint32_t id, std::uint8_t from) {
        end_if_done(id, from);
        if (cast_phase_old() || id >= world.units_.size() || !world.units_[id].alive) return;
        Order hold;
        hold.type = OrderType::Cast;
        hold.ability = abil_ix;
        hold.tx = world.units_[id].x;
        hold.ty = world.units_[id].y;
        if (from <= 2 && ab.cast_outro.raw() > 0) {
            hold.phase = 2;
            hold.phase_left = ab.cast_outro;
        } else if (ab.cast_finish.raw() > 0 && !world.is_channelling(id)) {
            hold.phase = 3;
            hold.phase_left = ab.cast_finish;
        } else {
            return;
        }
        world.units_[id].orders.insert(world.units_[id].orders.begin(), hold);
    }

    bool counted_at_start() const {
        static const bool kOld = std::getenv("OMC_CAST_COUNT_OLD") != nullptr;
        if (kOld || ab.prep_time.raw() <= 0) return false;
        return o.target == kNoTarget ? prepares_at_place() : !at_point() || prepares_at_unit();
    }

    void fire() {
        const bool counted = counted_at_start();
        drop();
        const uint32_t caster = u.id;
        world.execute_effect(ab.root, ctx);
        if (!counted) ++world.units_[caster].cast_count;
        world.tap_cast(caster, abil_ix, ctx.target);
        ScriptAccess::tap_stage(world, {caster, abil_ix, ctx.target, -1, kStageCast});
        hold_after(caster, 2);
    }

    void start_intro() {
        o.phase = 1;
        o.phase_left = ab.cast_intro;
    }

    void arm_if_ready() {
        if (ab.cooldown.raw() > 0 && world.ability_cooldown_left(u.id, int32_t(abil_ix)).raw() <= 0)
            world.arm_cast_cooldown(u, abil_ix, world.cast_cooldown(u, int32_t(abil_ix), ab.cooldown));
    }

    enum class Release { Point, Prepared, Target };

    void release(Release kind) {
        const bool log = kind != Release::Prepared;
        if (cost_at_cast() && ab.cast_intro.raw() > 0) {
            if (!world.cast_cost_payable(u, o)) return drop();
            if (log) world.log_cast_start(u, world.abilities_[abil_ix], ctx);
            return start_intro();
        }
        if (!world.pay_cast_cost(u, o)) return drop();
        if (kind != Release::Target) arm_if_ready();
        else if (ab.cooldown.raw() > 0) world.arm_cast_cooldown(u, abil_ix, world.cast_cooldown(u, int32_t(abil_ix), ab.cooldown));
        if (log) world.log_cast_start(u, world.abilities_[abil_ix], ctx);
        if (!cast_phase_old() && ab.cast_intro.raw() > 0) return start_intro();
        fire();
    }

    void run_phase() {
        o.phase_left = o.phase_left - dt;
        if (o.phase_left.raw() > 0) return;
        const std::uint8_t ph = o.phase;
        if (ph != 1) {
            const uint32_t caster = u.id;
            drop();
            if (ph == 2) hold_after(caster, 3);
            return;
        }
        if (o.target != kNoTarget && (o.target >= world.units_.size() || !world.units_[o.target].alive)) return drop();
        if (cost_at_cast()) {
            if (!world.pay_cast_cost(u, o)) return drop();
            arm_if_ready();
        }
        fire();
    }

    bool has_point_part(EffectRef root, int depth = 0) const {
        if (depth > kMaxEffectDepth || root < 0 || root >= EffectRef(world.effects_.size())) return false;
        const EffectNode& n = world.effects_[root];
        static const bool kAreaOld = std::getenv("OMC_AREA_DAMAGE_POINT_OLD") != nullptr;
        if (!kAreaOld && n.kind == EffectKind::Damage && n.area_ring_count > 0) return true;
        if (n.kind != EffectKind::Set) return world.root_is_point_cast(root, depth);
        for (const EffectRef c : n.children)
            if (has_point_part(c, depth + 1)) return true;
        return false;
    }

    bool at_point() const {
        const bool has_root = ab.root >= 0 && ab.root < EffectRef(world.effects_.size());
        const EffectKind kind = has_root ? world.effects_[ab.root].kind : ab.kind;
        static const bool kSetPointOld = std::getenv("OMC_SPAWN_OFFSET_OLD") != nullptr;
        const bool set_point = !kSetPointOld && has_root && o.target == kNoTarget && has_point_part(ab.root);
        return has_root ? (world.root_is_point_cast(ab.root) || set_point) : is_point_self(kind);
    }

    bool walk_to_point() {
        const Fixed reach = ab.range + u.radius;
        const Fixed ddx = o.tx - u.x, ddy = o.ty - u.y;
        const Fixed dd = ddx * ddx + ddy * ddy;
        static const bool kPlaceApproachOld = std::getenv("OMC_PLACE_APPROACH_OLD") != nullptr;
        if (!kPlaceApproachOld && ab.place_radius.raw() > 0 && world.rules_.acceleration && u.accel.raw() > 0) {
            const Fixed far = reach + ab.place_radius;
            if (dd > sq(reach) && !(o.approach_braked && dd <= far * far)) {
                const Fixed before = u.cur_speed;
                walk(o.tx, o.ty, world.move_step(u, dt, isqrt(dd) - reach));
                if (u.cur_speed < before) o.approach_braked = true;
                return true;
            }
            u.stop_slide = true;
        } else if (dd > sq(reach)) {
            walk(o.tx, o.ty, world.move_step(u, dt));
            return true;
        }
        return false;
    }

    bool walk_to_target() {
        static const bool kTargetWalkOld = std::getenv("OMC_CAST_TARGET_WALK_OLD") != nullptr;
        if (!kTargetWalkOld && ab.range.raw() > 0 && o.target < world.units_.size() && o.target != u.id &&
            world.units_[o.target].alive &&
            (u.burrowed ? std::getenv("OMC_BURROW_CAST_OLD") == nullptr && u.can_burrow_move
                        : u.speed.raw() > 0 || (u.flying && u.speed_air.raw() > 0))) {
            const Unit& walk_tgt = world.units_[o.target];
            const Fixed reach = ab.range + u.radius + walk_tgt.radius;
            if (!within_reach(world.nav_, u, walk_tgt, reach)) {
                walk(walk_tgt.x, walk_tgt.y, world.move_step(u, dt));
                return true;
            }
        }
        return false;
    }

    bool target_refused() const {
        return o.target < world.units_.size() && o.target != u.id && world.units_[o.target].no_target();
    }

    bool prepares_at_place() const {
        static const bool kOld = std::getenv("OMC_PLACE_PREP_OLD") != nullptr;
        return !kOld && ab.prep_time.raw() > 0 && o.target == kNoTarget;
    }

    void prep_over() {
        u.cast_prep = u.cast_prep - dt;
        if (u.cast_prep.raw() > 0) return;
        u.cast_prep = Fixed();
        u.cast_prep_ability = -1;
        release(Release::Prepared);
    }

    void cast_at_point() {
        if (prepares_at_place() && u.cast_prep.raw() > 0 && u.cast_prep_ability == int32_t(o.ability)) return prep_over();
        if (target_refused()) return drop();
        if (o.walk_in && ab.range.raw() > 0 && o.target == kNoTarget && walk_to_point()) return;
        if (walk_to_target()) return;
        static const bool kCastFaceOldPt = std::getenv("OMC_CAST_FACE_OLD") != nullptr;
        if (!kCastFaceOldPt && ab.face_arc.raw() >= 0 && o.target != u.id) {
            const bool on_unit = o.target < world.units_.size();
            const Fixed fx = on_unit ? world.units_[o.target].x : o.tx, fy = on_unit ? world.units_[o.target].y : o.ty;
            if (!world.advance_turn(u, fx, fy, ab.face_arc.raw() > 0 ? ab.face_arc : Fixed::from_raw(1))) return;
        }
        if (prepares_at_place()) return start_prep();
        release(Release::Point);
    }

    void cast_without_target() {
        static const bool kPointWalkOld = std::getenv("OMC_CAST_TARGET_WALK_OLD") != nullptr;
        if (!kPointWalkOld && o.walk_in && ab.range.raw() > 0) {
            const Fixed reach = ab.range + u.radius;
            const Fixed ddx = o.tx - u.x, ddy = o.ty - u.y;
            if (ddx * ddx + ddy * ddy > sq(reach)) {
                walk(o.tx, o.ty, world.move_step(u, dt));
                return;
            }
        }
        world.pay_cast_cost(u, o);
        drop();
    }

    void run_prep(Unit& tgt) {
        if (ab.range.raw() > 0) {
            const Fixed slop_reach = ab.range + ab.range_slop + u.radius + tgt.radius;
            if (!within_reach(world.nav_, u, tgt, slop_reach)) {
                if (prep_loss_old()) {
                    u.cast_prep = Fixed();
                    u.cast_prep_ability = -1;
                } else {
                    world.cancel_cast_prep(u);
                }
                u.orders.erase(u.orders.begin());
                return;
            }
        }
        prep_over();
    }

    bool turn_to(const Unit& tgt) {
        static const bool kCastFaceOld = std::getenv("OMC_CAST_FACE_OLD") != nullptr;
        if (!kCastFaceOld) {
            if (ab.face_arc.raw() >= 0) {
                if (o.target != u.id && !world.advance_turn(u, tgt.x, tgt.y, ab.face_arc.raw() > 0 ? ab.face_arc : Fixed::from_raw(1)))
                    return false;
            } else if (ab.prep_time.raw() > 0 && !world.advance_turn(u, tgt.x, tgt.y, Fixed())) {
                return false;
            }
        }
        return true;
    }

    void start_prep() {
        if (!o.pay.wait && !world.pay_cast_cost(u, o)) return drop();
        u.cast_prep = ab.prep_time;
        u.cast_prep_ability = int32_t(o.ability);
        world.log_cast_start(u, world.abilities_[abil_ix], ctx);
        ++u.cast_count;
    }

    bool prepares_at_unit() const {
        static const bool kOld = std::getenv("OMC_PLACE_PREP_OLD") != nullptr;
        return !kOld && ab.prep_time.raw() > 0 && o.target < world.units_.size() && o.target != u.id;
    }

    void cast_at_unit() {
        const uint32_t tid = o.target;
        if (tid >= world.units_.size() || !world.units_[tid].alive) {
            if (!prep_loss_old() && u.cast_prep.raw() > 0 && u.cast_prep_ability == int32_t(o.ability)) world.cancel_cast_prep(u);
            return drop();
        }
        Unit& tgt = world.units_[tid];
        if (u.cast_prep.raw() > 0 && u.cast_prep_ability == int32_t(o.ability)) return run_prep(tgt);
        if (target_refused()) return drop();
        if (ab.range.raw() > 0) {
            Fixed reach = ab.range + u.radius + tgt.radius;
            if (!within_reach(world.nav_, u, tgt, reach)) {
                walk(tgt.x, tgt.y, world.move_step(u, dt));
                return;
            }
        }
        if (!turn_to(tgt)) return;
        if (ab.prep_time.raw() > 0) return start_prep();
        release(Release::Target);
    }
};

void World::step_cast(Unit& u, Fixed dt) {
    Order& o = u.orders.front();
    if (o.ability >= abilities_.size()) {
        u.orders.erase(u.orders.begin());
        return;
    }
    if (u.cast_prep.raw() <= 0 && (abils_disabled(u) || abil_link_disabled(u, abilities_[o.ability].abil_tag))) {
        u.orders.erase(u.orders.begin());
        return;
    }
    Cast cast(*this, u, dt);
    if (o.phase != 0) cast.run_phase();
    else if (cast.at_point() && !cast.prepares_at_unit()) cast.cast_at_point();
    else if (o.target == kNoTarget) cast.cast_without_target();
    else cast.cast_at_unit();
}

void World::release_deferred_cooldowns(Unit& u) {
    for (std::size_t i = 0; i < u.defer_cd.size();) {
        Unit::DeferredCooldown& d = u.defer_cd[i];
        if (d.wait > 0) {
            --d.wait;
            ++i;
            continue;
        }
        const bool casting = !u.orders.empty() && u.orders.front().type == OrderType::Cast &&
                             int32_t(u.orders.front().ability) == d.slot;
        if (casting || is_channelling(u.id)) {
            ++i;
            continue;
        }
        const int32_t slot = d.slot;
        const Fixed dur = d.duration;
        u.defer_cd.erase(u.defer_cd.begin() + long(i));
        arm_ability_cooldown(u.id, slot, dur);
    }
}

bool World::cancel_channel(uint32_t id) { return RuleAccess::end_channel(*this, id, false); }

bool World::ability_off(const Unit& u, std::uint32_t abil_tag) {
    for (std::uint32_t t : u.abils_off)
        if (t == abil_tag) return true;
    return false;
}

bool World::order_off(const Unit& u, const Order& o) const {
    if (u.abils_off.empty()) return false;
    if ((u.orders_off >> unsigned(o.type)) & 1u) return true;
    return o.type == OrderType::Cast && o.ability < abilities_.size() && ability_off(u, abilities_[o.ability].abil_tag);
}

bool World::abil_link_disabled(const Unit& u, std::uint32_t abil_tag) const {
    if (abil_tag == 0) return false;
    if (ability_off(u, abil_tag)) return true;
    for (const BehaviorInstance& b : u.behaviors) {
        if (b.disabled_abils.empty() || !behavior_live(b)) continue;
        for (std::uint32_t t : b.disabled_abils)
            if (t == abil_tag) return true;
    }
    return false;
}

bool World::cast_prep_uninterruptible(const Unit& u) const {
    if (u.cast_prep.raw() <= 0) return false;
    const int32_t slot = u.cast_prep_ability;
    if (slot < 0 || std::size_t(slot) >= abilities_.size()) return false;
    return (abilities_[std::size_t(slot)].uninterruptible & 1u) != 0;
}

bool World::cast_phase_uninterruptible(const Unit& u) const {
    if (u.orders.empty()) return false;
    const Order& f = u.orders.front();
    if (f.type != OrderType::Cast || f.phase == 0 || f.ability >= abilities_.size()) return false;
    const std::uint8_t bit = f.phase == 3 ? 8u : 2u;
    return (abilities_[f.ability].uninterruptible & bit) != 0;
}

bool World::cancel_cast(uint32_t id) {
    if (id >= units_.size()) return false;
    Unit& u = units_[id];
    if (u.cast_prep.raw() <= 0) return false;
    const int32_t slot = u.cast_prep_ability;
    cancel_cast_prep(u);
    if (!u.orders.empty() && u.orders.front().type == OrderType::Cast && int32_t(u.orders.front().ability) == slot)
        u.orders.erase(u.orders.begin());
    return true;
}

bool World::cast(uint32_t caster, int32_t ability, uint32_t target, bool queued, const CastCost* pay, bool by_script) {
    if (ability >= 0 && ScriptAccess::shared_cooldown(*this, caster, ability).raw() > 0) return false;
    Order o;
    o.type = OrderType::Cast;
    o.ability = uint32_t(ability);
    o.target = target;
    if (target < units_.size() && units_[target].alive) {
        o.tx = units_[target].x;
        o.ty = units_[target].y;
    } else if (caster < units_.size()) {
        o.tx = units_[caster].x;
        o.ty = units_[caster].y;
    }
    if (pay) {
        o.pay = *pay;
        o.pay_due = true;
    }
    return issue(caster, o, queued, true, by_script);
}

bool World::cast(uint32_t caster, int32_t ability, Fixed tx, Fixed ty, bool queued, const CastCost* pay, bool by_script) {
    if (ability >= 0 && ScriptAccess::shared_cooldown(*this, caster, ability).raw() > 0) return false;
    Order o;
    o.type = OrderType::Cast;
    o.ability = uint32_t(ability);
    o.target = kNoTarget;
    o.tx = tx;
    o.ty = ty;
    if (pay) {
        o.pay = *pay;
        o.pay_due = true;
    }
    return issue(caster, o, queued, true, by_script);
}

int32_t World::cast_charge_spec(const std::string& link, int32_t start, int32_t max, int start_ticks, int use_ticks) {
    std::vector<uint32_t>& same = effect_state_.cast_charge_index[link];
    for (const uint32_t i : same) {
        const CastChargeSpec& c = effect_state_.cast_charges[i];
        if (c.start == start && c.max == max && c.start_ticks == start_ticks &&
            c.use_ticks == use_ticks)
            return int32_t(i);
    }
    same.push_back(uint32_t(effect_state_.cast_charges.size()));
    effect_state_.cast_charges.push_back(CastChargeSpec{link, start, max, start_ticks, use_ticks});
    return int32_t(effect_state_.cast_charges.size()) - 1;
}

uint32_t World::intern_deferred(const std::string& cmd) {
    for (std::size_t i = 0; i < deferred_cmds_.size(); ++i)
        if (deferred_cmds_[i] == cmd) return uint32_t(i);
    deferred_cmds_.push_back(cmd);
    return uint32_t(deferred_cmds_.size() - 1);
}

std::vector<std::pair<uint32_t, std::string>> World::take_deferred() {
    std::vector<std::pair<uint32_t, std::string>> out;
    for (const auto& [id, o] : deferred_fired_)
        if (o.ability < deferred_cmds_.size()) out.emplace_back(id, deferred_text(deferred_cmds_[o.ability], o.tx, o.ty));
    deferred_fired_.clear();
    return out;
}

bool World::cast_chrono(uint32_t producer, uint32_t caster, Fixed energy_cost, Fixed duration) {
    if (producer >= units_.size() || caster >= units_.size()) return false;
    Unit& c = units_[caster];
    if (c.energy < energy_cost) return false;
    c.energy = c.energy - energy_cost;
    units_[producer].chrono_timer = duration;
    return true;
}

bool World::spend_build_charge(uint32_t id) {
    if (id >= units_.size()) return false;
    Unit& u = units_[id];
    if (!u.alive || u.build_charges <= 0 || u.build_cd.raw() > 0) return false;
    --u.build_charges;
    u.build_cd = u.build_cd_use;
    return true;
}

bool World::spend_energy(uint32_t id, Fixed amount) {
    if (id >= units_.size()) return false;
    Unit& u = units_[id];
    if (u.energy < amount) return false;
    u.energy = u.energy - amount;
    return true;
}

bool World::spend_life(uint32_t id, Fixed amount) {
    if (id >= units_.size()) return false;
    Unit& u = units_[id];
    if (u.hp <= amount) return false;
    u.hp = u.hp - amount;
    u.life_paid = u.life_paid + amount;
    return true;
}

Fixed World::ability_cooldown_left(uint32_t caster, int32_t slot) const {
    if (caster >= units_.size()) return Fixed();
    for (const auto& e : units_[caster].ability_cd)
        if (e.first == slot) return e.second;
    for (const auto& d : units_[caster].defer_cd)
        if (d.slot == slot) return d.duration;
    return Fixed();
}

void World::arm_cast_cooldown(Unit& u, uint32_t abil_ix, Fixed dur) {
    if (dur.raw() <= 0) return;
    if (!defer_cooldown_old() && abil_ix < abilities_.size() && abilities_[abil_ix].defer_cooldown) {
        for (const auto& d : u.defer_cd)
            if (d.slot == int32_t(abil_ix)) return;
        Unit::DeferredCooldown d;
        d.slot = int32_t(abil_ix);
        d.duration = dur;
        d.wait = 2;
        u.defer_cd.push_back(d);
        return;
    }
    arm_ability_cooldown(u.id, int32_t(abil_ix), dur);
}

void World::arm_ability_cooldown(uint32_t caster, int32_t slot, Fixed dur) {
    if (caster >= units_.size() || dur.raw() <= 0) return;
    auto& cds = units_[caster].ability_cd;
    for (auto& e : cds)
        if (e.first == slot) { e.second = dur; return; }
    auto pos = cds.begin();
    while (pos != cds.end() && pos->first < slot) ++pos;
    cds.insert(pos, {slot, dur});
}

bool World::set_cloak(uint32_t id, bool engage) {
    if (id >= units_.size()) return false;
    Unit& u = units_[id];
    if (engage && u.energy.raw() <= 0 && !u.cloak_free) return false;
    u.cloaked = engage;
    return u.cloaked;
}

int32_t World::charge_pool_count(int32_t player, const std::string& link, int32_t start, int32_t max, int start_ticks,
                          int use_ticks) const {
    int32_t count = std::min(start, max);
    int next = count < max && use_ticks > 0 ? 0 : -1;
    if (const ChargePool* p = find_charge_pool(player, link)) {
        count = p->count;
        max = p->max;
        use_ticks = p->use_ticks;
        next = p->next_tick;
    } else if (next == 0) {
        next = charge_link_birth(link) + start_ticks;
    }
    for (; next >= 0 && next <= tick_; next = count < max && use_ticks > 0 ? next + use_ticks : -1) ++count;
    return count;
}

bool World::charge_pool_take(int32_t player, const std::string& link, int32_t start, int32_t max, int start_ticks,
                      int use_ticks, int32_t n) {
    ChargePool* p = &open_charge_pool(player, link, start, max, start_ticks, use_ticks);
    advance_charge_pool(*p, tick_);
    if (p->count < n) return false;
    const bool was_full = p->next_tick < 0;
    p->count -= n;
    if (was_full && p->count < p->max && p->use_ticks > 0) p->next_tick = tick_ + p->use_ticks;
    return true;
}

bool World::unit_pool_stays(const ChargePool& p) {
    static const bool kOld = std::getenv("OMC_UNIT_CHARGE_OWNER_OLD") != nullptr;
    return !kOld && p.unit != kNoTarget;
}

int32_t World::charge_pool_owner(const ChargePool& p) const {
    return unit_pool_stays(p) && p.unit < units_.size() ? units_[p.unit].player : p.player;
}

const ChargePool* World::find_charge_pool(int32_t player, const std::string& link) const {
    const auto held = effect_state_.charge_index.find(link);
    if (held == effect_state_.charge_index.end()) return nullptr;
    for (const uint32_t i : held->second)
        if (const ChargePool& p = effect_state_.charge_pools[i]; p.player == player || unit_pool_stays(p)) return &p;
    return nullptr;
}

namespace {

uint32_t charge_link_unit(const std::string& link) {
    const std::size_t at = link.rfind('#');
    if (at == std::string::npos || at + 1 == link.size() || link.find_first_not_of("0123456789", at + 1) != std::string::npos) return kNoTarget;
    return uint32_t(std::strtoul(link.c_str() + at + 1, nullptr, 10));
}

}

int World::charge_link_birth(const std::string& link) const {
    static const bool kOld = std::getenv("OMC_UNIT_CHARGE_BIRTH_OLD") != nullptr;
    const uint32_t unit = kOld ? kNoTarget : charge_link_unit(link);
    return unit < units_.size() ? units_[unit].air_onset_tick : 0;
}

ChargePool& World::open_charge_pool(int32_t player, const std::string& link, int32_t start, int32_t max, int start_ticks,
                                    int use_ticks) {
    if (ChargePool* p = find_charge_pool_mut(player, link)) return *p;
    effect_state_.charge_index[link].push_back(uint32_t(effect_state_.charge_pools.size()));
    effect_state_.charge_pools.push_back(fresh_charge_pool(player, link, start, max, start_ticks, use_ticks));
    return effect_state_.charge_pools.back();
}

ChargePool World::fresh_charge_pool(int32_t player, const std::string& link, int32_t start, int32_t max,
                                    int start_ticks, int use_ticks) const {
    ChargePool p;
    p.player = player;
    p.link = link;
    p.max = max;
    p.count = start < max ? start : max;
    p.use_ticks = use_ticks;
    p.next_tick = (p.count < max && use_ticks > 0) ? charge_link_birth(link) + start_ticks : -1;
    p.unit = charge_link_unit(link);
    return p;
}

void World::advance_charge_pool(ChargePool& p, int now) {
    while (p.next_tick >= 0 && p.next_tick <= now) {
        ++p.count;
        p.next_tick = (p.count < p.max && p.use_ticks > 0) ? p.next_tick + p.use_ticks : -1;
    }
}

bool World::root_is_point_cast(EffectRef root, int depth) const {
    if (depth > kMaxEffectDepth || root < 0 || root >= EffectRef(effects_.size())) return false;
    const EffectNode& n = effects_[root];
    if (is_point_self(n.kind)) return true;
    if (n.kind == EffectKind::LaunchMissile)
        return n.missile_impact_loc == 1 || n.missile_impact_loc == 3;
    if (n.kind == EffectKind::Set && !n.children.empty())
        return root_is_point_cast(n.children[0], depth + 1);
    return false;
}

}
