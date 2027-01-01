#include "omc/sim/rule_access.hpp"

#include <algorithm>

#include "omc/sim/behavior_senses.hpp"

namespace omc::sim {

namespace {

bool names(const std::vector<std::uint32_t>& list, std::uint32_t tag) {
    return tag != 0 && std::find(list.begin(), list.end(), tag) != list.end();
}

struct Switcher {
    std::size_t at;
    const BehaviorSwitch* rule;
};

}

void RuleAccess::set_behavior_switches(World& w, BehaviorSwitches table) { w.rules_.behavior_switches = std::move(table); }

void RuleAccess::set_cargo_behavior(World& w, CargoBehaviorOf of) { w.rules_.cargo_behavior = std::move(of); }

bool RuleAccess::own_checks(const World& w, const Unit& u, const BehaviorInstance& b) {
    if (!b.switched_off) return w.innate_enabled(u, b);
    BehaviorInstance probe = b;
    probe.switched_off = false;
    return w.innate_enabled(u, probe);
}

void RuleAccess::turn_behavior(Unit& u, BehaviorInstance& b, bool off) {
    if (b.switched_off == off) return;
    const Fixed one = Fixed::from_int(1);
    b.switched_off = off;
    if (off) {
        if (!b.innate && b.atk_speed_mult.raw() > 0 && b.atk_speed_mult != one) {
            u.atk_speed_mult = u.atk_speed_mult / b.atk_speed_mult;
            b.innate_atk_speed = b.atk_speed_mult;
            b.atk_speed_mult = one;
        }
        if (b.innate_food.raw() == 0) b.innate_food = b.food;
        if (b.innate_life.raw() == 0) b.innate_life = b.life_max;
        b.disabled = true;
        return;
    }
    if (!b.innate && b.innate_atk_speed != one) {
        u.atk_speed_mult = u.atk_speed_mult * b.innate_atk_speed;
        b.atk_speed_mult = b.innate_atk_speed;
        b.innate_atk_speed = one;
    }
    b.disabled = false;
}

void RuleAccess::switch_behaviors(World& w, Unit& u) {
    const BehaviorSwitches& table = w.rules_.behavior_switches;
    if (table.rules.empty() || u.behaviors.empty()) return;
    std::vector<Switcher> switchers;
    bool any_off = false;
    for (std::size_t i = 0; i < u.behaviors.size(); ++i) {
        const BehaviorInstance& b = u.behaviors[i];
        any_off = any_off || b.switched_off;
        const auto it = table.rules.find(b.src);
        if (it == table.rules.end() || b.stripped || (!b.permanent && b.timer.raw() <= 0)) continue;
        if (b.kind != kCastBehaviorKind && b.kind != kCastBehaviorKindControl) continue;
        if ((b.checks_lost && !has_owner_need(b)) || !own_checks(w, u, b)) continue;
        switchers.push_back({i, &it->second});
    }
    if (switchers.empty() && !any_off) return;
    std::vector<char> off(u.behaviors.size(), 0);
    for (int round = 0; round < 4; ++round) {
        bool changed = false;
        for (std::size_t i = 0; i < u.behaviors.size(); ++i) {
            const BehaviorInstance& b = u.behaviors[i];
            if (b.kind != kCastBehaviorKind && b.kind != kCastBehaviorKindControl) continue;
            const auto cls = table.classes.find(b.src);
            const std::uint32_t kind = cls == table.classes.end() ? 0 : cls->second;
            bool down = false, up = false;
            for (const Switcher& s : switchers) {
                if (off[s.at] || u.behaviors[s.at].src == b.src) continue;
                down = down || names(s.rule->link_off, b.src) || names(s.rule->class_off, kind);
                up = up || names(s.rule->link_on, b.src);
            }
            const char want = down && !up;
            changed = changed || want != off[i];
            off[i] = want;
        }
        if (!changed) break;
    }
    bool turned = false;
    for (std::size_t i = 0; i < u.behaviors.size(); ++i) {
        BehaviorInstance& b = u.behaviors[i];
        if (b.switched_off == (off[i] != 0)) continue;
        turn_behavior(u, b, off[i] != 0);
        if (!off[i]) b.disabled = !own_checks(w, u, b);
        turned = true;
    }
    if (!turned) return;
    w.sync_innate_stats(u);
    sync_shields_max(u);
    w.grid_touch(u);
}

std::int32_t RuleAccess::queue_bonus(const World& w, const Unit& u, std::int32_t BehaviorInstance::*part) {
    std::int32_t more = 0;
    for (const BehaviorInstance& b : u.behaviors)
        if (b.*part != 0 && (b.permanent || b.timer.raw() > 0) && (!b.checks_lost || has_owner_need(b)) && w.innate_enabled(u, b))
            more += b.*part;
    return more;
}

void RuleAccess::step_cargo_behaviors(World& w) {
    if (!w.rules_.cargo_behavior) return;
    for (std::size_t i = 0; i < w.units_.size(); ++i) {
        Unit& u = w.units_[i];
        const bool inside = u.alive && u.loaded && !u.magazine_ammo && u.transport_id < w.units_.size();
        const std::uint32_t now = inside ? u.transport_id : kNoTarget;
        if (now == u.cargo_ride) continue;
        for (BehaviorInstance& b : u.behaviors)
            if (b.cargo_given) w.end_behavior(u, b);
        u.behaviors.erase(std::remove_if(u.behaviors.begin(), u.behaviors.end(),
                                         [](const BehaviorInstance& b) { return b.cargo_given; }),
                          u.behaviors.end());
        sync_shields_max(u);
        u.cargo_ride = kNoTarget;
        const EffectRef give = inside ? w.rules_.cargo_behavior(w.units_[now].catalog_id) : kNoEffect;
        if (give < 0 || std::size_t(give) >= w.effects_.size()) continue;
        BehaviorInstance b = w.innate_instance(u, w.effects_[std::size_t(give)]);
        b.innate = false;
        b.cargo_given = true;
        b.caster = now;
        w.add_behavior(u.id, b);
        u.cargo_ride = now;
    }
}

}
