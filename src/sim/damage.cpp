#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/sim/transport.hpp"
#include "omc/sim/build.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/combat.hpp"
#include "omc/sim/effect_shares.hpp"
#include "omc/sim/weapon.hpp"

namespace omc::sim {

namespace {

bool fatal_answer_old() {
    static const bool old = std::getenv("OMC_FATAL_ANSWER_OLD") != nullptr;
    return old;
}

bool takes_fatal(const World& world, const Unit& u, const BehaviorInstance& b, std::uint8_t kind) {
    return b.resp_fatal && !b.switched_off && !b.resp_missed && b.resp_fraction.raw() != Fixed::from_int(1).raw() && (b.resp_kinds & kind) &&
           (b.permanent || b.timer.raw() > 0) && (!(b.innate || b.innate_full) || world.innate_enabled(u, b));
}

Fixed answered_spell(const World& world, const Unit& u, Fixed dmg, std::uint8_t kind) {
    static const bool old = std::getenv("OMC_SPELL_RESPONSE_OLD") != nullptr;
    if (old || dmg.raw() <= 0) return dmg;
    Fixed less, part = Fixed::from_int(1);
    for (const BehaviorInstance& b : u.behaviors) {
        if (b.switched_off || b.resp_missed || !(b.resp_kinds & kind) || !(b.permanent || b.timer.raw() > 0) || ((b.innate || b.innate_full) && !world.innate_enabled(u, b))) continue;
        if (Fixed() - b.resp_amount > less) less = Fixed() - b.resp_amount;
        if (!b.resp_fatal) part = part * b.resp_fraction;
    }
    if (less.raw() > 0) dmg = dmg - less > min_damage() ? dmg - less : min_damage();
    return dmg * part;
}

}

int32_t World::add_persistent(PersistentInstance p) {
    const bool defer_for_validators = !p.pval_roots.empty() && p.offsets.empty();
    if (events_.presentation_log && p.present_tag != 0) {
        const bool has_src = p.source < units_.size();
        p.present_id = log_presentation(p.present_tag, false, 0, p.source, p.target, has_src ? units_[p.source].x : p.x,
                                        has_src ? units_[p.source].y : p.y, p.x, p.y, p.owner);
    }
    if (effect_state_.persist_step_depth > 0 && effect_state_.persistents.size() == effect_state_.persistents.capacity()) {
        effect_state_.persist_overflow.emplace_back(std::move(p), effect_state_.apply_persistent_now && !defer_for_validators);
        effect_state_.apply_persistent_now = false;
        return int32_t(effect_state_.persistents.size() + effect_state_.persist_overflow.size()) - 1;
    }
    effect_state_.persistents.push_back(p);
    if (effect_state_.apply_persistent_now) {
        effect_state_.apply_persistent_now = false;
        if (!defer_for_validators) step_persistents(Fixed(), effect_state_.persistents.size() - 1);
    }
    return int32_t(effect_state_.persistents.size()) - 1;
}

void RuleAccess::roll_responses(World& w, Unit& t, std::uint8_t kind) {
    for (BehaviorInstance& b : t.behaviors) {
        if (b.resp_chance >= kAlways) continue;
        b.resp_missed = !(b.resp_kinds & kind) || b.switched_off || (!b.permanent && b.timer.raw() <= 0) ||
                        !w.innate_enabled(t, b) || std::int32_t(w.rng_.below(std::uint32_t(kAlways))) >= b.resp_chance;
    }
}

Fixed RuleAccess::response_fraction(const World& w, const Unit& t, std::uint8_t kind, bool fatal) {
    static const bool kOld = std::getenv("OMC_RESP_FRACTION_OLD") != nullptr;
    const Fixed whole = Fixed::from_int(1);
    Fixed part = whole;
    if (kOld) return part;
    for (const BehaviorInstance& b : t.behaviors)
        if (b.resp_fatal == fatal && !b.switched_off && !b.resp_missed && b.resp_fraction != whole && (b.resp_kinds & kind) &&
            (b.permanent || b.timer.raw() > 0) && (!(b.innate || b.innate_full) || w.innate_enabled(t, b)))
            part = part * b.resp_fraction;
    return part;
}

void World::apply_spell_damage(uint32_t target, Fixed dmg, uint32_t caster, Fixed armor_reduction,
                               bool reveals_attacker, std::uint8_t damage_kind, std::uint8_t death_code) {
    if (target >= units_.size()) return;
    Unit& t = units_[target];
    if (!t.alive) return;
    note_combat(t.player);
    if (caster < units_.size()) note_combat(units_[caster].player);
    if (RuleAccess::unharmed(*this, t)) return;
    if (damage_kind != kDamageKindSpell && dmg.raw() > 0) {
        const std::uint8_t sk = combat_.hit_kind;
        combat_.hit_kind = damage_kind;
        const std::uint8_t sd = combat_.firing_death;
        if (death_code != 0) combat_.firing_death = death_code;
        apply_weapon_hit(target, dmg, 0, Fixed(), caster, armor_reduction, reveals_attacker);
        combat_.firing_death = sd;
        combat_.hit_kind = sk;
        return;
    }
    const Fixed vitals_before = t.hp + t.shields, attempted = dmg;
    const bool barrier_was_up = t.barrier.raw() > 0;
    (void)armor_reduction;
    RuleAccess::roll_responses(*this, t, damage_kind);
    dmg = answered_spell(*this, t, dmg, damage_kind) * t.dmg_fraction;
    if (dmg.raw() > 0) dmg = response_clamp(t, dmg, damage_kind);
    if (dmg.raw() > 0 && dmg < min_damage()) dmg = min_damage();
    if (!fatal_answer_old() && dmg >= t.barrier + t.shields + t.hp) {
        const Fixed asked = dmg;
        for (const BehaviorInstance& b : t.behaviors)
            if (takes_fatal(*this, t, b, damage_kind)) dmg = dmg * b.resp_fraction;
        if (dmg < asked && dmg < t.barrier + t.shields + t.hp) answer_fatal(t, damage_kind);
    }
    if (t.barrier.raw() > 0 && dmg.raw() > 0) {
        if (dmg <= t.barrier) {
            t.barrier = t.barrier - dmg;
            dmg = Fixed();
        } else {
            dmg = dmg - t.barrier;
            t.barrier = Fixed();
        }
    }
    if (t.shields.raw() > 0) {
        if (t.shields >= dmg) {
            t.shields = t.shields - dmg;
            dmg = Fixed();
        } else {
            dmg = dmg - t.shields;
            t.shields = Fixed();
        }
    }
    if (dmg.raw() > 0) t.hp = t.hp - dmg;
    if (t.hp.raw() > 0 && t.barrier_max.raw() > 0 && t.barrier_cd.raw() == 0 && !barrier_was_up &&
        (t.hp + t.shields) < vitals_before) {
        t.barrier = t.barrier_max;
        t.barrier_cd = t.barrier_cd_max;
        t.barrier_t = t.barrier_dur;
    }
    if (t.hp.raw() <= 0 && t.alive) {
        t.alive = false;
        if (death_code != 0) t.death_code = death_code;
        if (caster < units_.size() && units_[caster].alive) award_kill_xp(units_[caster], t.kill_xp);
        tap_death(target, caster);
        emit_death_reveal(t, caster);
    }
    DamageTap::note(*this, target, caster, vitals_before, attempted, kDamageKindSpell);
    note_shield_hit(t, vitals_before);
    record_flee_trigger(t, caster, vitals_before, reveals_attacker);
    on_unit_damaged(t, vitals_before);
}

void World::apply_weapon_hit(uint32_t target, Fixed base, uint32_t bonus_attr, Fixed bonus_amount,
                             uint32_t attacker, Fixed armor_reduction, bool reveals_attacker) {
    if (target >= units_.size()) return;
    Unit& t = units_[target];
    note_combat(t.player);
    if (attacker < units_.size()) note_combat(units_[attacker].player);
    if (!t.alive) return;
    if (RuleAccess::unharmed(*this, t)) return;
    RuleAccess::roll_responses(*this, t, combat_.hit_kind);
    Fixed resp;
    for (const BehaviorInstance& bi : t.behaviors)
        if (!bi.switched_off && !bi.resp_missed && bi.timer.raw() > 0 && (bi.resp_kinds & combat_.hit_kind) && bi.resp_amount.raw() < 0 && -bi.resp_amount > resp &&
            (!bi.innate_full || innate_enabled(t, bi)))
            resp = -bi.resp_amount;
    const Fixed own_armor = (t.constructing && t.armor_disabled_constructing) ? Fixed() : t.armor;
    Defender d{t.hp, t.shields, own_armor + behavior_armor(t, false), t.damage_reduction + t.aura_reduction + resp};
    d.shield_armor = t.shield_armor + behavior_armor(t, true);
    d.attributes = t.attributes;
    d.dmg_fraction = t.dmg_fraction;
    const Fixed whole = Fixed::from_int(1);
    const Fixed fatal_fraction = RuleAccess::response_fraction(*this, t, combat_.hit_kind, true);
    d.dmg_fraction = d.dmg_fraction * RuleAccess::response_fraction(*this, t, combat_.hit_kind, false);
    d.dmg_clamp_max = t.dmg_clamp_max;
    d.dmg_minimum = t.dmg_minimum;
    d.barrier = t.barrier;
    for (const BehaviorInstance& bi : t.behaviors)
        if (!bi.switched_off && !bi.resp_missed && (bi.resp_clamp_min.raw() > 0 || bi.resp_clamp_max.raw() > 0) && (bi.resp_kinds & combat_.hit_kind) &&
            (bi.permanent || bi.timer.raw() > 0) && (!bi.innate || innate_enabled(t, bi))) {
            d.resp_min = bi.resp_min;
            d.resp_clamp_min = bi.resp_clamp_min;
            d.resp_clamp_max = bi.resp_clamp_max;
            break;
        }
    const bool barrier_was_up = t.barrier.raw() > 0;
    const Fixed vitals_before = t.hp + t.shields;
    const Weapon blow{base, Fixed(), bonus_attr, bonus_amount, armor_reduction};
    bool answered = false;
    if (fatal_fraction.raw() != whole.raw()) {
        Defender unanswered = d;
        apply_hit(blow, unanswered);
        answered = unanswered.life.raw() <= 0;
        if (answered) d.dmg_fraction = d.dmg_fraction * fatal_fraction;
    }
    const bool whole_blow = answered && fatal_fraction.raw() == 0 && !fatal_answer_old();
    if (!whole_blow) apply_hit(blow, d);
    if (answered && d.life.raw() > 0 && !fatal_answer_old()) answer_fatal(t, combat_.hit_kind);
    t.hp = d.life;
    t.shields = d.shields;
    t.barrier = d.barrier;
    if (t.hp.raw() > 0 && t.barrier_max.raw() > 0 && t.barrier_cd.raw() == 0 && !barrier_was_up &&
        (t.hp + t.shields) < vitals_before) {
        t.barrier = t.barrier_max;
        t.barrier_cd = t.barrier_cd_max;
        t.barrier_t = t.barrier_dur;
    }
    if (t.hp.raw() <= 0 && t.alive) {
        t.alive = false;
        t.death_code = combat_.firing_death;
        if (attacker < units_.size() && units_[attacker].alive) award_kill_xp(units_[attacker], t.kill_xp);
        tap_death(target, attacker);
        emit_death_reveal(t, attacker);
    }
    DamageTap::note(*this, target, attacker, vitals_before, base + (bonus_attr != 0 && (t.attributes & bonus_attr) != 0 ? bonus_amount : Fixed()),
                    combat_.hit_kind);
    note_shield_hit(t, vitals_before);
    record_flee_trigger(t, attacker, vitals_before, reveals_attacker);
    on_unit_damaged(t, vitals_before);
}

void World::record_flee_trigger(Unit& t, uint32_t attacker, Fixed vitals_before,
                                bool reveals_attacker) {
    if (t.alive && t.flees_when_attacked && (t.hp + t.shields) < vitals_before &&
        attacker < units_.size() && units_[attacker].alive && units_[attacker].player >= 0 &&
        units_[attacker].player != t.player)
        t.flee_from = attacker;
    if ((t.hp + t.shields) >= vitals_before || attacker >= units_.size()) return;
    Unit& a = units_[attacker];
    if (!a.alive || a.player < 0 || are_allied(a.player, t.player)) return;
    last_progress_tick_ = tick_;
    if (RuleAccess::answers_shot(*this, t, attacker)) issue(t.id, Order{OrderType::Attack, Fixed(), Fixed(), attacker}, false, false);
    if (reveals_attacker && rules_.attack_reveal_time.raw() > 0) {
        a.reveal_to = t.player;
        a.reveal_timer = rules_.attack_reveal_time;
    }
    if (rules_.help_radius.raw() > 0 && t.help_cd.raw() <= 0) {
        static const bool kAcquireLevelOld = std::getenv("OMC_ACQUIRE_LEVEL_OLD") != nullptr;
        t.help_cd = rules_.help_period;
        const Fixed r2 = rules_.help_radius * rules_.help_radius;
        for (size_t k_o = 0, n_o = scan_count(); k_o < n_o; ++k_o) {
            Unit& o = units_[scan_id(k_o)];
            if (!o.alive || o.id == t.id || o.id == attacker || !are_allied(o.player, t.player)) continue;
            if (!o.orders.empty() || o.target != kNoTarget || o.is_worker || o.flees_when_attacked ||
                (o.idle_hold && !kAcquireLevelOld))
                continue;
            if (hidden_from(o.player, a)) continue;
            if (o.wpn_range.raw() <= 0 || o.loaded) continue;
            const Fixed dx = o.x - t.x, dy = o.y - t.y;
            if (dx * dx + dy * dy > r2) continue;
            if (issue(o.id, Order{OrderType::Attack, Fixed(), Fixed(), attacker}, false, false) && !o.orders.empty()) o.orders.back().called = true;
        }
    }
}

Fixed World::heal_unit(uint32_t id, Fixed amount) {
    if (id >= units_.size() || amount.raw() <= 0) return Fixed();
    Unit& u = units_[id];
    if (!u.alive || u.hp >= u.hp_max) return Fixed();
    Fixed heal = amount;
    const Fixed missing = u.hp_max - u.hp;
    if (heal > missing) heal = missing;
    u.hp = u.hp + heal;
    return heal;
}

void World::emit_death_reveal(const Unit& victim, uint32_t killer) {
    if (stat_sink_) stat_sink_->on_kill(victim.id, killer);
    if (!rules_.death_reveal_enabled || killer >= units_.size()) return;
    const int32_t p = units_[killer].player;
    if (p < 0) return;
    map_.death_reveal.drop(p, victim.x, victim.y, victim.death_reveal_radius,
                       Fixed::from_int(kDeathRevealDurationSec));
}

void World::award_kill_xp(Unit& killer, int64_t victim_xp) {
    if (killer.kills < 0x7fffffff) ++killer.kills;
    if (killer.vet_index < 0 || killer.vet_index >= int32_t(vet_defs_.size()) ||
        victim_xp <= 0)
        return;
    const VeterancyDef& d = vet_defs_[killer.vet_index];
    killer.xp += (victim_xp * d.xp_fraction.raw()) >> Fixed::kShift;
    while (killer.level < d.max_level() &&
           killer.xp >= d.xp_threshold[killer.level + 1]) {
        int from = killer.level, to = killer.level + 1;
        Fixed dlife = d.cum_life[to] - d.cum_life[from];
        Fixed ddmg = d.cum_damage[to] - d.cum_damage[from];
        killer.hp_max = killer.hp_max + dlife;
        killer.hp = killer.hp + dlife;
        killer.wpn_damage = killer.wpn_damage + ddmg;
        killer.level = to;
    }
}

struct World::Persisting {
    World& world;
    const Fixed dt;
    const size_t i;
    PersistentInstance& p;

