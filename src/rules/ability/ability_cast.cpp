#include "ability_internal.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "omc/rules/spawn.hpp"
#include "omc/core/env_once.hpp"
#include "omc/sim/effect_shares.hpp"
#include "omc/core/xml.hpp"
#include "omc/data/economy.hpp"
#include "omc/sim/fixed_math.hpp"
#include "omc/sim/weapon.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

namespace {

struct cat_persist_tmp { double radius = 0, period = 0; int count = 0; };

}

static bool reveal_search_old() {
    static const bool old = std::getenv("OMC_SCAN_VISION_OLD") != nullptr;
    return old;
}

static std::optional<AbilityBuild> morph_cast(const data::Catalog& cat, const std::string& abil_id) {
    if (auto m = cat.morph_spec(abil_id)) {
        AbilityBuild b;
        b.def.kind = sim::EffectKind::Morph;
        b.def.duration = Fixed::from_double(m->morph_time);
        b.spawn_unit = m->target;
        if (!m->finish_effect.empty()) {
            if (auto lf = cat.effect_vital_fraction(m->finish_effect, "Life"); lf && *lf > 0)
                b.def.morph_heal_life_frac = Fixed::from_double(*lf);
            if (auto sf = cat.effect_vital_fraction(m->finish_effect, "Shields"); sf && *sf > 0)
                b.def.morph_heal_shield_frac = Fixed::from_double(*sf);
        }
        b.energy_cost = cabil_energy(cat, abil_id);
    b.life_cost = cabil_life(cat, abil_id);
        b.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, b);
        return b;
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> reveal_cast(const data::Catalog& cat, const std::string& abil_id) {
    if (auto rv = cat.reveal_ability(abil_id); rv.found && (reveal_search_old() || rv.search_radius <= 0)) {
        AbilityBuild b;
        b.def.kind = sim::EffectKind::Reveal;
        b.def.radius = Fixed::from_double(rv.search_radius > 0 ? rv.search_radius : rv.reveal_radius);
        b.def.duration = Fixed::from_double(rv.duration);
        if (std::getenv("OMC_REVEAL_EDGE_OLD") == nullptr) {
            const std::string root = cat.cabil_effect_link(abil_id);
            if (!root.empty() && (!cat.actors_on("Effect", root, "Start").empty() || !cat.actors_on("Effect", root, "Stop").empty()))
                b.def.fx_tag = behavior_id_hash(root);
        }
        b.def.reveal_detect = rv.detect;
        if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
            b.def.range = Fixed::parse(*r);
        b.energy_cost = cabil_energy(cat, abil_id);
        b.life_cost = cabil_life(cat, abil_id);
        b.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, b);
        return b;
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> obstacle_cast(const data::Catalog& cat, const std::string& abil_id) {
    if (auto ob = cat.placed_obstacle_spec(abil_id)) {
        if (ob->ok()) {
            AbilityBuild b;
            b.def.kind = sim::EffectKind::CreateUnit;
            b.def.spawn_count = 1;
            b.spawn_unit = ob->unit;
            b.def.spawn_blocks_ground = true;
            b.def.spawn_unit_tag = sim::type_identity(ob->unit);
            b.def.radius = Fixed::from_double(ob->radius);
            b.def.duration = Fixed::from_double(ob->duration);
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty()) b.def.range = Fixed::parse(*r);
            b.energy_cost = Fixed::from_double(ob->energy);
            b.life_cost = cabil_life(cat, abil_id);
            parse_ability_filters(cat, abil_id, b);
            b.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, b);
            return b;
        }
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> build_cast(const data::Catalog& cat, const std::string& abil_id) {
    if (auto bs = cat.build_spec(abil_id)) {
        AbilityBuild b;
        b.def.kind = sim::EffectKind::CreateUnit;
        b.def.spawn_count = 1;
        b.spawn_unit = bs->unit;
        b.spawn_requires_creep = cat.creep_source_radius(bs->unit) > 0;
        b.energy_cost = Fixed::from_double(bs->energy);
        b.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, b);
        return b;
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> phase_shift_cast(const data::Catalog& cat, const std::string& abil_id) {
    if (auto ps = cat.phase_shift_spec(abil_id); ps.found) {
        AbilityBuild b;
        b.def.kind = sim::EffectKind::PhaseShift;
        b.def.duration = Fixed::from_double(ps.duration);
        b.def.spawn_count = 1;
        if (!ps.caster_behavior.empty()) {
            b.def.behavior_tag = behavior_id_hash(ps.caster_behavior);
            b.def.period = Fixed::from_double(ps.caster_duration);
        }
        if (!ps.cancel_behavior.empty()) b.def.phase_cancel_tag = behavior_id_hash(ps.cancel_behavior);
        b.spawn_unit = ps.shade;
        if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
            b.def.range = Fixed::parse(*r);
        b.energy_cost = cabil_energy(cat, abil_id);
        b.life_cost = cabil_life(cat, abil_id);
        b.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, b);
        return b;
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> inject_cast(const data::Catalog& cat, const std::string& abil_id) {
    if (auto iv = cat.inject_spec(abil_id); iv.found) {
        AbilityBuild b;
        b.def.kind = sim::EffectKind::Inject;
        b.def.duration = Fixed::from_double(iv.delay);
        b.def.spawn_count = iv.count;
        b.def.period = Fixed::from_double(iv.stun);
        b.def.inject_stack_max = iv.stack_max;
        b.def.inject_stack_delay = Fixed::from_double(iv.stack_delay);
        if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
            b.def.range = Fixed::parse(*r);
        b.energy_cost = cabil_energy(cat, abil_id);
        b.life_cost = cabil_life(cat, abil_id);
        b.cooldown = cabil_cooldown(cat, abil_id);
        b.requires_spawner_target = true;
        bind_cast_times(cat, abil_id, b);
        return b;
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> calldown_cast(const data::Catalog& cat, const std::string& abil_id) {
    if (auto mc = cat.mule_calldown_spec(abil_id); mc.found) {
        AbilityBuild b;
        b.def.kind = sim::EffectKind::CreateUnit;
        b.def.spawn_count = 1;
        b.def.spawn_snap_resource = true;
        b.spawn_unit = mc.unit;
        b.spawn_life = Fixed::from_double(mc.life);
        {
            std::vector<std::pair<std::string, double>> q;
            for (const core::XmlNode& f : cat.resolved("CAbil", abil_id))
                if (f.name == "Effect")
                    if (const std::string* v = f.attr("value"); v && !v->empty()) q.emplace_back(*v, 0.0);
            auto seen = [&](const std::string& id) {
                for (const auto& e : q)
                    if (e.first == id) return true;
                return false;
            };
            for (std::size_t qi = 0; qi < q.size() && qi < 96; ++qi) {
                const std::string id = q[qi].first;
                const double at = q[qi].second;
                double later = at;
                if (cat.effect_subclass(id) == "CreatePersistent") {
                    const double per = cat.array_links("CEffect", id, "PeriodicPeriodArray").empty()
                                           ? 0.0
                                           : std::strtod(cat.array_links("CEffect", id, "PeriodicPeriodArray")[0].c_str(), nullptr);
                    later += cat.scalar_num("CEffect", id, "InitialDelay").value_or(0.0) +
                             cat.scalar_num("CEffect", id, "PeriodCount").value_or(0.0) * per +
                             cat.scalar_num("CEffect", id, "ExpireDelay").value_or(0.0);
                }
                for (const core::XmlNode& f : cat.resolved("CEffect", id)) {
                    const bool after = f.name == "FinalEffect" || f.name == "ExpireEffect";
                    for (const char* key : {"value", "Effect"})
                        if (const std::string* v = f.attr(key); v && !v->empty() && cat.find("CEffect", *v) && !seen(*v))
                            q.emplace_back(*v, after ? later : at);
                }
            }
            std::vector<std::string> listened;
            for (const auto& e : q)
                for (const data::Catalog::ActorSubscription& s : cat.actors_on("Effect", e.first, "Start"))
                    for (const data::Catalog::ActorRule& r : cat.actor_rules(s.actor, s.family))
                        if (r.head == "Effect" && r.sub == "Start") listened.push_back(r.subject);
            for (const auto& e : q)
                if (!cat.actors_on("Effect", e.first, "Start").empty() ||
                    std::find(listened.begin(), listened.end(), e.first) != listened.end())
                    b.def.fx_spawn_tags.emplace_back(behavior_id_hash(e.first), Fixed::from_double(e.second));
            if (!OMC_ENV_ONCE("OMC_MULE_DROP_OLD")) {
                double land = 0.0;
                for (const auto& e : q)
                    if (cat.effect_subclass(e.first) == "IssueOrder" && e.second > land) land = e.second;
                b.def.spawn_delay = Fixed::from_double(land);
                b.def.spawn_snap_unit_only = true;
            }
        }
        if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
            b.def.range = Fixed::parse(*r);
        b.energy_cost = cabil_energy(cat, abil_id);
        b.life_cost = cabil_life(cat, abil_id);
        b.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, b);
        return b;
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> summon_cast(const data::Catalog& cat, const std::string& abil_id) {
    static const bool kLocustOld = std::getenv("OMC_SPAWN_OFFSET_OLD") != nullptr;
    if (auto it = cat.infested_terran_spec(abil_id);
        it.found && !it.unit.empty() && (kLocustOld || cat.effect_subclass(cat.cabil_effect_link(abil_id)) == "CreateUnit")) {
        AbilityBuild b;
        b.def.kind = sim::EffectKind::CreateUnit;
        b.def.spawn_count = it.count < 1 ? 1 : it.count;
        b.spawn_unit = it.unit;
        b.spawn_life = Fixed::from_double(it.life);
        if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
            b.def.range = Fixed::parse(*r);
        b.energy_cost = cabil_energy(cat, abil_id);
        b.life_cost = cabil_life(cat, abil_id);
        b.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, b);
        return b;
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> recall_cast(const data::Catalog& cat, const std::string& abil_id) {
    if (auto rc = cat.recall_spec(abil_id)) {
        AbilityBuild b;
        sim::EffectNode tp;
        tp.kind = sim::EffectKind::Teleport;
        tp.teleport_to_source = true;
        sim::EffectNode ea;
        ea.kind = sim::EffectKind::EnumArea;
        ea.radius = Fixed::from_double(rc->radius);
        ea.search_affiliation = cat.effect_search_affiliation(rc->search_effect);
        ea.search_exclude_structure =
            cat.effect_search_excludes_structure(rc->search_effect);
        ea.search_visible = cat.effect_search_rocks(rc->search_effect);
        ea.children = {0};
        b.tree = {tp, ea};
        b.tree_root = 1;
        if (!OMC_ENV_ONCE("OMC_RECALL_DELAY_OLD") && rc->delay > 0) {
            sim::EffectNode wait;
            wait.kind = sim::EffectKind::Teleport;
            wait.teleport_to_source = true;
            wait.teleport_delay = Fixed::from_double(rc->delay);
            wait.children = {0};
            sim::EffectNode set;
            set.kind = sim::EffectKind::Set;
            b.tree = {tp, wait};
            if (auto hb = rc->hold_behavior.empty() ? std::nullopt : cat.behavior_buff(rc->hold_behavior)) {
                sim::EffectNode hold;
                hold.kind = sim::EffectKind::ApplyBehavior;
                hold.duration = Fixed::from_double(rc->delay);
                hold.behavior_tag = behavior_id_hash(rc->hold_behavior);
                hold.beh_root = hb->root;
                hold.beh_stun = hb->stun;
                hold.beh_suppress_attack = hb->suppress_attack;
                hold.beh_uncommandable = hb->uncommandable;
                hold.beh_disable_abils = hb->disable_abils;
                hold.beh_suppress_passenger = hb->suppress_passenger;
                b.tree.push_back(hold);
                set.children = {2, 1};
            } else {
                set.children = {1};
            }
            b.tree.push_back(set);
            ea.children = {sim::EffectRef(b.tree.size() - 1)};
            b.tree.push_back(ea);
            b.tree_root = int32_t(b.tree.size() - 1);
        }
        b.def.kind = sim::EffectKind::EnumArea;
        if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
            b.def.range = Fixed::parse(*r);
        b.energy_cost = cabil_energy(cat, abil_id);
        b.life_cost = cabil_life(cat, abil_id);
        b.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, b);
        return b;
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> control_transfer_cast(const data::Catalog& cat, const std::string& abil_id, const std::string& eff) {
    if (auto ctb = cat.effect_control_transfer_behavior(eff)) {
        if (auto bb = cat.behavior_buff(*ctb)) {
            AbilityBuild b;
            b.def.kind = sim::EffectKind::ApplyBehavior;
            b.def.duration = Fixed::from_double(bb->duration);
            b.def.beh_control_transfer = true;
            static const bool kNamelessOld = std::getenv("OMC_CONTROL_NAME_OLD") != nullptr;
            if (!kNamelessOld) b.def.behavior_tag = behavior_id_hash(*ctb);
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
                b.def.range = Fixed::parse(*r);
            b.energy_cost = cabil_energy(cat, abil_id);
            b.life_cost = cabil_life(cat, abil_id);
            b.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, b);
            parse_ability_filters(cat, abil_id, b);
            parse_ability_validators(cat, eff, b);
            parse_ability_autocast_validators(cat, abil_id, b);
            return b;
        }
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> set_cast(const data::Catalog& cat, const std::string& abil_id, const std::string& eff) {
    if (cat.effect_subclass(eff) == "Set" && (set_launches_missile(cat, eff, 0) || set_channels(cat, eff, 0))) {
        AbilityBuild mine;
        if (build_effect(cat, eff, mine) >= 0) {
            mine.def.kind = mine.tree[mine.tree_root].kind;
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
                mine.def.range = Fixed::parse(*r);
            mine.energy_cost = cabil_energy(cat, abil_id);
            mine.life_cost = cabil_life(cat, abil_id);
            mine.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, mine);
            parse_ability_filters(cat, abil_id, mine);
            parse_ability_validators(cat, eff, mine);
            parse_ability_autocast_validators(cat, abil_id, mine);
            mine.generic_root = true;
            return mine;
        }
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> missile_cast(const data::Catalog& cat, const std::string& abil_id, const std::string& eff) {
    if (cat.effect_subclass(eff) == "LaunchMissile") {
        AbilityBuild missile;
        static const bool kLaunchOld = std::getenv("OMC_LAUNCH_EFFECT_OLD") != nullptr;
        if (!kLaunchOld && !cat.scalar("CEffect", eff, "LaunchEffect").value_or("").empty()) {
            missile.full_tree = true;
            TreeBuild tb;
            tb.full_validators = true;
            tb.full_tolerated = &missile.tolerated;
            const int32_t whole = build_effect(cat, tb, eff, missile);
            if (whole < 0 || !missile.unbuilt.empty()) missile = AbilityBuild();
            for (sim::EffectNode& fn : missile.tree)
                if (std::find(missile.frame_refs.begin(), missile.frame_refs.end(), fn.frame_tag) != missile.frame_refs.end())
                    fn.frame_saved = true;
        }
        if ((missile.tree.empty() ? build_effect(cat, eff, missile) : missile.tree_root) >= 0 &&
            (missile.tree[missile.tree_root].kind == sim::EffectKind::EnumArea ||
             missile.tree[missile.tree_root].kind == sim::EffectKind::LaunchMissile)) {
            missile.def.kind = missile.tree[missile.tree_root].kind;
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
                missile.def.range = Fixed::parse(*r);
            missile.energy_cost = cabil_energy(cat, abil_id);
            missile.life_cost = cabil_life(cat, abil_id);
            missile.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, missile);
            parse_ability_filters(cat, abil_id, missile);
            parse_ability_validators(cat, eff, missile);
            missile.generic_root = true;
            return missile;
        }
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> area_cast(const data::Catalog& cat, const std::string& abil_id, const std::string& eff) {
    if (cat.effect_subclass(eff) == "EnumArea" && (reveal_search_old() || !cat.reveal_ability(abil_id).found)) {
        AbilityBuild area;
        if (build_effect(cat, eff, area) >= 0) {
            area.def.kind = area.tree[area.tree_root].kind;
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
                area.def.range = Fixed::parse(*r);
            area.energy_cost = cabil_energy(cat, abil_id);
            area.life_cost = cabil_life(cat, abil_id);
            area.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, area);
            parse_ability_filters(cat, abil_id, area);
            parse_ability_validators(cat, eff, area);
            area.generic_root = true;
            return area;
        }
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> use_calldown_cast(const data::Catalog& cat, const std::string& abil_id, const std::string& eff) {
    if (cat.effect_subclass(eff) == "UseCalldown") {
        AbilityBuild cd;
        if (build_effect(cat, eff, cd) >= 0) {
            cd.def.kind = cd.tree[cd.tree_root].kind;
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
                cd.def.range = Fixed::parse(*r);
            cd.energy_cost = cabil_energy(cat, abil_id);
            cd.life_cost = cabil_life(cat, abil_id);
            cd.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, cd);
            parse_ability_filters(cat, abil_id, cd);
            parse_ability_validators(cat, eff, cd);
            return cd;
        }
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> teleport_cast(const data::Catalog& cat, const std::string& abil_id, const std::string& eff) {
    if (cat.effect_subclass(eff) == "Teleport") {
        AbilityBuild tp;
        if (!teleport_effect_old() && !campaign_tree_old() && !cat.scalar("CEffect", eff, "TeleportEffect").value_or("").empty()) {
            tp.full_tree = true;
            TreeBuild tb;
            tb.ability_tree = tb.full_validators = true;
            tb.full_tolerated = &tp.tolerated;
            if (build_effect(cat, tb, eff, tp) < 0 || !tp.unbuilt.empty()) {
                std::vector<std::string> left = std::move(tp.tolerated);
                left.push_back("TeleportEffect of " + eff);
                tp = AbilityBuild();
                tp.tolerated = std::move(left);
            }
            mark_growing_area(tp);
            for (sim::EffectNode& fn : tp.tree)
                if (std::find(tp.frame_refs.begin(), tp.frame_refs.end(), fn.frame_tag) != tp.frame_refs.end()) fn.frame_saved = true;
        }
        if ((tp.tree.empty() ? build_effect(cat, eff, tp) : tp.tree_root) >= 0) {
            tp.def.kind = tp.tree[tp.tree_root].kind;
            if (auto r = cat.scalar_num("CEffect", eff, "Range"); r && *r > 0)
            {
                tp.def.range = Fixed::from_double(*r);
                static const bool kReachOld = std::getenv("OMC_BLINK_REACH_OLD") != nullptr;
                if (!kReachOld)
                    if (auto ar = cat.scalar("CAbil", abil_id, "Range"); ar && !ar->empty() && Fixed::parse(*ar) > tp.def.range)
                        tp.def.range = Fixed::parse(*ar);
            }
            else if (auto ar = cat.scalar("CAbil", abil_id, "Range"); ar && !ar->empty())
                tp.def.range = Fixed::parse(*ar);
            tp.energy_cost = cabil_energy(cat, abil_id);
            tp.life_cost = cabil_life(cat, abil_id);
            tp.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, tp);
            parse_ability_filters(cat, abil_id, tp);
            parse_ability_validators(cat, eff, tp);
            return tp;
        }
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> healer_cast(const data::Catalog& cat, const std::string& abil_id, const std::string& eff) {
    if (cat.effect_subclass(eff) == "CreateHealer") {
        AbilityBuild heal;
        if (build_effect(cat, eff, heal) >= 0) {
            heal.def.kind = heal.tree[heal.tree_root].kind;
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
                heal.def.range = Fixed::parse(*r);
            heal.energy_cost = cabil_energy(cat, abil_id);
            heal.life_cost = cabil_life(cat, abil_id);
            heal.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, heal);
            parse_ability_filters(cat, abil_id, heal);
            parse_ability_autocast_validators(cat, abil_id, heal);
            return heal;
        }
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> lift_cast(const data::Catalog& cat, const std::string& abil_id, const std::string& eff) {
    if (cat.effect_subclass(eff) == "CreatePersistent" && cat.effect_flag_set(eff, "Channeled") &&
        cat.persistent_applies_stun(eff)) {
        auto pc = cat.scalar_num("CEffect", eff, "PeriodCount");
        auto pp = cat.scalar_num("CEffect", eff, "PeriodicPeriodArray");
        if (pc && pp && *pc > 0 && *pp > 0) {
            AbilityBuild lift;
            lift.def.kind = sim::EffectKind::ApplyBehavior;
            lift.def.duration = Fixed::from_double((*pc) * (*pp));
            lift.def.beh_stun = true;
            lift.def.beh_lift = cat.persistent_applies_airlift(eff);
            static const bool kLiftHeightOld = std::getenv("OMC_LIFT_HEIGHT_OLD") != nullptr;
            if (!kLiftHeightOld && lift.def.beh_lift) {
                const data::Catalog::AirLift al = cat.persistent_airlift(eff);
                lift.def.lift_height = Fixed::from_double(al.height);
                lift.def.lift_up = Fixed::from_double(al.up);
                lift.def.lift_down = Fixed::from_double(al.down);
            }
            static const bool kLiftEdgeOld = std::getenv("OMC_CHANNEL_LIFT_EDGE_OLD") != nullptr;
            if (!kLiftEdgeOld && (!cat.actors_on("Effect", eff, "Start").empty() || !cat.actors_on("Effect", eff, "Stop").empty())) {
                lift.def.fx_tag = behavior_id_hash(eff);
                lift.def.fx_hold = true;
            }
            if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
                lift.def.range = Fixed::parse(*r);
            lift.energy_cost = cabil_energy(cat, abil_id);
            lift.life_cost = cabil_life(cat, abil_id);
            lift.cooldown = cabil_cooldown(cat, abil_id);
            bind_cast_times(cat, abil_id, lift);
            parse_ability_filters(cat, abil_id, lift);
            return lift;
        }
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> pull_cast(const data::Catalog& cat, const std::string& abil_id) {
    if (auto pull = cat.abduct_pull_time(abil_id)) {
        AbilityBuild yank;
        yank.def.kind = sim::EffectKind::Force;
        yank.def.duration = Fixed::from_double(*pull);
        if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
            yank.def.range = Fixed::parse(*r);
        yank.energy_cost = cabil_energy(cat, abil_id);
        yank.life_cost = cabil_life(cat, abil_id);
        yank.cooldown = cabil_cooldown(cat, abil_id);
        bind_cast_times(cat, abil_id, yank);
        parse_ability_filters(cat, abil_id, yank);
        return yank;
    }
    return std::nullopt;
}

static std::optional<AbilityBuild> jump_cast(const data::Catalog& cat, const std::string& abil_id, const std::string& eff) {
    if (cat.effect_subclass(eff) == "CreatePersistent") {
        bool precursor_jump = false;
        for (const std::string& pe : cat.array_links("CEffect", eff, "PeriodicEffectArray"))
            if (cat.effect_subclass(pe) == "CreateUnit")
                for (const core::XmlNode& f : cat.resolved("CEffect", pe))
                    if (f.name == "CreateFlags" && f.attr_or("index", "") == "Precursor" && f.attr_or("value", "1") != "0")
                        precursor_jump = true;
        if (precursor_jump) {
            AbilityBuild jump;
            if (build_effect(cat, eff, jump) >= 0) {
                jump.def.kind = jump.tree[jump.tree_root].kind;
                if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty()) jump.def.range = Fixed::parse(*r);
                jump.energy_cost = cabil_energy(cat, abil_id);
                jump.life_cost = cabil_life(cat, abil_id);
                jump.cooldown = cabil_cooldown(cat, abil_id);
                bind_cast_times(cat, abil_id, jump);
                parse_ability_filters(cat, abil_id, jump);
                return jump;
            }
        }
    }
    return std::nullopt;
}

static int32_t strikes_with_first(const data::Catalog& cat, const std::string& field, int32_t periods) {
    const bool first = !sim::period_count_old() && !cat.scalar("CEffect", field, "InitialEffect").value_or("").empty();
    return periods + (first ? 1 : 0);
}

static std::optional<AbilityBuild> guard_field_cast(const data::Catalog& cat, const std::string& abil_id, const std::string& eff) {
    if (cat.effect_subclass(eff) == "CreatePersistent" && !cat.effect_damage(eff)) {
        if (auto beh = cat.effect_apply_behavior(eff)) {
            const auto dr = cat.behavior_damage_response(*beh);
            const auto bb = cat.behavior_buff(*beh);
            cat_persist_tmp per_v;
            per_v.count = int(cat.scalar_num("CEffect", eff, "PeriodCount").value_or(0));
            if (auto pp = cat.array_links("CEffect", eff, "PeriodicPeriodArray"); !pp.empty() && !pp[0].empty())
                per_v.period = std::strtod(pp[0].c_str(), nullptr);
            for (const std::string& pe : cat.array_links("CEffect", eff, "PeriodicEffectArray")) {
                for (const core::XmlNode& n : cat.resolved("CEffect", pe))
                    if (n.name == "AreaArray")
                        if (const std::string* r = n.attr("Radius"); r && !r->empty()) per_v.radius = std::strtod(r->c_str(), nullptr);
                if (per_v.radius > 0) break;
            }
            const cat_persist_tmp* per = &per_v;
            if (dr.present && dr.modify_amount < 0 && bb && per->radius > 0 && per->period > 0 && per->count > 0) {
                AbilityBuild g;
                sim::EffectNode apply;
                apply.kind = sim::EffectKind::ApplyBehavior;
                apply.duration = Fixed::from_double(bb->duration);
                apply.beh_resp_amount = Fixed::from_double(dr.modify_amount);
                apply.beh_resp_kinds = dr.kinds;
                sim::EffectNode field;
                field.kind = sim::EffectKind::CreatePersistent;
                field.radius = Fixed::from_double(per->radius);
                field.period = Fixed::from_double(per->period);
                field.period_count = strikes_with_first(cat, eff, per->count);
                field.periodic = 0;
                field.persist_allies = true;
                field.persist_follow_source = true;
                field.fx_tag = behavior_id_hash(eff);
                apply.fx_beh_tag = behavior_id_hash(*beh);
                g.tree = {apply, field};
                g.tree_root = 1;
                g.def.kind = sim::EffectKind::CreatePersistent;
                g.def.radius = field.radius;
                g.def.period = field.period;
                g.def.period_count = field.period_count;
                g.energy_cost = cabil_energy(cat, abil_id);
                g.life_cost = cabil_life(cat, abil_id);
                g.cooldown = cabil_cooldown(cat, abil_id);
                bind_cast_times(cat, abil_id, g);
                return g;
            }
        }
    }
    return std::nullopt;
}

static bool ticking_field(const data::Catalog& cat, const std::string& field, const std::string& beh, const data::Catalog::BehaviorBuff& bb,
                          AbilityBuild& b) {
    if (sim::buff_refresh_old() || bb.periodic_effect.empty() || bb.dmg_period <= 0.0) return false;
    const auto searches = cat.array_links("CEffect", field, "PeriodicEffectArray");
    const auto area = searches.empty() ? std::nullopt : cat.effect_enum_area(searches[0]);
    if (!area || cat.effect_subclass(area->child) != "ApplyBehavior") return false;
    sim::EffectNode rain = b.tree[std::size_t(b.tree_root)], buff, strike = b.tree[0];
    std::vector<sim::EffectNode> tree;
    buff.kind = sim::EffectKind::ApplyBehavior;
    buff.duration = Fixed::from_double(cat.effect_apply_duration(area->child).value_or(bb.duration));
    buff.behavior_tag = behavior_id_hash(beh);
    buff.period = Fixed::from_double(bb.dmg_period);
    buff.beh_max_stack = bb.max_stack;
    buff.beh_max_stack_caster = bb.max_stack_caster;
    buff.beh_refresh_stack = bb.refresh_stack;
    const auto add = [&](const std::string& eff) {
        const auto amount = cat.effect_damage_f(eff);
        if (!amount || *amount <= 0.0) return sim::EffectRef(sim::kNoEffect);
        strike.amount = Fixed::from_double(*amount);
        tree.push_back(strike);
        return sim::EffectRef(tree.size() - 1);
    };
    buff.initial = add(bb.initial_effect);
    buff.periodic = add(bb.periodic_effect);
    if (buff.periodic < 0) return false;
    tree.push_back(buff);
    rain.periodic = sim::EffectRef(tree.size() - 1);
    tree.push_back(rain);
    b.tree = std::move(tree);
    b.tree_root = int32_t(b.tree.size()) - 1;
    return true;
}

static void fill_persistent_cast(const data::Catalog& cat, const std::string& eff,
                                 const std::optional<data::Catalog::PersistentSpec>& per, AbilityBuild& b) {
    b.def.kind = sim::EffectKind::CreatePersistent;
    b.def.amount = Fixed::from_double(per->amount);
    b.def.radius = Fixed::from_double(per->radius);
    b.def.period = Fixed::from_double(per->period);
    b.def.period_count = per->count;
    b.def.persist_affiliation = per->affiliation;
    b.def.persist_excludes_structure = per->excludes_structure;
    b.def.persist_rocks = per->rocks;
    std::string field = eff;
    {
        std::vector<std::string> q{eff};
        for (std::size_t qi = 0; qi < q.size() && qi < 64; ++qi) {
            if (cat.effect_subclass(q[qi]) == "CreatePersistent") {
                field = q[qi];
                break;
            }
            for (const core::XmlNode& f : cat.resolved("CEffect", q[qi]))
                for (const char* key : {"value", "Effect"})
                    if (const std::string* v = f.attr(key); v && !v->empty() && cat.find("CEffect", *v) &&
                                                            std::find(q.begin(), q.end(), *v) == q.end())
                        q.push_back(*v);
        }
    }
    if (!cat.actors_on("Effect", field, "Start").empty() || !cat.actors_on("Effect", field, "Stop").empty())
        b.def.fx_tag = behavior_id_hash(field);
    b.def.period_count = strikes_with_first(cat, field, per->count);
    if (b.def.amount.raw() > 0) {
        sim::EffectNode dmg;
        dmg.kind = sim::EffectKind::Damage;
        dmg.amount = b.def.amount;
        sim::EffectNode pers;
        pers.kind = sim::EffectKind::CreatePersistent;
        pers.amount = b.def.amount;
        pers.radius = b.def.radius;
        pers.period = b.def.period;
        pers.period_count = b.def.period_count;
        pers.persist_affiliation = b.def.persist_affiliation;
        pers.persist_excludes_structure = b.def.persist_excludes_structure;
        pers.persist_rocks = b.def.persist_rocks;
        pers.persist_src = behavior_id_hash(eff);
        pers.periodic = 0;
        b.tree = {dmg, pers};
        b.tree_root = 1;
        static const bool kVictimBuff = std::getenv("OMC_PERSIST_NO_VICTIM_BUFF") == nullptr;
        const std::optional<std::string> vb = kVictimBuff ? cat.effect_apply_behavior(eff) : std::nullopt;
        const auto vbb = vb ? cat.behavior_buff(*vb) : std::nullopt;
        if (vb && vbb && vbb->duration > 0.0 && !ticking_field(cat, field, *vb, *vbb, b)) {
            sim::EffectNode buff;
            buff.kind = sim::EffectKind::ApplyBehavior;
            buff.duration = Fixed::from_double(vbb->duration);
            buff.behavior_tag = behavior_id_hash(*vb);
            sim::EffectNode both;
            both.kind = sim::EffectKind::Set;
            both.children = {0, 1};
            sim::EffectNode field_node = b.tree[1];
            field_node.periodic = 2;
            b.tree = {b.tree[0], buff, both, field_node};
            b.tree_root = 3;
        }
    }
}

static bool fill_behavior_cast(const data::Catalog& cat, const std::string& eff, const std::string& beh, AbilityBuild& b) {
    auto bb = cat.behavior_buff(beh);
    if (!bb) return false;
    b.def.kind = sim::EffectKind::ApplyBehavior;
    b.def.behavior_tag = behavior_id_hash(beh);
    b.def.duration = Fixed::from_double(cat.effect_apply_duration(eff).value_or(bb->duration));
    b.def.move_speed_mult = Fixed::from_double(bb->move_speed_mult);
    b.def.attack_speed_mult = Fixed::from_double(bb->attack_speed_mult);
    b.def.beh_root = bb->root;
    b.def.beh_stun = bb->stun;
    b.def.beh_suppress_attack = bb->suppress_attack;
    b.def.beh_invulnerable = bb->invulnerable;
    b.def.beh_uncommandable = bb->uncommandable;
    b.def.beh_untargetable = bb->untargetable;
    b.def.beh_suppress_cloak = bb->suppress_cloak;
    b.def.beh_disable_abils = bb->disable_abils;
    b.def.beh_disable_production = bb->disable_production;
    b.def.beh_disable_research = bb->disable_research;
    b.def.beh_disable_morph = bb->disable_morph;
    b.def.beh_disable_transport = bb->disable_transport;
    b.def.beh_weapon_range = sim::Fixed::from_double(bb->weapon_range_bonus);
    b.def.beh_decel_mult = sim::Fixed::from_double(bb->decel_mult);
    b.def.beh_accel_mult = sim::Fixed::from_double(bb->accel_mult);
    b.def.beh_speed_bonus = sim::Fixed::from_double(bb->move_speed_bonus);
    b.def.beh_accel_bonus = sim::Fixed::from_double(bb->accel_bonus);
    b.def.beh_decel_bonus = sim::Fixed::from_double(bb->decel_bonus);
    buff_attr_bonus(*bb, b.def.beh_wpn_bonus_attr, b.def.beh_wpn_bonus_amount);
    b.def.beh_suppress_collision = bb->suppress_collision;
    b.def.beh_suppress_passenger = bb->suppress_passenger;
    b.def.beh_no_life_regen = bb->no_life_regen;
    b.def.beh_no_shield_regen = bb->no_shield_regen;
    b.def.beh_no_energy_regen = bb->no_energy_regen;
    b.def.beh_speed_cap = bb->move_speed_max >= 0.0 ? sim::Fixed::from_double(bb->move_speed_max)
                                                    : sim::Fixed::from_int(-1);
    b.def.beh_disable_spawner = bb->disable_spawner;
    for (const std::string& a : bb->disabled_abils) b.def.beh_disabled_abils.push_back(behavior_id_hash(a));
    for (const std::string& a : bb->disabled_weapons) b.def.beh_disabled_weapons.push_back(behavior_id_hash(a));
    b.def.beh_benign = bb->benign;
    b.def.beh_summoned = bb->summoned;
    b.def.beh_passive = bb->passive;
    b.def.beh_stasis = bb->stasis;
    b.def.beh_life_armor = sim::Fixed::from_double(bb->life_armor_bonus);
    b.def.beh_shield_armor = sim::Fixed::from_double(bb->shield_armor_bonus);
    b.def.beh_dmg_per_tick = Fixed::from_double(bb->dmg_per_tick);
    b.def.beh_rate_mult = Fixed::from_double(bb->rate_mult);
    b.def.beh_dmg_period = Fixed::from_double(bb->dmg_period);
    if (bb->move_speed_mult == 1.0)
        if (auto slow = cat.effect_movement_slow_behavior(eff))
            if (auto sb = cat.behavior_buff(*slow); sb && sb->move_speed_mult < 1.0)
                b.def.move_speed_mult = Fixed::from_double(sb->move_speed_mult);
    return true;
}

static std::optional<AbilityBuild> effect_cast(const data::Catalog& cat, const std::string& abil_id, const std::string& eff) {
    AbilityBuild b;
    if (auto per = cat.effect_persistent(eff)) {
        fill_persistent_cast(cat, eff, per, b);
    } else if (auto dmg = cat.effect_damage(eff)) {
        b.def.kind = sim::EffectKind::Damage;
        b.def.amount = cat.effect_subclass(eff) == "Damage"
                           ? Fixed::from_double(cat.effect_amount(eff).value_or(double(*dmg)))
                           : Fixed::from_int(*dmg);
    } else if (auto frac = cat.effect_energy_fraction(eff); frac && *frac > 0) {
        b.def.kind = sim::EffectKind::ModifyEnergy;
        b.def.energy_fraction = Fixed::from_double(*frac);
        if (const auto ec = cat.effect_energy_vital_change(eff)) {
            b.def.energy_change = Fixed::from_double(ec->energy);
            b.def.energy_change_frac = Fixed::from_double(ec->energy_frac);
        }
    } else if (auto heal = cat.effect_life_change(eff); heal && *heal > 0) {
        b.def.kind = sim::EffectKind::Heal;
        b.def.amount = Fixed::from_double(*heal);
    } else if (auto beh = cat.effect_apply_behavior(eff)) {
        if (!fill_behavior_cast(cat, eff, *beh, b)) return std::nullopt;
    } else if (auto cu = cat.effect_create_unit(eff)) {
        b.def.kind = sim::EffectKind::CreateUnit;
        b.def.spawn_count = cu->count;
        b.def.spawn_range = sim::Fixed::from_double(cu->spawn_range);
        b.def.spawn_neutral = cu->spawn_owner == data::Catalog::SpawnOwner::Neutral;
        b.spawn_unit = cu->unit;
        for (const std::string& beh : cat.effect_apply_behaviors(cu->spawn_effect)) {
            if (auto bb = cat.behavior_buff(beh); bb && bb->duration > 0 && b.spawn_life.raw() == 0)
                b.spawn_life = Fixed::from_double(bb->duration);
            if (const double f = cat.behavior_damage_response(beh).fraction; f > 0 && f != 1.0)
                b.spawn_dmg_fraction = Fixed::from_double(f);
            if (cat.behavior_no_damage_dealt(beh)) b.spawn_no_damage = true;
            b.spawn_behaviors.push_back(beh);
        }
    } else {
        return std::nullopt;
    }
    if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty())
        b.def.range = Fixed::parse(*r);
    b.energy_cost = cabil_energy(cat, abil_id);
    b.life_cost = cabil_life(cat, abil_id);
    b.cooldown = cabil_cooldown(cat, abil_id);
    bind_cast_times(cat, abil_id, b);
    parse_ability_filters(cat, abil_id, b);
    parse_ability_validators(cat, eff, b);
    return b;
}

static std::optional<AbilityBuild> make_ability_cascade(const data::Catalog& cat, const std::string& abil_id,
                                                        bool& cascade) {
    cascade = false;
    if (const data::Catalog::Entry* re = cat.find("CAbil", abil_id);
        re && re->tag.rfind("CAbilRedirect", 0) == 0) {
        const std::string target = cat.scalar("CAbil", abil_id, "Abil").value_or("");
        if (target.empty()) return std::nullopt;
        AbilityBuild b;
        b.def.kind = sim::EffectKind::RedirectPassengers;
        std::string low = target;
        for (char& c : low)
            if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        if (low == "stop") b.def.redirect_order = 0xFE;
        else if (low == "attack") b.def.redirect_order = std::uint8_t(sim::OrderType::Attack);
        else b.def.redirect_tag = behavior_id_hash(target);
        b.def.abil_tag = behavior_id_hash(abil_id);
        return b;
    }
    if (auto b = morph_cast(cat, abil_id)) return b;
    if (auto b = reveal_cast(cat, abil_id)) return b;
    if (auto b = obstacle_cast(cat, abil_id)) return b;
    if (auto b = build_cast(cat, abil_id)) return b;
    if (auto b = phase_shift_cast(cat, abil_id)) return b;
    if (auto b = inject_cast(cat, abil_id)) return b;
    if (auto b = calldown_cast(cat, abil_id)) return b;
    if (auto b = summon_cast(cat, abil_id)) return b;

    const std::string eff = cat.cabil_effect_link(abil_id);
    if (auto b = recall_cast(cat, abil_id)) return b;
    if (auto b = control_transfer_cast(cat, abil_id, eff)) return b;
    if (auto b = set_cast(cat, abil_id, eff)) return b;
    if (auto b = missile_cast(cat, abil_id, eff)) return b;
    if (auto b = area_cast(cat, abil_id, eff)) return b;
    if (auto b = use_calldown_cast(cat, abil_id, eff)) return b;
    if (auto b = teleport_cast(cat, abil_id, eff)) return b;
    if (auto b = healer_cast(cat, abil_id, eff)) return b;
    if (auto b = lift_cast(cat, abil_id, eff)) return b;
    if (auto b = pull_cast(cat, abil_id)) return b;
    if (auto b = jump_cast(cat, abil_id, eff)) return b;
    if (auto b = guard_field_cast(cat, abil_id, eff)) return b;

    cascade = true;
    return effect_cast(cat, abil_id, eff);
}

int32_t register_ability(sim::World& world, const AbilityBuild& b) {
    const int32_t n = int32_t(b.tree.size());
    static const bool kPassengerCostOld = std::getenv("OMC_ABIL_TARGET_MODE_OLD") != nullptr;
    if (b.tree.empty() || b.tree_root < 0 || b.tree_root >= n) {
        sim::AbilityDef flat = b.def;
        if (!kPassengerCostOld) flat.passenger_life_cost = b.life_cost;
        return world.add_ability(flat);
    }

    std::vector<int32_t> remap(b.tree.size(), -1);
    auto to_global = [&](sim::EffectRef& e) {
        if (e >= 0 && e < n) e = remap[e];
    };
    for (int32_t i = 0; i < n; ++i) {
        sim::EffectNode node = b.tree[i];
        for (sim::EffectRef& c : node.children) to_global(c);
        to_global(node.initial);
        to_global(node.periodic);
        to_global(node.expire);
        to_global(node.impact);
        to_global(node.final_effect);
        to_global(node.resp_handled);
        to_global(node.death_resp);
        to_global(node.refresh);
        to_global(node.issue_effect);
        to_global(node.missile_interrupt);
        to_global(node.missile_launch);
        to_global(node.missile_launch_fx);
        for (sim::EffectRef& c : node.periodic_seq) to_global(c);
        remap[i] = world.add_effect(std::move(node));
    }
    sim::AbilityDef def = b.def;
    if (!kPassengerCostOld) def.passenger_life_cost = b.life_cost;
    to_global(def.cancel_effect_prep);
    return world.add_ability_with_root(def, remap[b.tree_root]);
}

namespace {

bool env_flag(const char* name) {
    const char* v = std::getenv(name);
    return v && *v && *v != '0';
}

struct TreeShape {
    int payload = 0;
    bool edges = false;
    int32_t single = -1;
};
void tree_shape(const AbilityBuild& b, int32_t idx, TreeShape& s, int depth) {
    if (depth > 32 || idx < 0 || idx >= int32_t(b.tree.size())) return;
    const sim::EffectNode& n = b.tree[std::size_t(idx)];
    if (n.kind == sim::EffectKind::Set) {
        for (int32_t c : n.children) tree_shape(b, c, s, depth + 1);
        return;
    }
    ++s.payload;
    s.single = idx;
    if (n.initial >= 0 || n.periodic >= 0 || n.expire >= 0 || n.final_effect >= 0 || n.impact >= 0 ||
        n.resp_handled >= 0 || n.death_resp >= 0 || n.refresh >= 0 || !n.children.empty())
        s.edges = true;
}

bool answers_damage(const sim::EffectNode& n) {
    return n.beh_resp_fraction.raw() != Fixed::from_int(1).raw() || n.beh_resp_amount.raw() != 0 || n.beh_resp_clamp_min.raw() > 0 ||
           n.beh_resp_clamp_max.raw() > 0;
}

bool renews(const AbilityBuild& t) {
    return !sim::buff_refresh_old() && std::any_of(t.tree.begin(), t.tree.end(), [](const sim::EffectNode& n) { return n.refresh >= 0; });
}

bool tree_adds(const data::Catalog& cat, const std::string& eff, const AbilityBuild& t, const AbilityBuild& flat, bool instant) {
    if (flat.def.kind == sim::EffectKind::CreatePersistent && !flat.tree.empty()) return growing_area(t) || renews(t) || field_parts(t) || timed_marks(t) || more_parts(cat, eff, t, flat);
    TreeShape s;
    tree_shape(t, t.tree_root, s, 0);
    if (s.payload == 0) return false;
    if (s.payload > 1 || s.edges) return true;
    const sim::EffectNode& n = t.tree[std::size_t(s.single)];
    if (n.kind != flat.def.kind || campaign_payload(n) || damage_parts(n)) return true;
    if (n.kind == sim::EffectKind::ApplyBehavior) {
        if (n.beh_permanent || n.beh_apply_count > 1) return true;
        if (n.beh_on_caster && !instant) return true;
        if (answers_damage(n) && !OMC_ENV_ONCE("OMC_CAST_RESPONSE_OLD")) return true;
    }
    return false;
}

}

std::optional<AbilityBuild> make_ability_flat(const data::Catalog& cat, const std::string& abil_id) {
    bool cascade = false;
    return make_ability_cascade(cat, abil_id, cascade);
}

std::optional<AbilityBuild> make_ability_ai(const data::Catalog& cat, const std::string& abil_id) {
    return env_flag("OMC_AI_EFFECT_TREE") ? make_ability(cat, abil_id) : make_ability_flat(cat, abil_id);
}

static bool build_generic_tree(const data::Catalog& cat, const std::string& abil_id, const std::string& eff,
                               const std::optional<AbilityBuild>& flat, AbilityBuild& t,
                               std::vector<std::string>* uncompiled = nullptr) {
    t.full_tree = true;
    TreeBuild tb;
    tb.ability_tree = !campaign_tree_old();
    tb.full_validators = true;
    tb.full_tolerated = &t.tolerated;
    tb.uncompiled = uncompiled;
    const int32_t built = build_effect(cat, tb, eff, t);
    static const bool kPrepOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
    if (built >= 0 && !kPrepOld)
        if (const std::string prep = cat.scalar("CAbil", abil_id, "PrepEffect").value_or(""); !prep.empty()) {
            const std::size_t gaps = t.unbuilt.size();
            const int32_t pk = build_effect_rec(cat, tb, prep, t, 0);
            if (pk >= 0 && t.unbuilt.size() == gaps) {
                sim::EffectNode both;
                both.kind = sim::EffectKind::Set;
                both.children = {pk, built};
                t.tree.push_back(std::move(both));
                t.tree_root = int32_t(t.tree.size()) - 1;
            } else {
                t.unbuilt.resize(gaps);
            }
        }
    if (built < 0) return false;
    if (!t.unbuilt.empty()) return false;
    mark_growing_area(t);
    for (sim::EffectNode& fn : t.tree)
        if (std::find(t.frame_refs.begin(), t.frame_refs.end(), fn.frame_tag) != t.frame_refs.end()) fn.frame_saved = true;
    const data::Catalog::Entry* ae = cat.find("CAbil", abil_id);
    const bool instant = ae && ae->tag == "CAbilEffectInstant";
    if (flat && !env_flag("OMC_EFFECT_TREE_ALL") && !tree_adds(cat, eff, t, *flat, instant)) return false;
    return true;
}

AbilityGaps ability_gaps(const data::Catalog& cat, const std::string& abil_id) {
    static const bool kOld = std::getenv("OMC_ROOT_GAP_REPORT_OLD") != nullptr;
    AbilityGaps out;
    bool cascade = false;
    const std::optional<AbilityBuild> flat = make_ability_cascade(cat, abil_id, cascade);
    const std::string eff = cat.cabil_effect_link(abil_id);
    const bool rooted = !kOld && flat && flat->generic_root;
    if (eff.empty()) return out;
    if (!cascade && !rooted) {
        if (flat && !kOld) out.tolerated = flat->tolerated;
        return out;
    }
    AbilityBuild t;
    build_generic_tree(cat, abil_id, eff, cascade ? flat : std::nullopt, t, &out.validators);
    out.unbuilt = std::move(t.unbuilt);
    out.tolerated = std::move(t.tolerated);
    std::vector<sim::ValidatorOp> ops;
    std::vector<std::uint16_t> roots;
    compile_autocast_validators(cat, abil_id, ops, roots, &out.validators);
    return out;
}

std::vector<std::string> effect_tree_gaps(const data::Catalog& cat, const std::string& abil_id) {
    return ability_gaps(cat, abil_id).unbuilt;
}

static std::optional<AbilityBuild> make_ability_body(const data::Catalog& cat, const std::string& abil_id);

std::optional<AbilityBuild> make_ability(const data::Catalog& cat, const std::string& abil_id) {
    std::optional<AbilityBuild> b = make_ability_body(cat, abil_id);
    if (b && !std::getenv("OMC_PLACE_APPROACH_OLD"))
        if (auto pu = cat.scalar("CAbil", abil_id, "PlaceUnit"); pu && !pu->empty())
            if (auto r = cat.scalar_num("CUnit", *pu, "Radius"); r && *r > 0) b->def.place_radius = sim::Fixed::from_double(*r);
    if (b && !std::getenv("OMC_CAST_MINIMUM_RANGE_OLD"))
        if (const auto r = cat.scalar("CAbil", abil_id, "MinimumRange"); r && !r->empty()) b->nearest = sim::Fixed::parse(*r);
    return b;
}

static std::optional<AbilityBuild> make_ability_body(const data::Catalog& cat, const std::string& abil_id) {
    bool cascade = false;
    std::optional<AbilityBuild> flat = make_ability_cascade(cat, abil_id, cascade);
    const bool all = env_flag("OMC_EFFECT_TREE_ALL"), reduced = !cascade && flat && flat->generic_root;
    if ((!cascade && !reduced) || env_flag("OMC_EFFECT_TREE_OFF")) return flat;
    const std::string eff = cat.cabil_effect_link(abil_id);
    if (eff.empty()) return flat;
    AbilityBuild t;
    if (reduced && (!build_generic_tree(cat, abil_id, eff, std::nullopt, t) || (!all && !campaign_tree(t)))) {
        static const bool kGapsOld = std::getenv("OMC_ROOT_GAP_REPORT_OLD") != nullptr;
        if (!kGapsOld) flat->unbuilt = std::move(t.unbuilt);
        return flat;
    }
    if (!reduced && !build_generic_tree(cat, abil_id, eff, flat, t)) {
        if (flat) flat->unbuilt = std::move(t.unbuilt);
        return flat;
    }
    if (flat) {
        t.def = flat->def;
        t.spawn_unit = flat->spawn_unit;
        t.spawn_life = flat->spawn_life;
    }
    t.def.kind = t.tree[std::size_t(t.tree_root)].kind;
    if (auto r = cat.scalar("CAbil", abil_id, "Range"); r && !r->empty()) t.def.range = Fixed::parse(*r);
    t.energy_cost = cabil_energy(cat, abil_id);
    t.life_cost = cabil_life(cat, abil_id);
    t.cooldown = cabil_cooldown(cat, abil_id);
    bind_cast_times(cat, abil_id, t);
    parse_ability_filters(cat, abil_id, t);
    parse_ability_validators(cat, eff, t);
    parse_ability_autocast_validators(cat, abil_id, t);
    t.target_exc_rel = target_filter_excluded_rel(cat, abil_id, t.target_rel_authored);
    t.from_effect_tree = true;
    return t;
}

}
