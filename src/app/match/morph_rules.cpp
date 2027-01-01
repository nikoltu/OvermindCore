#include "match_internal.hpp"
#include "omc/sim/script_access.hpp"

namespace omc::app {

namespace {

bool effect_reaches_last_target(const data::Catalog& cat, const std::string& eff, int depth) {
    if (eff.empty() || depth > 16) return false;
    const data::Catalog::Entry* e = cat.find("CEffect", eff);
    if (!e) return false;
    if (e->tag == "CEffectLastTarget") return true;
    for (const core::XmlNode& n : cat.resolved("CEffect", eff)) {
        std::string next;
        if (n.name == "EffectArray" || n.name == "PeriodicEffectArray" || n.name == "CaseDefault" ||
            n.name == "InitialEffect")
            next = n.attr_or("value", "");
        else if (n.name == "CaseArray")
            next = n.attr_or("Effect", "");
        if (!next.empty() && effect_reaches_last_target(cat, next, depth + 1)) return true;
    }
    return false;
}

bool morph_keeps_last_target(const data::Catalog& cat, const std::string& abil) {
    for (const core::XmlNode& info : cat.resolved("CAbil", abil)) {
        if (info.name != "InfoArray") continue;
        for (const core::XmlNode& sec : info.children) {
            if (sec.name != "SectionArray") continue;
            for (const core::XmlNode& fx : sec.children)
                if (fx.name == "EffectArray" &&
                    (fx.attr_or("index", "") == "Start" || fx.attr_or("index", "") == "Finish") &&
                    effect_reaches_last_target(cat, fx.attr_or("value", ""), 0))
                    return true;
        }
    }
    return false;
}

void keep_last_target(sim::Unit& u) {
    if (u.orders.empty()) return;
    const sim::Order& o = u.orders.front();
    if (o.type == sim::OrderType::Move || o.type == sim::OrderType::Attack || o.type == sim::OrderType::AttackMove) {
        u.last_target_order = o;
        u.has_last_target = true;
    }
}

bool tumor_spread_old() {
    static const bool v = std::getenv("OMC_TUMOR_SPREAD_OLD") != nullptr;
    return v;
}

double automatic_build_time(const MatchContext& ctx, const std::string& unit_id) {
    double time = 0;
    bool automatic = false;
    for (const std::string& a : ctx.cat->array_links("CUnit", unit_id, "AbilArray")) {
        const data::Catalog::Entry* e = ctx.cat->find("CAbil", a);
        if (e && e->tag == "CAbilMorph" && ctx.cat->ability_automatic(a) &&
            ctx.cat->scalar("CUnit", unit_id, "Race").value_or("") == "Zerg")
            automatic = true;
    }
    if (automatic)
        for (const sim::Unit& bu : ctx.world.units()) {
            if (!bu.alive || bu.catalog_id.empty()) continue;
            for (const std::string& a : ctx.cat->array_links("CUnit", bu.catalog_id, "AbilArray"))
                if (const auto bs = ctx.cat->build_spec(a); bs && bs->unit == unit_id && bs->time > 0)
                    time = bs->time;
            if (time > 0) break;
        }
    return time;
}

std::vector<OrderRules::MorphAutocast> autocast_offers(const MatchContext& ctx, const std::string& unit_id) {
    std::vector<OrderRules::MorphAutocast> v;
    for (const std::string& a : ctx.cat->array_links("CUnit", unit_id, "AbilArray")) {
        const data::Catalog::Entry* e = ctx.cat->find("CAbil", a);
        if (!e || e->tag != "CAbilMorph") continue;
        const bool automatic = !tumor_spread_old() && ctx.cat->ability_automatic(a) &&
                               ctx.cat->scalar("CUnit", unit_id, "Race").value_or("") == "Zerg";
        if (!automatic && !ctx.cat->ability_autocast(a).offered) continue;
        OrderRules::MorphAutocast mc;
        mc.automatic = automatic;
        mc.abil = a;
        mc.requirement = ctx.cat->button_requirement(a, "Execute");
        AbilityBuild b;
        parse_ability_autocast_validators(*ctx.cat, a, b);
        mc.not_behaviors = b.autocast_not_behaviors;
        v.push_back(std::move(mc));
    }
    return v;
}

}

double OrderRules::player_abil_field(const MatchContext& ctx, std::int32_t player, const std::string& abil,
                                     const std::string& field,
                                   double base) const {
    const data::UpgradeCatalog* up = ctx.research ? ctx.research->upgrades() : nullptr;
    if (!abil_upgrade_fold || !up || player < 0) return base;
    const std::vector<std::string>& done = ctx.world.researched(player);
    if (done.empty()) return base;
    return data::fold_upgrade_whole_field(*up, done, "Abil", abil, field, base);
}

sim::Fixed OrderRules::unit_energy_cost(const MatchContext& ctx, const sim::Unit& unit, const std::string& abil) const {
    static const bool kOld = std::getenv("OMC_UNIT_ENERGY_COST_OLD") != nullptr;
    const sim::Fixed cost = player_energy_cost(ctx, unit.player, abil);
    return kOld ? cost : sim::behavior_scaled(unit, &sim::BehaviorExtras::energy_cost, cost);
}

sim::Fixed OrderRules::player_energy_cost(const MatchContext& ctx, std::int32_t player, const std::string& abil) const {
    const sim::Fixed base = ability_energy_cost(*ctx.cat, abil);
    const data::UpgradeCatalog* up = ctx.research ? ctx.research->upgrades() : nullptr;
    const data::Catalog::Entry* e = ctx.cat->find("CAbil", abil);
    if (!abil_upgrade_fold || !up || player < 0 || !e || (e->tag != "CAbilBehavior" && (spell_energy_fields_old() || e->tag.rfind("CAbilEffect", 0) != 0))) return base;
    return fold_energy_cost(*up, ctx.world.researched(player), abil, base);
}

std::optional<data::Catalog::MorphSpec> OrderRules::player_morph_spec(const MatchContext& ctx, std::int32_t player,
                                                                      const std::string& abil) const {
    if (!ctx.cat) return std::nullopt;
    const data::UpgradeCatalog* up = ctx.research ? ctx.research->upgrades() : nullptr;
    if (!morph_upgrade_fold || !up || player < 0) return ctx.cat->morph_spec(abil);
    const std::vector<std::string>& done = ctx.world.researched(player);
    if (done.empty()) return ctx.cat->morph_spec(abil);
    return ctx.cat->morph_spec(abil, [&](const std::string& field, double base) {
        return data::fold_upgrade_whole_field(*up, done, "Abil", abil, field, base);
    });
}

bool OrderRules::morph_start_blocked(const MatchContext& ctx, std::uint32_t id, const std::string& morph_abil) {
    if (id < ctx.world.units().size() && ctx.world.units()[id].land_early) return true;
    if (std::getenv("OMC_MORPH_QUEUE_OPEN") || !ctx.cat || id >= ctx.world.units().size()) return false;
    sim::Fixed f;
    return ctx.world.pending_progress(id, f) && ctx.cat->ability_disables_class(morph_abil, "CAbilQueue");
}

bool OrderRules::effect_cancel_live(const MatchContext& ctx, std::uint32_t id) {
    if (id >= ctx.world.units().size()) return false;
    const sim::Unit& u = ctx.world.units()[id];
    if (!u.alive) return false;
    if (ctx.world.is_channelling(id) || ctx.world.is_healing(id)) return true;
    return !u.orders.empty() && u.orders.front().type == sim::OrderType::Cast;
}

std::string OrderRules::cocoon_of(const MatchContext& ctx, const sim::Unit& u) const {
    static const bool kCocoonOld = std::getenv("OMC_COCOON_CANCEL_OLD") != nullptr;
    if (!kCocoonOld && ctx.cat && u.id < ctx.world.units().size() && ctx.world.is_morphing(u.id))
        if (const auto ma = kept.morph_abil.find(u.id); ma != kept.morph_abil.end())
            if (const auto ms = ctx.cat->morph_spec(ma->second);
                ms && ms->chain.size() >= 2 && ms->chain.front() != ms->target &&
                    ctx.cat->find("CUnit", ms->chain.front()))
                return ms->chain.front();
    return {};
}

std::string OrderRules::cocoon_unit(const MatchContext& ctx, const sim::Unit& u) const {
    const std::string c = cocoon_of(ctx, u);
    return c == u.catalog_id ? std::string() : c;
}

void OrderRules::burrow_last_target(const MatchContext& ctx, std::uint32_t id, bool down, const std::string& abil) {
    static const bool kLastTargetOld = std::getenv("OMC_LAST_TARGET_OLD") != nullptr;
    if (kLastTargetOld || abil.empty() || !morph_keeps_last_target(*ctx.cat, abil)) {
        sim::set_burrowed(ctx.world, id, down);
        return;
    }
    keep_last_target(ctx.world.unit(id));
    sim::set_burrowed(ctx.world, id, down);
    sim::Unit& w = ctx.world.unit(id);
    if (!w.has_last_target) return;
    const sim::Order& o = w.last_target_order;
    if (o.target != sim::kNoTarget && (o.target >= ctx.world.units().size() || !ctx.world.units()[o.target].alive)) {
        w.has_last_target = false;
        return;
    }
    const bool moves = o.type == sim::OrderType::Move;
    const bool can = !w.burrowed || (moves ? w.can_burrow_move : w.can_burrow_attack);
    if (can) w.orders.assign(1, o);
}

bool OrderRules::start_burrow(const MatchContext& ctx, std::uint32_t id, bool down) {
    const sim::Unit& u = ctx.world.units()[id];
    if (!u.alive || u.burrowed == down || ctx.world.is_burrowing(id)) return false;
    std::string abil = ctx.cat->burrow_ability(u.catalog_id);
    if (!down) {
        const std::string variant = ctx.cat->burrowed_variant(u.catalog_id);
        abil = variant.empty() ? std::string() : ctx.cat->unburrow_ability(variant);
    }
    if (ability_off(ctx, id, abil)) return false;
    if (!timed_burrow) {
        burrow_last_target(ctx, id, down, abil);
        sim::ScriptAccess::name_form(ctx.world, id, abil);
        return true;
    }
    const auto ms = abil.empty() ? std::nullopt : player_morph_spec(ctx, u.player, abil);
    if (!ms || ms->transient) {
        burrow_last_target(ctx, id, down, abil);
        sim::ScriptAccess::name_form(ctx.world, id, abil);
        return true;
    }
    static const bool kLastTargetOld = std::getenv("OMC_LAST_TARGET_OLD") != nullptr;
    const bool keeps = !kLastTargetOld && morph_keeps_last_target(*ctx.cat, abil);
    if (keeps) keep_last_target(ctx.world.unit(id));
    const sim::Fixed rd_min = morph_start_delay
        ? sim::Fixed::from_double(std::max(0.0, ms->random_delay_min)) : sim::Fixed();
    const sim::Fixed rd_max = morph_start_delay
        ? sim::Fixed::from_double(std::max(0.0, ms->random_delay_max)) : sim::Fixed();
    const bool started = ctx.world.begin_burrow(id, down, sim::Fixed::from_double(ms->stats_delay),
                                             sim::Fixed::from_double(ms->order_time), rd_min, rd_max);
    if (started) sim::ScriptAccess::name_form(ctx.world, id, abil);
    if (started && keeps) ctx.world.unit(id).last_target_pending = true;
    static const bool kFormOld = std::getenv("OMC_BURROW_FORM_OLD") != nullptr;
    if (started && !kFormOld && ctx.world.is_burrowing(id)) {
        const std::string& base = ctx.world.units()[id].catalog_id;
        const std::string to = down ? ms->target : base;
        if (!to.empty() && ctx.cat->unit_flag(to, "Cloaked")) ctx.world.unit(id).cloaked = true;
        else if (!down) ctx.world.unit(id).cloaked = ctx.cat->unit_flag(base, "Cloaked");
    }
    return started;
}

bool OrderRules::start_depot(const MatchContext& ctx, std::uint32_t id, bool down) {
    const sim::Unit& u = ctx.world.units()[id];
    static const bool kTargetOld = std::getenv("OMC_DEPOT_CARD_TARGET_OLD") != nullptr;
    static const bool kQueueOld = std::getenv("OMC_DEPOT_REVERSE_OLD") != nullptr;
    auto abil_for = [&](bool to) {
        const std::string lower = ctx.cat->depot_lower_ability(u.catalog_id);
        std::string abil = lower;
        if (!to && !lower.empty())
            if (const auto ms = ctx.cat->morph_spec(lower)) abil = ctx.cat->morph_button_ability(ms->target, "Raise");
        return abil;
    };
    auto spec_for = [&](bool to) {
        const std::string abil = abil_for(to);
        return abil.empty() ? std::nullopt : player_morph_spec(ctx, u.player, abil);
    };
    if (!u.abils_off.empty() && ability_off(ctx, id, abil_for(down))) return false;
    if (!kTargetOld && u.alive && ctx.world.is_depot_morphing(id) && u.depot_to != down) {
        if (kQueueOld) {
            const bool pending = u.depot_flag_in.raw() > 0;
            ctx.world.cancel_depot_morph(id);
            if (pending) return true;
        } else {
            const auto ms = spec_for(down);
            if (!ms) return false;
            return ctx.world.queue_depot_morph(id, down, sim::Fixed::from_double(ms->collide_delay),
                                            sim::Fixed::from_double(ms->order_time));
        }
    }
    if (!u.alive || u.lowered == down || ctx.world.is_depot_morphing(id)) return false;
    if (!timed_depot) return down ? ctx.world.lower(id) : ctx.world.raise(id);
    const auto ms = spec_for(down);
    if (!ms) return down ? ctx.world.lower(id) : ctx.world.raise(id);
    return ctx.world.begin_depot_morph(id, down, sim::Fixed::from_double(ms->collide_delay),
                                    sim::Fixed::from_double(ms->order_time));
}

bool OrderRules::start_morph(const MatchContext& ctx, std::uint32_t caster, const std::string& morph_abil) {
    const PlayerView view(ctx, caster < ctx.world.units().size() ? ctx.world.units()[caster].player : -1);
    const sim::Unit& u = ctx.world.units()[caster];
    static const bool kNeutralMorphOld = std::getenv("OMC_SCRIPT_NEUTRAL_MORPH_OLD") != nullptr;
    const bool neutral = morph_as_player == kNeutralMorphCaster && !kNeutralMorphOld;
    const std::int32_t mp = neutral ? -1 : (morph_as_player >= 0 ? morph_as_player : ctx.cfg.human_player);
    if (!u.alive || u.player != mp) return false;
    const auto ms = player_morph_spec(ctx, mp, morph_abil);
    if (!ms || ms->target.empty()) return false;
    if (!neutral && !MeleeGame::card_unit_allow_old() && !ctx.world.unit_allowed(mp, ms->target)) {
        ctx.world.report_error(mp, sim::CmdError::TechRequirementsNotMet);
        return false;
    }
    auto delta = morph_charge(*ctx.cat, u.catalog_id, morph_abil);
    if (neutral) delta = {0, 0};
    sim::Player no_bank;
    sim::Player& hp = neutral ? no_bank : ctx.world.player(mp);
    if (hp.minerals < delta.first || hp.gas < delta.second) return false;
    if (morph_start_blocked(ctx, caster, morph_abil)) return false;
    const sim::Unit target_body = research_body(ctx, ms->target, mp);
    static const bool kMorphFoodOld = std::getenv("OMC_MORPH_FOOD_OLD") != nullptr;
    if (!kMorphFoodOld && !neutral) {
        const sim::Fixed food_delta = target_body.supply_uses - u.supply_uses;
        if (food_delta.raw() > 0 && !ctx.world.supply_room(mp, food_delta)) {
            ctx.world.report_error(mp, sim::CmdError::NotEnoughFood);
            return false;
        }
    }
    const std::int32_t proto = ctx.world.add_spawn_proto(target_body);
    ctx.world.clear_zone(caster);
    const double lock_s = morph_lock_seconds(*ms, morph_lock_order);
    const sim::Fixed t = lock_s > 0 ? sim::Fixed::from_double(lock_s) : sim::Fixed();
    const std::string fin = ctx.cat->morph_finish_behavior(morph_abil);
    const std::uint32_t fin_tag =
        (!fin.empty() && ctx.cat->behavior_is_permanent(fin)) ? behavior_id_hash(fin) : 0u;
    std::vector<sim::MorphStep> steps;
    if (morph_swap_at_data) {
        std::string last_unit;
        std::int32_t last_proto = -1;
        for (const MorphStepPlan& sp : morph_step_plan(*ms, lock_s)) {
            if (sp.unit != last_unit) {
                last_unit = sp.unit;
                last_proto = sp.unit == ms->target ? proto : ctx.world.add_spawn_proto(research_body(ctx, sp.unit, mp));
            }
            steps.push_back({sp.at, last_proto, sp.type, sp.vitals});
        }
    }
    ctx.world.begin_morph(caster, proto, t, fin_tag, std::move(steps),
                       morph_extras(*ctx.cat, *ms, morph_start_delay, morph_behaviors_sim));
    if (!ctx.world.is_morphing(caster)) return false;
    sim::ScriptAccess::name_form(ctx.world, caster, morph_abil);
    kept.morph_abil[caster] = morph_abil;
    kept.morph_paid[caster] = delta;
    hp.minerals -= delta.first;
    hp.gas -= delta.second;
    return true;
}

bool OrderRules::morph_command_allowed(const MatchContext& ctx, std::uint32_t body,
                                       const std::string& morph_abil) const {
    const PlayerView view(ctx, ctx.cfg.human_player);
    if (!ctx.cat || morph_abil.empty() || body >= ctx.world.units().size()) return false;
    const sim::Unit& u = ctx.world.units()[body];
    if (!u.alive || u.player != ctx.cfg.human_player || u.constructing || u.catalog_id.empty())
        return false;
    bool carries = false;
    for (const std::string& ab : ctx.cat->array_links("CUnit", u.catalog_id, "AbilArray"))
        if (ab == morph_abil) { carries = true; break; }
    if (!carries) return false;
    std::string req;
    bool found_execute = false;
    for (const data::Catalog::CommandCardLayout& c : ctx.cat->unit_command_cards(u.catalog_id))
        for (const data::Catalog::CommandCardSlot& sl : c.slots) {
            if (sl.type != "AbilCmd" || sl.ability != morph_abil || sl.command.empty()) continue;
            const std::string r = ctx.cat->button_requirement(sl.ability, sl.command);
            if (sl.command == "Execute") {
                req = r;
                found_execute = true;
            } else if (!found_execute && req.empty()) {
                req = r;
            }
        }
    if (req.empty()) return true;
    const data::TechState st = tech_state_of(ctx, ctx.cfg.human_player, body);
    return data::eval_requirement(*ctx.cat, req, "Use", st) &&
           !data::requirement_hidden(*ctx.cat, req, st);
}

bool OrderRules::root_site(const MatchContext& ctx, const CameraRig& camera, std::int32_t player, const std::string& abil,
                           std::uint32_t id, sim::Fixed& x, sim::Fixed& y) {
    if (!ctx.cat || id >= ctx.world.units().size()) return false;
    const auto ms = ctx.cat->morph_spec(abil);
    if (!ms || ms->target.empty()) return false;
    double fx = 0.5, fy = 0.5;
    if (ctx.cat->unit_placement_grid_phase(ms->target, fx, fy)) {
        auto snap = [](sim::Fixed v, double phase) {
            return sim::Fixed::from_double(std::floor(v.to_double() - phase + 0.5) + phase);
        };
        x = snap(x, fx);
        y = snap(y, fy);
    }
    if (x.to_double() < 0.0 || y.to_double() < 0.0 || x.to_double() > double(camera.map_w) ||
        y.to_double() > double(camera.map_h))
        return false;
    sim::Unit proto = make_unit(*ctx.cat, ms->target, player);
    proto.speed = sim::Fixed();
    return ctx.world.morph_site_ok(proto, x, y, id);
}

void OrderRules::start_automatic_builds(const MatchContext& ctx) {
    const std::size_t n = ctx.world.units().size();
    if (!kept.build_baselined) {
        kept.build_seen.assign(n, 1);
        kept.build_baselined = true;
    }
    for (std::size_t nid = kept.build_seen.size(); nid < n; ++nid) {
        kept.build_seen.push_back(1);
        const sim::Unit& nu = ctx.world.units()[nid];
        if (!nu.alive || nu.constructing || nu.player < 0 || nu.catalog_id.empty()) continue;
        auto bt = auto_build_time.find(nu.catalog_id);
        if (bt == auto_build_time.end()) {
            bt = auto_build_time.emplace(nu.catalog_id, automatic_build_time(ctx, nu.catalog_id)).first;
        }
        if (bt->second > 0) {
            sim::Fixed start_hp = sim::Fixed::from_raw(nu.hp_max.raw() / 10);
            if (start_hp.raw() <= 0) start_hp = sim::Fixed::from_int(1);
            ctx.world.start_construction(std::uint32_t(nid), sim::Fixed::from_double(bt->second), start_hp);
        }
    }
}

int OrderRules::run_morph_autocast(const MatchContext& ctx) {
    static const bool kOld = std::getenv("OMC_MORPH_AUTOCAST_OLD") != nullptr;
    if (kOld || !ctx.cat) return 0;
    auto key = [](std::uint32_t id, const std::string& a) { return std::to_string(id) + "|" + a; };
    auto set_off = [&](std::uint32_t id, const std::string& a) {
        if (ctx.casts) ctx.casts->set_autocast(id, a, false);
        else kept.autocast_off[key(id, a)] = true;
    };
    auto is_on = [&](std::uint32_t id, const std::string& a) {
        if (ctx.casts) return ctx.casts->autocast_state(ctx.world, id, a);
        return !kept.autocast_off.count(key(id, a)) && ctx.cat->ability_autocast(a).on_by_default;
    };
    int started = 0;
    const std::size_t n = ctx.world.units().size();
    if (!tumor_spread_old()) start_automatic_builds(ctx);
    for (std::uint32_t id = 0; id < n; ++id) {
        const sim::Unit& u = ctx.world.units()[id];
        if (!u.alive || u.player < 0 || u.catalog_id.empty()) {
            kept.autocast_was_morphing.erase(id);
            continue;
        }
        if (ctx.world.is_morphing(id)) {
            kept.autocast_was_morphing[id] = true;
            continue;
        }
        if (const auto w = kept.autocast_was_morphing.find(id); w != kept.autocast_was_morphing.end()) {
            kept.autocast_was_morphing.erase(w);
            if (const auto m = kept.morph_abil.find(id); m != kept.morph_abil.end())
                for (const std::string& a : ctx.cat->morph_finish_autocast_off(m->second)) set_off(id, a);
        }
        if (u.constructing || u.loaded || !u.orders.empty()) continue;
        auto it = autocast_cache.find(u.catalog_id);
        if (it == autocast_cache.end()) {
            it = autocast_cache.emplace(u.catalog_id, autocast_offers(ctx, u.catalog_id)).first;
        }
        if (it->second.empty()) continue;
        sim::Fixed f;
        if (ctx.world.pending_progress(id, f) || ctx.world.queued_count(id) > 0) continue;
        for (const MorphAutocast& mc : it->second) {
            if (!mc.automatic && !is_on(id, mc.abil)) continue;
            bool blocked = false;
            for (std::uint32_t tag : mc.not_behaviors)
                for (const sim::BehaviorInstance& b : u.behaviors)
                    if (b.src == tag) blocked = true;
            if (blocked) continue;
            const PlayerView view(ctx, u.player);
            const std::string needs = ctx.cat->layered_on() ? ctx.cat->button_requirement(mc.abil, "Execute") : mc.requirement;
            if (!needs.empty() &&
                !data::eval_requirement(*ctx.cat, needs, "Use", tech_state_of(ctx, u.player, id)))
                continue;
            morph_as_player = u.player;
            const bool ok = start_morph(ctx, id, mc.abil);
            morph_as_player = -1;
            if (ok) {
                kept.autocast_was_morphing[id] = true;
                ++started;
                break;
            }
        }
    }
    return started;
}

bool OrderRules::next_ready_approach(const MatchContext& ctx, std::uint32_t& id, DefenderApproach& ready) {
    for (auto it = kept.defender_approach.lower_bound(id); it != kept.defender_approach.end();) {
        id = it->first;
        ready = it->second;
        if (id >= ctx.world.units().size() || !ctx.world.units()[id].alive) {
            it = kept.defender_approach.erase(it);
            continue;
        }
        const sim::Unit& u = ctx.world.units()[id];
        const sim::Fixed dx = ready.x - u.x, dy = ready.y - u.y;
        const sim::Fixed reach = ready.range + u.radius;
        if (dx * dx + dy * dy <= reach * reach) {
            kept.defender_approach.erase(it);
            return true;
        }
        if (u.orders.empty() || u.orders.front().type != sim::OrderType::Move || u.orders.front().tx != ready.ox ||
            u.orders.front().ty != ready.oy) {
            it = kept.defender_approach.erase(it);
            continue;
        }
        ++it;
    }
    return false;
}

bool OrderRules::next_ready_walk(const MatchContext& ctx, std::uint32_t& id, RootWalk& ready) {
    for (auto it = kept.root_walks.lower_bound(id); it != kept.root_walks.end();) {
        id = it->first;
        ready = it->second;
        if (id >= ctx.world.units().size() || !ctx.world.unit(id).alive || ctx.world.is_morphing(id)) {
            it = kept.root_walks.erase(it);
            continue;
        }
        const sim::Unit& u = ctx.world.unit(id);
        const bool walking = !u.orders.empty() && u.orders.front().type == sim::OrderType::Move &&
                             u.orders.front().tx == ready.x && u.orders.front().ty == ready.y;
        if (!u.orders.empty() && !walking) {
            it = kept.root_walks.erase(it);
            continue;
        }
        const double dx = u.x.to_double() - ready.x.to_double(), dy = u.y.to_double() - ready.y.to_double();
        const double d2 = dx * dx + dy * dy;
        static const bool kRootCrowdOld = std::getenv("OMC_ROOT_CROWD_OLD") != nullptr;
        const bool there = !kRootCrowdOld && u.arrived && u.arrive_x == ready.x && u.arrive_y == ready.y;
        if (d2 <= 0.01 || (!walking && d2 <= (there ? 1.265625 : 1.0))) return true;
        if (!walking) {
            it = kept.root_walks.erase(it);
            continue;
        }
        ++it;
    }
    return false;
}

bool OrderRules::morph_blocks_queue(const MatchContext& ctx, std::uint32_t id) const {
    static const bool kOld = std::getenv("OMC_MORPH_QUEUE_OPEN") != nullptr;
    if (kOld || !ctx.cat || !ctx.world.is_morphing(id)) return false;
    const auto it = kept.morph_abil.find(id);
    return it != kept.morph_abil.end() && ctx.cat->ability_disables_class(it->second, "CAbilQueue");
}

int OrderRules::load_all_into(const MatchContext& ctx, std::uint32_t tid, double radius, std::int32_t player, bool trigger, bool queued) {
    int issued = 0;
    {
        if (tid >= ctx.world.units().size()) return 0;
        const Unit& t = ctx.world.unit(tid);
        if (!t.alive || t.player != player || t.cargo_space <= 0) return 0;
        int room = t.cargo_space - ctx.world.cargo_used(tid);
        const int places = sim::cargo_places(ctx.world, tid);
        for (const Unit& u : ctx.world.units()) {
            if (room <= 0 || issued >= places) break;
            if (!u.alive || u.player != player || u.id == tid || u.loaded || u.cargo_size <= 0 ||
                u.cargo_space > 0 || u.flying)
                continue;
            if (t.load_require_race >= 0 && u.race_index != t.load_require_race) continue;
            if (!t.load_require_types.empty() &&
                std::find(t.load_require_types.begin(), t.load_require_types.end(), u.catalog_id) ==
                    t.load_require_types.end())
                continue;
            if (std::find(t.load_exclude_types.begin(), t.load_exclude_types.end(), u.catalog_id) !=
                t.load_exclude_types.end())
                continue;
            const double dx = u.x.to_double() - t.x.to_double(), dy = u.y.to_double() - t.y.to_double();
            const double reach = radius + t.radius.to_double() + u.radius.to_double();
            if (dx * dx + dy * dy > reach * reach) continue;
            ctx.world.issue(u.id, sim::Order{sim::OrderType::Load, sim::Fixed(), sim::Fixed(), tid}, queued, true,
                trigger);
            room -= u.cargo_size;
            ++issued;
        }
    }
    return issued;
}

}