    struct Pulse {
        Fixed cx, cy;
        int32_t period_index;
        std::uint32_t period_marker;
        Fixed period_radius;
    };

    EffectContext at_place() const {
        EffectContext ectx;
        ectx.frames[0] = p.frames[0];
        ectx.frames[1] = p.frames[1];
        ectx.source = p.source;
        ectx.target = p.target;
        ectx.missile = p.missile;
        ectx.cast_x = p.x;
        ectx.cast_y = p.y;
        ectx.has_cast_point = true;
        ectx.origin = p.owner;
        ectx.sx = ectx.tx = p.x;
        ectx.sy = ectx.ty = p.y;
        return ectx;
    }

    void run_last() {
        const EffectContext ectx = at_place();
        const EffectRef ex = p.expire, fi = p.final_effect;
        EffectContext last = ectx;
        shift_context(p.expire_shift, p.x, p.y, last);
        if (ex >= 0) world.execute_effect(ex, last);
        if (fi >= 0) world.execute_effect(fi, ectx);
    }

    void remove() {
        if (world.events_.presentation_log && world.effect_state_.persistents[i].present_tag != 0) {
            const PersistentInstance& q = world.effect_state_.persistents[i];
            const bool has_src = q.source < world.units_.size();
            world.log_presentation(q.present_tag, true, q.present_id, q.source, q.target, has_src ? world.units_[q.source].x : q.x,
                             has_src ? world.units_[q.source].y : q.y, q.x, q.y, q.owner);
        }
        world.effect_state_.persistents.erase(world.effect_state_.persistents.begin() + i);
    }

