#pragma once

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "omc/sim/combat.hpp"
#include "omc/sim/effect_context.hpp"
#include "omc/sim/fixed_math.hpp"
#include "omc/sim/types.hpp"
#include "omc/sim/world_state.hpp"

namespace omc::sim {

inline bool left_out_of_area(const EffectNode& n, const EffectContext& ctx, std::uint32_t id) {
    if ((n.area_exclude & kExcludeTarget) && id == ctx.target) return true;
    if ((n.area_exclude & kExcludeCaster) && id == ctx.source) return true;
    if ((n.area_exclude & kExcludeSource) && id == (ctx.holder != kNoTarget ? ctx.holder : ctx.source)) return true;
    for (const std::uint32_t tag : n.area_exclude_frames)
        for (const EffectFrame& f : ctx.frames)
            if (f.tag == tag && f.unit == id) return true;
    return false;
}

inline std::pair<Fixed, Fixed> force_shift(const Unit& u, Fixed from_x, Fixed from_y, Fixed amount) {
    const Fixed dx = u.x - from_x, dy = u.y - from_y;
    const Fixed len = isqrt(dx * dx + dy * dy);
    if (len.raw() <= 0) return {};
    const Fixed way = amount < -len ? -len : amount;
    return {dx / len * way, dy / len * way};
}

inline bool leeches(const EffectNode& n) {
    return n.leech_life.raw() != 0 || n.leech_shields.raw() != 0 || n.leech_energy.raw() != 0;
}

inline Fixed vitals_left(const Unit& u) {
    return (u.alive && u.hp.raw() > 0 ? u.hp : Fixed()) + (u.shields.raw() > 0 ? u.shields : Fixed());
}

inline void leech_vitals(const EffectNode& n, Unit& taker, Fixed dealt) {
    if (!taker.alive || dealt.raw() <= 0) return;
    const auto give = [&](Fixed& now, Fixed most, Fixed part) {
        if (part.raw() <= 0 || now >= most) return;
        now = now + dealt * part;
        if (now > most) now = most;
    };
    give(taker.hp, taker.hp_max, n.leech_life);
    give(taker.shields, taker.shields_max, n.leech_shields);
    give(taker.energy, taker.energy_max, n.leech_energy);
}

template <class W> void deal_damage(W& w, const EffectNode& n, const EffectContext& ctx, std::uint32_t target, Fixed dmg) {
    const std::size_t count = w.units().size();
    const bool shares = leeches(n) && target < count && ctx.source < count && target != ctx.source;
    const Fixed before = shares ? vitals_left(w.unit(target)) : Fixed();
    w.apply_spell_damage(target, dmg, ctx.source, n.armor_reduction, !n.damage_hidden, n.damage_kind, n.death_code);
    if (shares) leech_vitals(n, w.unit(ctx.source), before - vitals_left(w.unit(target)));
}

template <class W>
void fold_offsets(const W& w, std::int32_t player, std::uint32_t tag, std::vector<std::pair<Fixed, Fixed>>& offsets) {
    const Fixed have = Fixed::from_int(std::int32_t(offsets.size()));
    const std::int32_t reach = w.effect_field(player, tag, kFieldOffsetCount, 0, have).floor();
    if (std::size_t(reach) > offsets.size()) offsets.resize(std::size_t(reach));
    for (std::size_t k = 0; k < offsets.size() && k < 255; ++k) {
        std::pair<Fixed, Fixed>& at = offsets[k];
        at.second = Fixed() - w.effect_field(player, tag, kFieldOffsetX, std::uint8_t(k), Fixed() - at.second);
        at.first = Fixed() - w.effect_field(player, tag, kFieldOffsetY, std::uint8_t(k), Fixed() - at.first);
    }
}

inline bool shifted(const std::pair<Fixed, Fixed>& by) { return by.first.raw() != 0 || by.second.raw() != 0; }

inline void shift_context(const std::pair<Fixed, Fixed>& by, Fixed x, Fixed y, EffectContext& c) {
    if (!shifted(by)) return;
    c.tx = c.cast_x = x + by.first;
    c.ty = c.cast_y = y + by.second;
    c.has_cast_point = true;
}

template <class W>
void shift_persistent(const W& w, const EffectNode& n, const EffectContext& ctx, PersistentInstance& p, EffectContext& first) {
    if (!shifted(n.persist_initial_shift) && !shifted(n.persist_expire_shift)) return;
    const bool has_source = ctx.source < w.units().size();
    Fixed ax = Fixed::from_int(1), ay;
    if (has_source) fixed_sincos(w.units()[ctx.source].facing, ax, ay);
    const Fixed dx = ctx.tx - (has_source ? w.units()[ctx.source].x : ctx.sx), dy = ctx.ty - (has_source ? w.units()[ctx.source].y : ctx.sy);
    if (const Fixed len = isqrt(dx * dx + dy * dy); len.raw() > 0) {
        ax = dx / len;
        ay = dy / len;
    }
    const auto turned = [&](const std::pair<Fixed, Fixed>& by) {
        return std::pair<Fixed, Fixed>(by.first * ax - by.second * ay, by.first * ay + by.second * ax);
    };
    p.initial_shift = turned(n.persist_initial_shift);
    p.expire_shift = turned(n.persist_expire_shift);
    shift_context(p.initial_shift, p.x, p.y, first);
}

template <class W, class Move, class Then>
void teleport_then(W& w, const EffectNode& n, const EffectContext& ctx, const Move& move, const Then& then) {
    const std::uint32_t id = n.teleport_to_source ? ctx.target : ctx.source;
    if (n.impact == kNoEffect || id >= w.units().size()) return move();
    const Fixed x = w.units()[id].x, y = w.units()[id].y;
    move();
    const Unit& u = w.units()[id];
    if (!u.alive || (u.x == x && u.y == y)) return;
    EffectContext c = ctx;
    c.target = id;
    c.tx = c.cast_x = u.x;
    c.ty = c.cast_y = u.y;
    then(n.impact, c);
}

template <class W> bool start_folded_heal(W& w, const EffectNode& n, const EffectContext& ctx) {
    const Fixed rate = w.effect_field(ctx.origin, n.frame_tag, kFieldHealRate, 0, n.amount);
    const Fixed drain = w.effect_field(ctx.origin, n.frame_tag, kFieldHealDrain, 0, n.heal_drain_factor);
    return w.start_heal(ctx.source, ctx.target, rate, drain, ctx.range, n.heal_vital);
}

inline Fixed other_bonus(const EffectNode& n, std::uint32_t attributes) {
    for (std::size_t k = n.other_bonuses.size(); k-- > 0;)
        if (attributes & n.other_bonuses[k].first) return n.other_bonuses[k].second;
    return {};
}

inline bool strip_shields(Unit& u, Fixed amount) {
    if (!u.alive || u.shields.raw() <= 0 || amount.raw() <= 0) return false;
    u.shields = u.shields < amount ? Fixed() : u.shields - amount;
    return true;
}

inline bool period_count_old() {
    static const bool old = std::getenv("OMC_PERIOD_COUNT_OLD") != nullptr;
    return old;
}

inline bool persist_first_old() {
    static const bool kOld = std::getenv("OMC_PERSIST_FIRST_OLD") != nullptr;
    return kOld;
}

inline bool area_shares_old() {
    static const bool kOld = std::getenv("OMC_AREA_SHARES_OLD") != nullptr;
    return kOld;
}

inline bool invulnerable_strip_old() {
    static const bool kOld = std::getenv("OMC_INVULNERABLE_STRIP_OLD") != nullptr;
    return kOld;
}

inline bool area_order_old() {
    static const bool kOld = std::getenv("OMC_AREA_SHARE_ORDER_OLD") != nullptr;
    return kOld;
}

inline bool channel_wait_old() {
    static const bool kOld = std::getenv("OMC_CHANNEL_WAIT_OLD") != nullptr;
    return kOld;
}

inline bool rocks_fit(std::uint8_t wanted, const Unit& u) { return (wanted & (u.destructible ? 8u : 4u)) == 0; }

inline bool buff_refresh_old() {
    static const bool kOld = std::getenv("OMC_BUFF_REFRESH_OLD") != nullptr;
    return kOld;
}

inline bool persist_end_old() {
    static const bool kOld = std::getenv("OMC_PERSIST_END_OLD") != nullptr;
    return kOld;
}

inline bool channel_runs(const PersistentInstance& p) {
    if (!p.channeled || p.expire_done) return false;
    if (p.count > 0 || p.of_weapon || channel_wait_old()) return p.count > 0;
    return p.initial_deferred >= 0 || (p.expire_delay.raw() > 0 && (p.expire >= 0 || p.final_effect >= 0));
}

inline bool area_marker_old() {
    static const bool kOld = std::getenv("OMC_AREA_MARKER_OLD") != nullptr;
    return kOld;
}

inline void leave_marker(const EffectNode& n, const EffectContext& ctx, Unit& u, std::int64_t now) {
    if (!n.adds_marker || ctx.marker == 0) return;
    u.markers.erase(std::remove_if(u.markers.begin(), u.markers.end(), [now](const Unit::Mark& m) { return m.until != 0 && m.until <= now; }), u.markers.end());
    if (u.markers.size() >= 8) u.markers.erase(u.markers.begin());
    u.markers.push_back({ctx.marker, n.marker_ticks > 0 ? now + n.marker_ticks : 0, n.marker_link});
}

struct MarkAfter {
    const EffectNode& n;
    const EffectContext& ctx;
    std::vector<Unit>& units;
    std::int64_t now;
    ~MarkAfter() {
        if (n.kind != EffectKind::Damage && ctx.target < units.size()) leave_marker(n, ctx, units[ctx.target], now);
    }
};

constexpr std::uint8_t kOwnSide = kAffilSelf | kAffilPlayer | kAffilAlly;

inline bool weapon_strike(const EffectNode& n, const EffectContext& ctx, const std::vector<Unit>& units,
                          Fixed (*bonus)(const Unit&, std::uint32_t), EffectNode& own) {
    if (n.dmg_weapon_tag == 0 || ctx.source >= units.size()) return false;
    const Unit& u = units[ctx.source];
    const bool second = u.wpn2_tag == n.dmg_weapon_tag && u.wpn_tag != n.dmg_weapon_tag;
    const Fixed hits = Fixed::from_int(std::max(1, second ? u.wpn2_hits : u.wpn_hits));
    own = n;
    own.dmg_weapon_tag = 0;
    own.dmg_weapon_amount = false;
    if (second || u.wpn_tag == n.dmg_weapon_tag) {
        static const bool kTwiceOld = std::getenv("OMC_STRIKE_UPGRADE_TWICE_OLD") != nullptr;
        own.dmg_folded = !kTwiceOld;
        own.amount = (second ? u.wpn2_damage : u.wpn_damage) / hits;
        own.wpn_bonus_attr = second ? u.wpn2_bonus_attr : u.wpn_bonus_attr;
        own.wpn_bonus_amount = second ? u.wpn2_bonus_amount : u.wpn_bonus_amount;
    }
    if (n.area_ring_count == 0 && ctx.target < units.size()) own.amount = own.amount + bonus(u, units[ctx.target].attributes) / hits;
    if (u.deals_no_damage) {
        own.amount = own.wpn_bonus_amount = own.shield_bonus = Fixed();
        own.other_bonuses.clear();
    }
    return true;
}

inline Fixed vital_share(const EffectNode& n, const Unit& u) {
    return u.hp * n.dmg_frac_cur_life + u.shields * n.dmg_frac_cur_shields + u.energy * n.dmg_frac_cur_energy +
           u.hp_max * n.dmg_frac_max_life + u.shields_max * n.dmg_frac_max_shields + u.energy_max * n.dmg_frac_max_energy;
}

template <class W> Fixed folded_damage(const W& w, std::int32_t player, const EffectNode& n) {
    return n.dmg_folded ? n.amount : w.effect_field(player, n.frame_tag, kFieldDamage, 0, n.amount);
}

template <class W> Fixed folded_bonus(const W& w, std::int32_t player, const EffectNode& n, std::uint32_t attributes) {
    std::uint32_t pick = attributes & n.wpn_bonus_attr;
    Fixed base = n.wpn_bonus_amount;
    for (std::size_t k = n.other_bonuses.size(); pick == 0 && k-- > 0;) {
        pick = attributes & n.other_bonuses[k].first;
        base = n.other_bonuses[k].second;
    }
    if (n.dmg_folded) return pick != 0 ? base : Fixed();
    const auto fold = [&](std::uint8_t bit, Fixed from) { return w.effect_field(player, n.frame_tag, kFieldDamageBonus, bit, from); };
    Fixed most;
    for (std::uint8_t bit = 0; bit < 32; ++bit) {
        const std::uint32_t mask = std::uint32_t(1) << bit;
        if (pick & mask) return fold(bit, base);
        if (pick == 0 && (attributes & mask)) most = std::max(most, fold(bit, Fixed()));
    }
    return most;
}

template <class W> Fixed direct_damage(const W& w, const EffectNode& n, const EffectContext& ctx) {
    const auto& units = w.units();
    const bool armed = n.dmg_weapon_amount && ctx.source < units.size() && units[ctx.source].wpn_damage.raw() > 0;
    const Fixed plain = armed ? units[ctx.source].wpn_damage : folded_damage(w, ctx.origin, n);
    if (ctx.target >= units.size()) return plain;
    const Unit& t = units[ctx.target];
    Fixed bonus;
    if (armed) {
        if (t.attributes & units[ctx.source].wpn_bonus_attr) bonus = units[ctx.source].wpn_bonus_amount;
    } else if (!n.dmg_weapon_amount || (t.attributes & n.wpn_bonus_attr) != 0) {
        bonus = folded_bonus(w, ctx.origin, n, t.attributes);
    }
    return plain + vital_share(n, t) + bonus;
}

inline bool share_too_small(const EffectNode& n, Fixed dmg) {
    static const bool old = std::getenv("OMC_LIFE_SHARE_KILLS_OLD") != nullptr;
    return !old && dmg < min_damage() && n.amount.raw() == 0 && n.dmg_frac_cur_life.raw() > 0 && n.dmg_frac_cur_life < Fixed::from_int(1);
}

inline Fixed area_amount(const EffectNode& n, const Unit& u, Fixed part, Fixed amount, Fixed bonus) {
    const Fixed plain = amount * part + bonus * part;
    return area_shares_old() ? plain : plain + vital_share(n, u) * part;
}

}
