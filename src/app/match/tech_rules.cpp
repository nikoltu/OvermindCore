#include "match_internal.hpp"
#include "omc/rules/addon_kind.hpp"

namespace omc::app {

std::int32_t OrderRules::addon_kind_of(const data::Catalog& cat, const std::string& unit_id) {
    return addon_kind(cat, unit_id);
}

static std::string addon_form_of(const data::Catalog& cat, const std::string& addon, std::int32_t kind) {
    for (const std::string& abil : cat.array_links("CUnit", addon, "AbilArray"))
        if (const auto spec = cat.morph_spec(abil); spec && OrderRules::addon_kind_of(cat, spec->target) == kind) return spec->target;
    return std::string();
}

sim::World::AddonBodyFactory addon_body_factory(const data::Catalog& cat) {
    return [&cat](const sim::Unit& host, std::int32_t kind, sim::Unit& body) {
        if (host.catalog_id.empty()) return false;
        for (const data::Catalog::BuildProduct& bp : cat.unit_build_products(host.catalog_id))
            if (OrderRules::addon_kind_of(cat, bp.unit) == kind) {
                body = make_unit(cat, bp.unit, host.player);
                return true;
            }
        if (kind != sim::World::kAddonBoth) return false;
        for (const data::Catalog::BuildProduct& bp : cat.unit_build_products(host.catalog_id)) {
            if (OrderRules::addon_kind_of(cat, bp.unit) == sim::World::kAddonNone) continue;
            body = make_unit(cat, bp.unit, host.player);
            body.catalog_id = addon_form_of(cat, bp.unit, kind);
            return true;
        }
        return false;
    };
}

const std::string& OrderRules::behavior_id_of_tag(const MatchContext& ctx, std::uint32_t tag) const {
    static const std::string kNone;
    if (!ctx.cat) return kNone;
    if (behavior_tags.empty())
        for (const std::string& id : ctx.cat->ids("CBehavior")) behavior_tags[behavior_id_hash(id)] = id;
    auto it = behavior_tags.find(tag);
    return it == behavior_tags.end() ? kNone : it->second;
}

data::TechState OrderRules::tech_state_of(const MatchContext& ctx, int player, std::uint32_t producer) const {
    data::TechState st;
    for (const std::string& up : ctx.world.researched(player))
        if (!up.empty()) st.upgrades[up] = 1;
    if (player >= 0) ctx.world.pending_research_by_type(player, st.upgrades_queued);
    if (player >= 0)
        for (const sim::Unit& u : ctx.world.units()) {
            if (!u.alive || u.player != player || u.catalog_id.empty()) continue;
            if (u.constructing) ++st.units_queued[u.catalog_id];
            else ++st.units_complete[u.catalog_id];
        }
    if (player >= 0) ctx.world.pending_by_type(player, st.units_queued);
    add_producer_tech(ctx, st, producer);
    return st;
}

const data::TechState& OrderRules::gate_tech_state(const MatchContext& ctx, std::uint64_t epoch, std::uint32_t caster) {
    GateTech& g = gate_tech;
    const int player = ctx.world.units()[caster].player;
    if (g.epoch != epoch || g.player != player) {
        g.st = tech_state_of(ctx, player);
        g.ammo.clear();
        for (const sim::Unit& u : ctx.world.units())
            if (u.alive && u.magazine_ammo && u.loaded && !u.catalog_id.empty()) g.ammo.push_back(u.id);
        g.epoch = epoch;
        g.player = player;
        g.caster = sim::kNoTarget;
    }
    if (g.caster != caster) {
        g.st.at_unit.clear();
        g.st.at_unit_queued.clear();
        g.st.behaviors.clear();
        add_producer_tech(ctx, g.st, caster, &g);
        g.caster = caster;
    }
    return g.st;
}

std::vector<OrderRules::InnateLink> OrderRules::innate_links(const MatchContext& ctx, const std::string& unit_id) {
    std::vector<InnateLink> out;
    for (const std::string& b : ctx.cat->array_links("CUnit", unit_id, "BehaviorArray")) {
        if (b.empty() || !ctx.cat->find("CBehavior", b)) continue;
        if (!ctx.cat->array_links("CBehavior", b, "RemoveValidatorArray").empty()) continue;
        InnateLink link;
        link.id = b;
        bool enabled = true;
        for (const std::string& v : ctx.cat->array_links("CBehavior", b, "DisableValidatorArray")) {
            const data::Catalog::Entry* ve = v.empty() ? nullptr : ctx.cat->find("CValidator", v);
            std::string where = "SourceUnit";
            if (ve)
                for (const core::XmlNode& n : ctx.cat->resolved("CValidator", v))
                    if (n.name == "WhichLocation") where = n.attr_or("Value", n.attr_or("value", where));
            if (!ve || ve->tag != "CValidatorLocationCreep" || where != "SourceUnit") {
                enabled = false;
                break;
            }
            link.on_creep.push_back(ctx.cat->scalar("CValidator", v, "Find").value_or("1") != "0");
        }
        if (enabled) out.push_back(std::move(link));
    }
    return out;
}

void OrderRules::add_producer_tech(const MatchContext& ctx, data::TechState& st, std::uint32_t producer,
                                   GateTech* gate) const {
    if (ctx.cat && producer < ctx.world.units().size()) {
        const sim::Unit& p = ctx.world.units()[producer];
        const std::int32_t kind = ctx.world.addon_of(producer);
        if (kind == sim::World::kAddonBoth && p.addon_body < ctx.world.units().size()) ++st.at_unit[ctx.world.units()[p.addon_body].catalog_id];
        else if (kind != sim::World::kAddonNone && !p.catalog_id.empty())
            for (const data::Catalog::BuildProduct& bp : ctx.cat->unit_build_products(p.catalog_id))
                if (addon_kind_of(*ctx.cat, bp.unit) == kind) { ++st.at_unit[bp.unit]; break; }
        if (p.addon_building != 0 && !p.catalog_id.empty())
            for (const data::Catalog::BuildProduct& bp : ctx.cat->unit_build_products(p.catalog_id))
                if (addon_kind_of(*ctx.cat, bp.unit) == p.addon_building) {
                    ++st.at_unit_queued[bp.unit];
                    break;
                }
        if (gate) {
            ctx.world.pending_at_producer(producer, st.at_unit_queued);
            for (const std::uint32_t id : gate->ammo)
                if (ctx.world.units()[id].transport_id == producer) ++st.at_unit[ctx.world.units()[id].catalog_id];
        } else {
            ctx.world.pending_at_producer(producer, st.at_unit_queued, st.at_unit);
        }
        for (const sim::BehaviorInstance& b : p.behaviors) {
            if (b.src == 0 || b.innate) continue;
            const std::string id = behavior_id_of_tag(ctx, b.src);
            if (id.empty()) continue;
            ++st.at_unit[id];
            ++st.behaviors[id];
        }
        static const bool kUnitBehReqOld = std::getenv("OMC_UNIT_BEHAVIOR_REQ_OLD") != nullptr;
        if (!kUnitBehReqOld && p.alive && !p.catalog_id.empty()) {
            const std::string& form = burrow_form_id(*ctx.cat, p);
            std::vector<InnateLink> fresh;
            const std::vector<InnateLink>* links = &fresh;
            if (gate) {
                auto it = gate->innate.find(form);
                if (it == gate->innate.end()) it = gate->innate.emplace(form, innate_links(ctx, form)).first;
                links = &it->second;
            } else {
                fresh = innate_links(ctx, form);
            }
            for (const InnateLink& l : *links) {
                if (st.behaviors.count(l.id)) continue;
                bool enabled = true;
                for (const bool want : l.on_creep)
                    if (ctx.world.creep().is_creep(p.x, p.y) != want) enabled = false;
                if (!enabled) continue;
                ++st.at_unit[l.id];
                ++st.behaviors[l.id];
            }
        }
    }
}

std::string OrderRules::card_unit_id(const MatchContext& ctx, const sim::Unit& u) const {
    static const bool kOld = std::getenv("OMC_LAND_CARD_OLD") != nullptr;
    if (!kOld && ctx.cat && u.flying && !u.catalog_id.empty()) {
        const std::string air = ctx.cat->liftoff_target(u.catalog_id);
        if (!air.empty() && ctx.cat->find("CUnit", air)) return air;
    }
    static const bool kBurrowOld = std::getenv("OMC_BURROW_CARD_OLD") != nullptr;
    if (!kBurrowOld && ctx.cat && u.burrowed && !u.catalog_id.empty()) {
        const std::string var = ctx.cat->burrowed_variant(u.catalog_id);
        if (!var.empty() && var != u.catalog_id && ctx.cat->find("CUnit", var)) return var;
    }
    const std::string cocoon = cocoon_unit(ctx, u);
    if (!cocoon.empty()) return cocoon;
    return u.catalog_id;
}

std::string OrderRules::train_ability_listed(const MatchContext& ctx, std::uint32_t producer,
                                             const std::string& unit_id, bool at_site) const {
    if (!ctx.cat || producer >= ctx.world.units().size()) return {};
    const sim::Unit& p = ctx.world.units()[producer];
    auto in = [&](const std::vector<data::Catalog::TrainProduct>& ps) -> std::string {
        for (const data::Catalog::TrainProduct& tp : ps)
            if (tp.unit == unit_id) return tp.ability;
        return {};
    };
    std::string a = in(ctx.cat->unit_train_products(p.catalog_id));
    if (a.empty()) a = in(ctx.cat->unit_train_products(card_unit_id(ctx, p)));
    if (a.empty()) a = in(ctx.cat->unit_warp_products(p.catalog_id));
    if (a.empty())
        if (const auto sb = ctx.cat->unit_spawn_behavior(p.catalog_id))
            if (!sb->unit.empty()) a = in(ctx.cat->unit_train_products(sb->unit));
    if (a.empty() && at_site && !hall_needs_builder) {
        std::set<std::string> seen;
        for (const sim::Unit& w : ctx.world.units()) {
            if (!w.alive || w.player != p.player || !w.is_worker || w.catalog_id.empty()) continue;
            if (!seen.insert(w.catalog_id).second) continue;
            for (const data::Catalog::BuildProduct& bp : ctx.cat->unit_build_products(w.catalog_id))
                if (bp.unit == unit_id) return bp.ability;
        }
    }
    return a;
}

sim::BuildVerb OrderRules::build_verb_for(const MatchContext& ctx, std::uint32_t builder) const {
    if (!ctx.cat || builder >= ctx.world.units().size()) return build_verb;
    const std::string& id = ctx.world.units()[builder].catalog_id;
    if (id.empty()) return build_verb;
    return worker_build_verb(*ctx.cat, id);
}

bool OrderRules::ability_off(const MatchContext& ctx, std::uint32_t id, const std::string& ability) {
    if (id >= ctx.world.units().size()) return false;
    const sim::Unit& u = ctx.world.units()[id];
    return !u.abils_off.empty() && !ability.empty() && sim::World::ability_off(u, behavior_id_hash(ability));
}

bool OrderRules::unpowered_offer_blocked(const MatchContext& ctx, std::uint32_t id, const std::string& ability) {
    if (!ctx.cat || id >= ctx.world.units().size()) return false;
    if (ability_off(ctx, id, ability)) return true;
    const sim::Unit& u = ctx.world.units()[id];
    if (!sim::power_disabled(u) || u.catalog_id.empty()) return false;
    if (!ctx.cat->disables_abils_unpowered(u.catalog_id)) return false;
    const std::vector<std::string> allow = ctx.cat->unpowered_enabled_abilities(u.catalog_id);
    return std::find(allow.begin(), allow.end(), ability) == allow.end();
}

double OrderRules::folded_train_time(const MatchContext& ctx, std::int32_t player, const std::string& ability, const std::string& command,
                                    double base) {
    if (!ctx.research || player < 0) return base;
    const data::UpgradeCatalog* up = ctx.research->upgrades();
    if (!up) return base;
    return data::fold_upgrade_field(*up, ctx.world.researched(player), "Abil", ability,
                                    "InfoArray[" + command + "].Time", base);
}

sim::Unit OrderRules::research_body(const MatchContext& ctx, const std::string& unit_id, std::int32_t player) {
    const data::UpgradeCatalog* up = ctx.research ? ctx.research->upgrades() : nullptr;
    if (!ctx.upgrade_fold_new || !up || player < 0) return make_unit(*ctx.cat, unit_id, player);
    const std::vector<std::string>& done = ctx.world.researched(player);
    sim::Unit u = make_unit_upgraded(*ctx.cat, *up, unit_id, player, done);
    u.upgrades_folded = sim::RuleAccess::upgrade_level(ctx.world, player);
    return u;
}

std::string OrderRules::land_addon_unit(const MatchContext& ctx, std::uint32_t id) {
    if (!ctx.cat || id >= ctx.world.units().size()) return {};
    const sim::Unit& u = ctx.world.units()[id];
    if (u.catalog_id.empty() || (u.addon_dx.raw() == 0 && u.addon_dy.raw() == 0)) return {};
    for (const data::Catalog::BuildProduct& bp : ctx.cat->unit_build_products(u.catalog_id))
        if (bp.instant_placement && addon_kind_of(*ctx.cat, bp.unit) != sim::World::kAddonNone) return bp.unit;
    return {};
}

bool OrderRules::land_site(const MatchContext& ctx, const CameraRig& camera, std::uint32_t id, sim::Fixed& x,
                           sim::Fixed& y) {
    if (id >= ctx.world.units().size()) return false;
    const sim::Unit& u = ctx.world.units()[id];
    if (!u.alive || !u.flying) return false;
    double fx = 0.5, fy = 0.5;
    if (ctx.cat && ctx.cat->unit_placement_grid_phase(u.catalog_id, fx, fy)) {
        auto snap = [](sim::Fixed v, double phase) {
            return sim::Fixed::from_double(std::floor(v.to_double() - phase + 0.5) + phase);
        };
        x = snap(x, fx);
        y = snap(y, fy);
    }
    const bool in_bounds = x.to_double() >= 0.0 && y.to_double() >= 0.0 && x.to_double() <= double(camera.map_w) &&
                           y.to_double() <= double(camera.map_h);
    return in_bounds && (u.lift_lock.raw() <= 0 || ctx.world.can_wait_to_land(id)) && ctx.world.can_land(id, x, y);
}

}