    bool finish() {
        if (!p.expire_done && (p.expire >= 0 || p.final_effect >= 0)) {
            p.expire_delay = p.expire_delay - dt;
            if (p.expire_delay.raw() > 0) {
                return true;
            }
            p.expire_done = true;
            run_last();
        }
        remove();
        return false;
    }

    void next_period() {
        if (!p.period_seq.empty()) {
            const std::size_t nk = std::min(std::size_t(p.applied) + 1, p.period_seq.size() - 1);
            p.timer = p.timer + p.period_seq[nk];
        } else {
            p.timer = p.timer + p.period;
        }
        if (!p.periodic_seq.empty()) p.periodic = p.periodic_seq[std::min(std::size_t(p.applied), p.periodic_seq.size() - 1)];
    }

    void run_initial() {
        const EffectRef ini = p.initial_deferred;
        p.initial_deferred = kNoEffect;
        EffectContext ectx = at_place();
        shift_context(p.initial_shift, p.x, p.y, ectx);
        if (p.first_index >= 0) ectx.marker = p.marker;
        world.execute_effect(ini, ectx);
    }

    bool follow() {
        if (!world.units_[p.follow].alive) {
            p.count = 0;
            if (!persist_end_old()) p.expire_done = true;
            if (p.final_effect >= 0) world.execute_effect(p.final_effect, at_place());
            return false;
        }
        p.x = world.units_[p.follow].x;
        p.y = world.units_[p.follow].y;
        return true;
    }

    bool still_valid() {
        EffectContext vctx;
        vctx.source = p.source;
        vctx.target = p.target;
        vctx.missile = p.missile;
        vctx.origin = p.owner;
        vctx.sx = vctx.tx = p.x;
        vctx.sy = vctx.ty = p.y;
        static const bool kLockOnOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
        if (!kLockOnOld && p.source < world.units_.size()) {
            vctx.sx = world.units_[p.source].x;
            vctx.sy = world.units_[p.source].y;
        }
        bool ok = true;
        for (const std::uint16_t r : p.pval_roots)
            if (!world.validator_passes(p.pval, r, vctx)) { ok = false; break; }
        if (ok) return true;
        p.count = 0;
        p.expire_done = true;
        const EffectRef fi = p.final_effect;
        if (fi >= 0) world.execute_effect(fi, vctx);
        return false;
    }

    Pulse next_pulse() const {
        Fixed cx = p.x, cy = p.y;
        if (!p.offsets.empty()) {
            const size_t k = p.offsets_repeat                       ? size_t(p.applied) % p.offsets.size()
                             : size_t(p.applied) < p.offsets.size() ? size_t(p.applied)
                                                                    : p.offsets.size() - 1;
            const Fixed ox = p.offsets[k].first, oy = p.offsets[k].second;
            cx = p.x + ox * p.face_x - oy * p.face_y;
            cy = p.y + ox * p.face_y + oy * p.face_x;
        }
        const int32_t period_index = p.first_index < 0 ? 0 : p.first_index + p.applied;
        const std::uint32_t period_marker = p.marker;
        const Fixed period_radius = p.radius + p.radius_bonus * Fixed::from_int(period_index);
        return {cx, cy, period_index, period_marker, period_radius};
    }

    void run_at_point(const Pulse& pulse) {
        EffectContext pctx;
        pctx.source = p.source;
        pctx.target = p.target;
        pctx.missile = p.missile;
        pctx.origin = p.owner;
        pctx.sx = pctx.tx = p.x;
        pctx.sy = pctx.ty = p.y;
        pctx.cast_x = p.x;
        pctx.cast_y = p.y;
        pctx.has_cast_point = true;
        pctx.marker = p.marker;
        pctx.period_index = pulse.period_index;
        if (!p.offsets.empty()) {
            pctx.tx = pctx.cast_x = pulse.cx;
            pctx.ty = pctx.cast_y = pulse.cy;
        }
        if (!p.offsets.empty() || p.keeps_frames) {
            pctx.frames[0] = p.frames[0];
            pctx.frames[1] = p.frames[1];
        }
        world.execute_effect(p.periodic, pctx);
    }

    bool affects(const Unit& u) const {
        if (!u.alive || world.out_of_area(u)) return false;
        if (!rocks_fit(p.rocks, u)) return false;
        if (p.affiliation != 0) {
            std::uint8_t rel = 0;
            if (u.player == p.owner) rel = 2;
            else if (u.player < 0) rel = 16;
            else if (world.are_allied(u.player, p.owner)) rel = 4;
            else rel = 8;
            if ((p.affiliation & rel) == 0) return false;
            if (p.excludes_structure && (u.attributes & kAttrStructure)) return false;
        } else if (p.allies ? !world.are_allied(u.player, p.owner) : u.player == p.owner) {
            return false;
        }
        return true;
    }

    void run_on_unit(const Unit& u, const Pulse& pulse) {
        static const bool kPersistSourceOld = std::getenv("OMC_PERSIST_SOURCE_OLD") != nullptr;
        EffectContext ctx;
        ctx.source = kNoTarget;
        ctx.target = u.id;
        ctx.origin = p.owner;
        ctx.period_index = pulse.period_index;
        if (p.radius_bonus.raw() > 0 || p.first_index >= 0) ctx.marker = pulse.period_marker;
        if (!kPersistSourceOld) {
            ctx.source = p.source;
            ctx.frames[0] = p.frames[0];
            ctx.frames[1] = p.frames[1];
            ctx.sx = pulse.cx;
            ctx.sy = pulse.cy;
            ctx.tx = u.x;
            ctx.ty = u.y;
            ctx.cast_x = p.x;
            ctx.cast_y = p.y;
            ctx.has_cast_point = true;
        }
        world.execute_effect(p.periodic, ctx);
    }

    void damage(Unit& u) {
        if (RuleAccess::player_unharmed(world, u.player)) return;
        const Fixed vitals_before = u.hp + u.shields;
        Fixed dmg = p.amount;
        world.note_shield_hit(u, u.hp + u.shields + Fixed::from_raw(1));
        if (u.shields.raw() > 0) {
            if (u.shields >= dmg) {
                u.shields = u.shields - dmg;
                dmg = Fixed();
            } else {
                dmg = dmg - u.shields;
                u.shields = Fixed();
            }
        }
        if (dmg.raw() > 0) u.hp = u.hp - dmg;
        if (u.hp.raw() <= 0 && u.alive) {
            u.alive = false;
            world.tap_death(u.id, p.source, p.owner);
            if (world.stat_sink_) world.stat_sink_->on_kill(u.id, p.source);
            static const bool kFlatSourceOld = std::getenv("OMC_PERSIST_SOURCE_OLD") != nullptr;
            if (!kFlatSourceOld && p.source < world.units_.size() && p.source != u.id && world.units_[p.source].alive)
                world.award_kill_xp(world.units_[p.source], u.kill_xp);
        }
        DamageTap::note(world, u.id, p.source, p.owner, vitals_before, p.amount, kDamageKindSpell);
    }

    void pulse_units(const Pulse& pulse) {
        for (size_t k_u = 0, n_u = world.scan_count(); k_u < n_u; ++k_u) {
            Unit& u = world.units_[world.scan_id(k_u)];
            if (!affects(u)) continue;
            const Fixed dx = u.x - pulse.cx, dy = u.y - pulse.cy;
            const Fixed reach = pulse.period_radius + u.radius;
            if (dx * dx + dy * dy > sq(reach)) continue;
            if (p.periodic >= 0) run_on_unit(u, pulse);
            else if (p.amount.raw() > 0) damage(u);
            if (p.on_hit.timer.raw() > 0) world.add_behavior(u.id, p.on_hit);
        }
    }

    bool run() {
        if (p.count <= 0 && p.initial_deferred < 0) return finish();
        if (p.weapon_hold && p.source < world.units_.size() && world.units_[p.source].script_paused) return true;
        p.timer = p.timer - dt;
        if (p.timer.raw() > 0) return true;
        if (p.initial_deferred >= 0 && !p.period_seq.empty() && !persist_first_old()) p.timer = p.timer + p.period_seq[0];
        else next_period();
        if (p.initial_deferred >= 0) {
            run_initial();
            return false;
        }
        for (bool again = true; again;) {
            again = next_pulse_at_once();
            if (!pulse_now()) return true;
            again = (again || overdue()) && p.count > 0;
            if (again) next_period();
        }
        return true;
    }

    bool overdue() const {
        static const bool kOld = std::getenv("OMC_PERSIST_TICK_OLD") != nullptr;
        if (kOld || p.timer.raw() > 0) return false;
        return (p.period_seq.empty() ? p.period : p.period_seq[std::min(std::size_t(p.applied), p.period_seq.size() - 1)]).raw() > 0;
    }

    bool next_pulse_at_once() const {
        static const bool kOld = std::getenv("OMC_PERSIST_ZERO_PERIOD_OLD") != nullptr;
        constexpr std::int32_t kMostAtOnce = 64;
        if (kOld || p.period_seq.empty() || p.count > kMostAtOnce) return false;
        return p.period_seq[std::min(std::size_t(p.applied) + 1, p.period_seq.size() - 1)].raw() == 0;
    }

    bool pulse_now() {
        if (p.missile != 0 && !world.missile_flying(p.missile)) {
            p.count = 0;
            p.expire_done = true;
            if (p.final_effect >= 0 && !persist_end_old()) world.execute_effect(EffectRef(p.final_effect), at_place());
            return false;
        }
        if (p.follow < world.units_.size() && !follow()) return false;
        if (!p.pval_roots.empty() && !still_valid()) return false;
        const Pulse pulse = next_pulse();
        if (p.silent_end && p.count == 1) p.silent_end = false;
        else if (p.periodic >= 0 && p.radius.raw() <= 0 && p.radius_bonus.raw() <= 0) run_at_point(pulse);
        else pulse_units(pulse);
        p.count -= 1;
        p.applied += 1;
        if (p.count <= 0 && !p.expire_done && p.expire_delay.raw() <= 0 &&
            (p.expire >= 0 || p.final_effect >= 0)) {
            p.expire_done = true;
            run_last();
        }
        return true;
    }
};

void World::step_persistents(Fixed dt, size_t only) {
    ++effect_state_.persist_step_depth;
    for (size_t i = (only == kAllPersistents ? 0 : only); i < effect_state_.persistents.size();) {
        if (effect_state_.persist_step_depth == 1 && effect_state_.persistents.capacity() < effect_state_.persistents.size() + 16)
            effect_state_.persistents.reserve(std::max(effect_state_.persistents.size() + 16, effect_state_.persistents.capacity() * 2));
        if (const PersistentInstance& p = effect_state_.persistents[i]; !channel_wait_old() && (!p.of_weapon || p.weapon_hold) && p.source < units_.size() && !units_[p.source].alive && channel_runs(p))
            RuleAccess::end_channel(*this, p.source, p.weapon_hold);
        const bool next = Persisting{*this, dt, i, effect_state_.persistents[i]}.run();
        if (only != kAllPersistents) break;
        if (next) ++i;
    }
    if (--effect_state_.persist_step_depth == 0 && !effect_state_.persist_overflow.empty()) {
        std::vector<std::pair<PersistentInstance, bool>> late;
        late.swap(effect_state_.persist_overflow);
        for (std::pair<PersistentInstance, bool>& e : late) {
            effect_state_.persistents.push_back(std::move(e.first));
            if (e.second) step_persistents(Fixed(), effect_state_.persistents.size() - 1);
        }
    }
}

bool World::issue(uint32_t id, const Order& o, bool queued, bool player_order, bool trigger_order) {
    if (id >= units_.size()) return false;
    static const bool kBoardOld = std::getenv("OMC_SCRIPT_BOARD_UNAIMED_OLD") != nullptr;
    const bool boards = !kBoardOld && trigger_order && o.type == OrderType::Load;
    if (!boards && o.target < units_.size() && o.target != id && units_[o.target].no_target() &&
        (o.type == OrderType::Attack || o.type == OrderType::Cast || units_[o.target].script_state(kScriptUntargetable)))
        return false;
    const bool rise = player_order && !in_step_ && rising(id);
    const bool park = rise || (queued && player_order && !in_step_ && orders_parked(id));
    if (player_order && units_[id].lift_lock.raw() > 0 && !park &&
        !(queued && o.type == OrderType::Deferred && can_wait_to_land(id)))
        return false;
    static const bool kBurrowWaitOld = std::getenv("OMC_SCRIPT_QUEUED_MORPH_OLD") != nullptr;
    if (player_order && units_[id].burrow_timer.raw() > 0) {
        if (kBurrowWaitOld || !trigger_order) return false;
        units_[id].last_target_pending = false;
    }
    const Unit* next = queued && trigger_order && units_[id].morph_keep_orders ? spawn_proto(units_[id].morph_proto) : nullptr;
    if (!in_step_ && !units_[id].commandable && !units_[id].flying && !(next && next->commandable) &&
        is_movement_order(o.type))
        return false;
    if (!in_step_ && !trigger_order && uncommandable(units_[id])) return false;
    if (!in_step_ && o.type == OrderType::Cast && abils_disabled(units_[id])) return false;
    if (!in_step_ && order_off(units_[id], o)) return false;
    if (!in_step_ && player_order && o.type == OrderType::Attack && o.target < units_.size() && units_[o.target].alive &&
        attack_too_close(units_[id], units_[o.target])) {
        refuse(units_[id].player, CmdError::TargetIsTooClose);
        return false;
    }
    if (order_sink_ && !in_step_) order_sink_->on_order_from(tick_, id, o, queued, player_order, trigger_order);
    if (events_.event_tap && !in_step_ && events_.tap_orders.size() < 4096) events_.tap_orders.push_back({id, o});
    if (!in_step_ && player_order && is_building_now(id)) {
        if (o.type == OrderType::Idle) {
            detach_builder(id);
            units_[id].orders.clear();
            units_[id].after_build.clear();
            return true;
        }
        if (!queued) units_[id].after_build.clear();
        units_[id].after_build.push_back(o);
        return true;
    }
    if (park) {
        if (!queued) {
            drop_parked(units_[id]);
            units_[id].orders.clear();
        }
        units_[id].after_build.push_back(o);
        units_[id].ever_ordered = true;
        return true;
    }
    detach_builder(id);
    Unit& u = units_[id];
    if (!queued && player_order && o.type == OrderType::Move && u.windup_timer.raw() > 0) {
        const Fixed elapsed = u.windup_total - u.windup_timer;
        if (u.windup_total.raw() <= 0 || elapsed < Fixed::from_double(0.0893)) cancel_windup(u);
    }
    if (!queued && player_order && o.type == OrderType::Move && u.free_shot.timer.raw() > 0 && u.windup_timer.raw() <= 0 &&
        u.free_shot.total - u.free_shot.timer < Fixed::from_double(0.0893))
        cancel_windup(u);
    if (!queued && player_order && o.type == OrderType::Move)
        u.backswing_timer = Fixed();
    static const bool kTransientOld = std::getenv("OMC_CAST_TRANSIENT_OLD") != nullptr;
    if (!kTransientOld && o.type == OrderType::Cast && o.ability < abilities_.size() &&
        (abilities_[o.ability].transient || (!queued && abilities_[o.ability].transient_preferred)) &&
        !u.orders.empty() && u.cast_prep.raw() <= 0) {
        const Order& cur = u.orders.front();
        if (!(cur.type == OrderType::Cast && cur.phase != 0)) {
            u.orders.insert(u.orders.begin(), o);
            if (player_order) u.ever_ordered = true;
            return true;
        }
    }
    const bool prep_protected =
        !queued && player_order &&
        ((u.cast_prep.raw() > 0 && cast_prep_uninterruptible(u)) || cast_phase_uninterruptible(u));
    if (!queued && player_order && u.cast_prep.raw() > 0 && !cast_prep_uninterruptible(u))
        cancel_cast_prep(u);
    if (!queued && !prep_protected && ((player_order && !in_step_) || order_held(id))) drop_parked(u);
    static const bool kLoneCountOld = std::getenv("OMC_LONE_COUNT_OLD") != nullptr;
    if (!kLoneCountOld && !queued && !prep_protected && !u.orders.empty() && !(u.orders.front().tx == o.tx && u.orders.front().ty == o.ty)) u.lone_ticks = 0;
    static const bool kStopCountOld = std::getenv("OMC_LONE_COUNT_STOP_OLD") != nullptr;
    if (!kLoneCountOld && !kStopCountOld && !prep_protected && u.orders.empty()) u.lone_ticks = 0;
    static const bool kInsistOld = std::getenv("OMC_SCRIPT_INSIST_OLD") != nullptr;
    const bool insists = !kInsistOld && trigger_order && !in_step_ && !queued && o.type == OrderType::Move &&
                         (u.orders.empty() ? u.arrived && u.arrive_x == o.tx && u.arrive_y == o.ty
                                           : u.orders.front().type == OrderType::Move && u.orders.front().tx == o.tx && u.orders.front().ty == o.ty);
    if (!queued && !prep_protected) u.orders.clear();
    if (!queued) forget_orders(id);
    if (!queued && !prep_protected && o.type == OrderType::HoldPosition && !hold_glide_old())
        u.stop_slide = u.cur_speed.raw() > 0;
    u.orders.push_back(o);
    u.orders.back().insists = insists;
    if (player_order) u.ever_ordered = true;
    if (player_order && !in_step_ && !leash_order_old()) u.guard_set = false;
    return true;
}

void World::stop(uint32_t id, bool trigger_order) {
    if (id >= units_.size()) return;
    if (!in_step_ && !units_[id].commandable && !units_[id].flying) return;
    if (!in_step_ && !trigger_order && uncommandable(units_[id])) return;
    if (!in_step_ && order_off(units_[id], Order{OrderType::Idle})) return;
    if (order_sink_ && !in_step_) order_sink_->on_stop(tick_, id);
    if (!in_step_ && is_building_now(id)) return;
    static const bool kPrepStopOld = std::getenv("OMC_PREP_STOP_OLD") != nullptr;
    if (!kPrepStopOld && !in_step_ && (cast_prep_uninterruptible(units_[id]) || cast_phase_uninterruptible(units_[id]))) return;
    detach_builder(id);
    cancel_windup(units_[id]);
    units_[id].stop_slide = units_[id].cur_speed.raw() > 0;
    if (!kPrepStopOld && !in_step_ && units_[id].cast_prep.raw() > 0) cancel_cast_prep(units_[id]);
    if (!in_step_) cancel_glide(units_[id]);
    if (!in_step_ || order_held(id)) drop_parked(units_[id]);
    units_[id].orders.clear();
    forget_orders(id);
    if (!in_step_ && !leash_order_old()) {
        units_[id].guard_set = false;
        units_[id].guarding = false;
    }
}

void World::cancel_cast_prep(Unit& u) {
    if (u.cast_prep.raw() <= 0) return;
    const int32_t slot = u.cast_prep_ability;
    u.cast_prep = Fixed();
    u.cast_prep_ability = -1;
    if (slot < 0 || std::size_t(slot) >= abilities_.size()) return;
    const EffectRef cancel = abilities_[std::size_t(slot)].cancel_effect_prep;
    if (cancel < 0) return;
    EffectContext ctx;
    ctx.source = ctx.target = u.id;
    ctx.origin = u.player;
    ctx.sx = ctx.tx = u.x;
    ctx.sy = ctx.ty = u.y;
    const Fixed before = ability_cooldown_left(u.id, slot);
    execute_effect(cancel, ctx);
    const Fixed after = ability_cooldown_left(u.id, slot);
    if (!prep_loss_old() && after > before) {
        auto& cds = u.ability_cd;
        for (std::size_t i = 0; i < cds.size();) {
            if (cds[i].first == slot) cds.erase(cds.begin() + long(i));
            else ++i;
        }
        arm_ability_cooldown(u.id, slot, after - before);
    }
}

void World::on_unit_damaged(const Unit& u, Fixed vitals_before) {
    if (u.hp + u.shields >= vitals_before) return;
    const Fixed lost = vitals_before - (u.hp + u.shields);
    for (const BehaviorInstance& b : u.behaviors)
        if (!b.switched_off && !b.resp_missed && b.fx_resp_handled != kNoEffect && (b.permanent || b.timer.raw() > 0) && (!b.resp_fatal || u.hp.raw() <= 0) &&
            (b.resp_min.raw() <= 0 || lost >= b.resp_min || u.hp.raw() <= 0) && (!b.innate || innate_enabled(u, b)))
            effect_state_.behavior_fx.push_back({b.fx_resp_handled, u.id, b.fx_caster, b.fx_origin, b.fx_px, b.fx_py, b.fx_has_point, 0,
                                               b.resp_fatal && has_owner_need(b)});
}

void World::answer_fatal(const Unit& u, std::uint8_t kind) {
    std::vector<BehaviorFx>& queue = effect_state_.behavior_fx;
    for (const BehaviorInstance& b : u.behaviors)
        if (b.fx_resp_handled != kNoEffect && takes_fatal(*this, u, b, kind) &&
            std::none_of(queue.begin(), queue.end(), [&](const BehaviorFx& f) { return f.ref == b.fx_resp_handled && f.holder == u.id; }))
            queue.push_back({b.fx_resp_handled, u.id, b.fx_caster, b.fx_origin, b.fx_px, b.fx_py, b.fx_has_point});
}

}
