#include "match_internal.hpp"
#include "omc/sim/script_access.hpp"

namespace omc::app {

namespace {

bool carries_ability(const MatchContext& ctx, const sim::Unit& u, const std::string& abil) {
    for (const std::string& ab : ctx.cat->array_links("CUnit", u.catalog_id, "AbilArray"))
        if (ab == abil) return true;
    return false;
}

bool holds_behavior_of(const MatchContext& ctx, std::uint32_t id, const std::string& abil) {
    static const bool kOld = std::getenv("OMC_SCRIPT_TOGGLE_HELD_OLD") != nullptr;
    if (kOld) return false;
    for (const std::string& beh : ctx.cat->array_links("CAbil", abil, "BehaviorArray")) {
        const sim::HeldBehavior held = sim::ScriptAccess::behavior(ctx.world, id, behavior_id_hash(beh));
        if (held.applied + held.innate > 0) return true;
    }
    return false;
}

bool abil_cost_old() {
    static const bool v = std::getenv("OMC_SCRIPT_ABIL_COST_OLD") != nullptr;
    return v;
}

}

bool ScriptOrders::toggled_on(const MatchContext& ctx, std::uint32_t id, const std::string& abil) {
    const sim::Unit& u = ctx.world.units()[id];
    for (const std::string& beh : ctx.cat->array_links("CAbil", abil, "BehaviorArray")) {
        if (beh.empty()) continue;
        if (ctx.cat->cloak_drain(beh) ? u.cloaked : !ctx.cat->behavior_weapon_enable(beh).empty() && u.toggle_wpn_on) return true;
        const sim::HeldBehavior held = sim::ScriptAccess::behavior(ctx.world, id, behavior_id_hash(beh));
        if (held.applied + held.innate > 0) return true;
    }
    return false;
}

bool ScriptOrders::toggle_cooling(const MatchContext& ctx, std::uint32_t id, const std::string& abil) const {
    const auto ready = toggle_ready.find(std::make_pair(id, abil));
    return ready != toggle_ready.end() && ctx.world.tick() < ready->second;
}

float ScriptOrders::cooldown_shown(const MatchContext& ctx, const std::vector<std::uint32_t>& units, const std::string& abil,
                                   const std::string& command) const {
    static const bool kOld = std::getenv("OMC_TOGGLE_COOLDOWN_SHOWN_OLD") != nullptr;
    if (kOld || !ctx.cat || command == "Off" || toggle_ready.empty()) return 0.0f;
    const double whole = ability_cooldown_sec(*ctx.cat, abil).to_double() * double(sim::World::kTicksPerSecond);
    float soonest = -1.0f;
    for (const std::uint32_t id : units) {
        if (id >= ctx.world.units().size() || !ctx.world.units()[id].alive || !carries_ability(ctx, ctx.world.units()[id], abil)) continue;
        const auto ready = toggle_ready.find(std::make_pair(id, abil));
        const int left = ready == toggle_ready.end() ? 0 : std::max(0, ready->second - int(ctx.world.tick()));
        const float part = whole > 0.0 ? std::min(1.0f, float(double(left) / whole)) : 0.0f;
        if (soonest < 0.0f || part < soonest) soonest = part;
    }
    return std::max(0.0f, soonest);
}

void ScriptOrders::cool_toggle(const MatchContext& ctx, std::uint32_t id, const std::string& abil) {
    const std::int64_t whole = sim::Fixed::from_int(1).raw(), ticks = std::int64_t(ability_cooldown_sec(*ctx.cat, abil).raw()) * int(sim::World::kTicksPerSecond);
    if (ticks > 0) toggle_ready[std::make_pair(id, abil)] = ctx.world.tick() + int((ticks + whole / 2) / whole);
}

std::optional<bool> ScriptOrders::toggle_cloak(const MatchContext& ctx, const OrderRules& rules, const ScriptCommand& order) {
    static const bool kScriptCloakOld = std::getenv("OMC_SCRIPT_CLOAK_OLD") != nullptr;
    if (order.tag != "CAbilBehavior" || kScriptCloakOld || !ctx.world.units()[order.unit].can_cloak())
        return std::nullopt;
    const std::uint32_t id = order.unit;
    const std::string& abil = order.abil;
    const int cmd = order.cmd;
    bool is_cloak = false;
    for (const std::string& beh : ctx.cat->array_links("CAbil", abil, "BehaviorArray"))
        if (ctx.cat->cloak_drain(beh)) is_cloak = true;
    if (is_cloak) {
        sim::Unit& w = ctx.world.unit(id);
        if (cmd == 1) {
            if (w.cloaked) ctx.world.set_cloak(id, false);
            return true;
        }
        if (w.cloaked) return true;
        const sim::Fixed cost = rules.unit_energy_cost(ctx, w, abil);
        static const bool kCoolOld = std::getenv("OMC_CLOAK_COOLDOWN_OLD") != nullptr;
        if ((!kCoolOld && toggle_cooling(ctx, id, abil)) || w.energy < cost || !ctx.world.set_cloak(id, true)) return false;
        w.energy = w.energy - cost;
        if (!kCoolOld) cool_toggle(ctx, id, abil);
        return true;
    }
    return std::nullopt;
}

std::optional<bool> ScriptOrders::toggle_behavior(const MatchContext& ctx, const OrderRules& rules, const ScriptCommand& order) {
    static const bool kScriptBehaviorOld = std::getenv("OMC_SCRIPT_BEHAVIOR_TOGGLE_OLD") != nullptr;
    if (order.tag != "CAbilBehavior" || kScriptBehaviorOld || (order.cmd != 0 && order.cmd != 1)) return std::nullopt;
    const std::uint32_t id = order.unit;
    const sim::Unit& u = ctx.world.units()[order.unit];
    const std::string& abil = order.abil;
    const int cmd = order.cmd;
    const bool carries = carries_ability(ctx, u, abil);
    if (!carries || u.constructing) return false;
    static const bool kToggleRulesOld = std::getenv("OMC_SCRIPT_TOGGLE_RULES_OLD") != nullptr;
    const auto toggle_key = std::make_pair(id, abil);
    static const bool kExpiredOld = std::getenv("OMC_TOGGLE_EXPIRED_OLD") != nullptr;
    if (!kExpiredOld && !toggled_on(ctx, id, abil)) toggled.erase(toggle_key);
    sim::Fixed toggle_cost;
    if (!kToggleRulesOld) {
        bool toggle_flag = false;
        for (const core::XmlNode& n : ctx.cat->resolved("CAbil", abil))
            if ((n.name == "Flags" || n.name == "FlagArray") && n.attr_or("index", "") == "Toggle")
                toggle_flag = n.attr_or("value", "") == "1";
        if (cmd == 1) {
            if (!toggle_flag || (!toggled.count(toggle_key) && !holds_behavior_of(ctx, id, abil))) return false;
        } else if (!toggled.count(toggle_key)) {
            toggle_cost = rules.unit_energy_cost(ctx, u, abil);
            if (u.energy < toggle_cost) return false;
            const auto ready = toggle_ready.find(toggle_key);
            if (ready != toggle_ready.end() && ctx.world.tick() < ready->second) return false;
        } else {
            return true;
        }
    }
    bool any = false;
    for (const std::string& beh : ctx.cat->array_links("CAbil", abil, "BehaviorArray")) {
        const sim::EffectRef ref = behavior_effect(*ctx.cat, ctx.world, beh);
        if (ref < 0) continue;
        if (cmd == 0) {
            if (ctx.world.add_script_behavior(id, ref)) any = true;
        } else {
            ctx.world.remove_script_behavior(id, ref);
            sim::ScriptAccess::remove_innate(ctx.world, id, behavior_id_hash(beh));
            any = true;
        }
    }
    if (any && !kToggleRulesOld) {
        if (cmd == 0) {
            sim::Unit& tu = ctx.world.unit(id);
            tu.energy = tu.energy - toggle_cost;
            toggled.insert(toggle_key);
            const double cd = ability_cooldown_sec(*ctx.cat, abil).to_double();
            if (cd > 0.0) toggle_ready[toggle_key] = ctx.world.tick() + int(cd * double(sim::World::kTicksPerSecond) + 0.5);
        } else {
            toggled.erase(toggle_key);
        }
    }
    return any;
}

std::optional<bool> ScriptOrders::repair(const MatchContext& ctx, const ScriptCommand& order) {
    static const bool kScriptRepairOld = std::getenv("OMC_SCRIPT_REPAIR_OLD") != nullptr;
    static const bool kRepairRulesOld = std::getenv("OMC_SCRIPT_REPAIR_RULES_OLD") != nullptr;
    const bool kind = is_repair_ability(*ctx.cat, order.abil) || (order.tag == "CAbilRepair" && !order.classes_old);
    if (!kind || kScriptRepairOld) return std::nullopt;
    const std::uint32_t id = order.unit;
    const sim::Unit& u = ctx.world.units()[order.unit];
    const std::string& abil = order.abil;
    const int cmd = order.cmd;
    const std::uint32_t target = order.target;
    if (!kRepairRulesOld && cmd != 0) return false;
    if (u.constructing) return false;
    const bool carries = carries_ability(ctx, u, abil);
    if (!carries || !ctx.world.repair_target_ok(id, target)) return false;
    sim::Order o;
    o.type = sim::OrderType::Repair;
    o.target = target;
    return ctx.world.issue(id, o, order.queued, true, true);
}

std::optional<bool> ScriptOrders::fill_hangar(const MatchContext& ctx, const ScriptCommand& order) {
    static const bool kScriptHangarOld = std::getenv("OMC_SCRIPT_HANGAR_OLD") != nullptr;
    if (order.tag != "CAbilArmMagazine" || kScriptHangarOld || order.cmd < 0 ||
        ctx.cat->calldown_magazine(order.abil)) return std::nullopt;
    const std::uint32_t id = order.unit;
    const sim::Unit& u = ctx.world.units()[order.unit];
    const std::string& abil = order.abil;
    const bool carries = carries_ability(ctx, u, abil);
    if (!carries || u.constructing || !ctx.world.hosts_interceptors(id)) return false;
    return ctx.world.hangar_enqueue(id);
}

std::optional<bool> ScriptOrders::land(const MatchContext& ctx, const CameraRig& camera, const ScriptCommand& order) {
    static const bool kScriptLandOld = std::getenv("OMC_SCRIPT_LAND_OLD") != nullptr;
    if (order.tag != "CAbilMorphPlacement" || kScriptLandOld || !order.has_point ||
        !ctx.world.units()[order.unit].flying) return std::nullopt;
    const std::uint32_t id = order.unit;
    sim::Fixed x = order.x, y = order.y;
    if (!OrderRules::land_site(ctx, camera, id, x, y)) return false;
    return ctx.world.order_land(id, x, y);
}

std::optional<bool> ScriptOrders::train(const MatchContext& ctx, const OrderRules& rules, const ScriptCommand& order) {
    static const bool kScriptTrainOld = std::getenv("OMC_SCRIPT_TRAIN_OLD") != nullptr;
    if ((order.tag != "CAbilTrain" && order.tag != "CAbilArmMagazine") || kScriptTrainOld || order.cmd < 0)
        return std::nullopt;
    const std::uint32_t id = order.unit;
    const sim::Unit& u = ctx.world.units()[order.unit];
    const std::string& abil = order.abil;
    const int cmd = order.cmd;
    const bool carries = carries_ability(ctx, u, abil);
    if (!carries || u.constructing || rules.morph_blocks_queue(ctx, id)) return false;
    const std::string index = std::string(order.tag == "CAbilTrain" ? "Train" : "Ammo") + std::to_string(cmd + 1);
    const auto row = ctx.cat->ability_info_row(abil, index);
    if (!row || row->unit.empty()) return false;
    const std::int32_t payer = order.rules_old ? ctx.cfg.human_player : u.player;
    const double ft = OrderRules::folded_train_time(ctx, payer, abil, index, row->time);
    data::UnitCost c = data::unit_cost(*ctx.cat, row->unit);
    if (!abil_cost_old() && !(order.tag == "CAbilTrain" && ctx.world.has_train_rows())) {
        c.minerals = std::max(0, c.minerals + row->minerals);
        c.gas = std::max(0, c.gas + row->gas);
    }
    const sim::Unit proto = make_unit(*ctx.cat, row->unit, u.player);
    return MeleeCommands::train(ctx.world, id, proto, c.minerals, c.gas, ft > 0
        ? sim::Fixed::from_double(ft) : sim::Fixed(),
                                MeleeCommands::kPendingCap, std::max(1, row->unit_count));
}

std::optional<bool> ScriptOrders::warp_in(const MatchContext& ctx, const ScriptCommand& order) {
    static const bool kScriptWarpOld = std::getenv("OMC_SCRIPT_WARP_TRAIN_OLD") != nullptr;
    if (order.tag != "CAbilWarpTrain" || kScriptWarpOld || order.cmd < 0 || !order.has_point) return std::nullopt;
    const std::uint32_t id = order.unit;
    const sim::Unit& u = ctx.world.units()[order.unit];
    const std::string& abil = order.abil;
    const int cmd = order.cmd;
    const bool carries = carries_ability(ctx, u, abil);
    if (!carries || u.constructing) return false;
    const auto row = ctx.cat->ability_info_row(abil, "Train" + std::to_string(cmd + 1));
    if (!row || row->unit.empty() || !ctx.cat->find("CUnit", row->unit)) return false;
    data::UnitCost c = data::unit_cost(*ctx.cat, row->unit);
    if (!abil_cost_old()) {
        c.minerals = std::max(0, c.minerals + row->minerals);
        c.gas = std::max(0, c.gas + row->gas);
    }
    const sim::Unit proto = make_unit(*ctx.cat, row->unit, u.player);
    const double rate = ctx.cat->warp_progress_rate(row->unit, ctx.world.power_level_at(order.x, order.y, u.player));
    const sim::Fixed forming =
        row->time > 0 ? sim::Fixed::from_double(row->time / (rate > 0 ? rate : 1.0)) : sim::Fixed();
    const sim::Fixed charge = row->warp_charge > 0 ? sim::Fixed::from_double(row->warp_charge) : sim::Fixed();
    static const bool kFieldOld = std::getenv("OMC_SCRIPT_WARP_FIELD_OLD") != nullptr;
    return ctx.world.warp_train(id, proto, order.x, order.y, forming, charge, c.minerals, c.gas, kFieldOld);
}

std::optional<bool> ScriptOrders::load(const MatchContext& ctx, const ScriptCommand& order) {
    static const bool kScriptLoadOld = std::getenv("OMC_SCRIPT_LOAD_OLD") != nullptr;
    if (order.tag != "CAbilTransport" || kScriptLoadOld || (order.cmd != 0 && order.cmd != 4)) return std::nullopt;
    const std::uint32_t id = order.unit;
    const sim::Unit& u = ctx.world.units()[order.unit];
    const std::string& abil = order.abil;
    const int cmd = order.cmd;
    const std::uint32_t target = order.target;
    if (u.cargo_space <= 0 || u.constructing) return false;
    static const bool kScriptLoadAllOld = std::getenv("OMC_SCRIPT_LOAD_ALL_OLD") != nullptr;
    static const bool kScriptLoadCheckOld = std::getenv("OMC_SCRIPT_LOAD_CHECK_OLD") != nullptr;
    if (cmd == 4) {
        const double radius = std::atof(ctx.cat->scalar("CAbil", abil, "SearchRadius").value_or("0").c_str());
        return radius > 0.0 &&
            OrderRules::load_all_into(ctx, id, radius, u.player, !kScriptLoadAllOld, !kScriptLoadAllOld &&
                order.queued) > 0;
    }
    if (target >= ctx.world.units().size() || target == id) return false;
    const sim::Unit& pu = ctx.world.units()[target];
    if (!pu.alive || pu.loaded || pu.player != u.player || pu.cargo_size <= 0 || pu.cargo_space > 0) return false;
    if (!kScriptLoadCheckOld) {
        const sim::Unit& tr = u;
        const sim::Unit& cg = pu;
        if (cg.flying) return false;
        if (tr.max_cargo_size > 0 && cg.cargo_size > tr.max_cargo_size) return false;
        if (tr.load_require_race >= 0 && cg.race_index != tr.load_require_race) return false;
        if (!tr.load_require_types.empty() &&
            std::find(tr.load_require_types.begin(), tr.load_require_types.end(),
                cg.catalog_id) == tr.load_require_types.end())
            return false;
        if (std::find(tr.load_exclude_types.begin(), tr.load_exclude_types.end(),
            cg.catalog_id) != tr.load_exclude_types.end())
            return false;
        if (tr.cargo_space - ctx.world.cargo_used(tr.id) < cg.cargo_size || sim::cargo_places(ctx.world, tr.id) <= 0) return false;
    }
    if (u.speed.raw() > 0)
        return ctx.world.issue(id, sim::Order{sim::OrderType::Load, sim::Fixed(), sim::Fixed(), target}, order.queued,
            true, true);
    return ctx.world.issue(target, sim::Order{sim::OrderType::Load, sim::Fixed(), sim::Fixed(), id}, order.queued,
        true, true);
}

std::optional<bool> ScriptOrders::cancel_queue(const MatchContext& ctx, const ScriptCommand& order) {
    static const bool kScriptQueueOld = std::getenv("OMC_SCRIPT_QUEUE_CANCEL_OLD") != nullptr;
    if (order.tag != "CAbilQueue" || kScriptQueueOld || order.cmd != 0) return std::nullopt;
    const std::uint32_t id = order.unit;
    const sim::Unit& u = ctx.world.units()[order.unit];
    const std::string& abil = order.abil;
    static const bool kScriptQueueAbilOld = std::getenv("OMC_SCRIPT_QUEUE_ABIL_OLD") != nullptr;
    if (!kScriptQueueAbilOld) {
        const bool carries = carries_ability(ctx, u, abil);
        if (!carries) return false;
    }
    return ctx.world.cancel_train(id);
}

std::optional<bool> ScriptOrders::build(const MatchContext& ctx, const OrderRules& rules, const ScriptCommand& order) {
    static const bool kScriptBuildOld = std::getenv("OMC_SCRIPT_BUILD_OLD") != nullptr;
    if (order.tag != "CAbilBuild" || kScriptBuildOld || order.cmd < 0 || !order.has_point) return std::nullopt;
    const std::uint32_t id = order.unit;
    const sim::Unit& u = ctx.world.units()[order.unit];
    const std::string& abil = order.abil;
    const int cmd = order.cmd;
    const bool carries = carries_ability(ctx, u, abil);
    if (!carries || u.constructing) return false;
    const auto row = ctx.cat->ability_info_row(abil, "Build" + std::to_string(cmd + 1));
    if (!row || row->unit.empty() || !ctx.cat->find("CUnit", row->unit)) return false;
    ScriptBuild b;
    b.worker = id;
    b.x = order.x;
    b.y = order.y;
    double sfx = 0.5, sfy = 0.5;
    if (ctx.cat->unit_placement_grid_phase(row->unit, sfx, sfy)) {
        b.x = sim::Fixed::from_double(std::floor(order.x.to_double() - sfx + 0.5) + sfx);
        b.y = sim::Fixed::from_double(std::floor(order.y.to_double() - sfy + 0.5) + sfy);
    }
    b.unit = row->unit;
    b.abil = abil;
    b.time = row->time;
    if (!order.queued) {
        if (!order.rules_old && !build_fits(ctx, b)) return false;
        builds.erase(std::remove_if(builds.begin(), builds.end(),
                                            [&](const ScriptBuild& s) { return s.worker == id; }),
                             builds.end());
        static const bool kBuildReplaceOld = std::getenv("OMC_SCRIPT_BUILD_REPLACE_OLD") != nullptr;
        if (!kBuildReplaceOld) {
            const auto spent = paid.find(id);
            if (spent != paid.end()) {
                ctx.world.cancel_worker_build(id, spent->second.first, spent->second.second);
                paid.erase(spent);
            }
            return start_build(ctx, rules, b);
        }
        if (!ctx.world.worker_committed(id)) return start_build(ctx, rules, b);
    }
    builds.push_back(std::move(b));
    return true;
}

std::optional<bool> ScriptOrders::harvest(const MatchContext& ctx, const ScriptCommand& order) {
    if (order.tag != "CAbilHarvest") return std::nullopt;
    const std::uint32_t id = order.unit;
    const std::uint32_t target = order.target;
    if (target >= ctx.world.units().size() || !ctx.world.units()[target].alive) return false;
    sim::Unit& w = ctx.world.unit(id);
    w.gather_target = target;
    w.gathers_gas = ctx.world.units()[target].is_gas;
    return ctx.world.issue(id, sim::Order{sim::OrderType::Gather, sim::Fixed(), sim::Fixed(), sim::kNoTarget},
        order.queued, true, true);
}

std::optional<bool> ScriptOrders::cast(const MatchContext& ctx, const ScriptCommand& order) {
    static const bool kPassOld = std::getenv("OMC_REDIRECT_ROADS_OLD") != nullptr;
    const bool passed_on = !kPassOld && (order.tag == "CAbilRedirectInstant" || order.tag == "CAbilRedirectTarget");
    if (!passed_on && order.tag != "CAbilEffectTarget" && order.tag != "CAbilEffectInstant") return std::nullopt;
    if (passed_on && (order.cmd != 0 || ctx.world.cargo_used(order.unit) <= 0)) return false;
    static const bool kScriptChannelOld = std::getenv("OMC_SCRIPT_CHANNEL_OLD") != nullptr;
    if (order.cmd == 1 && !kScriptChannelOld) return ctx.world.cancel_channel(order.unit);
    if (!ctx.casts) return std::nullopt;
    static const bool held = std::getenv("OMC_SCRIPT_CAST_HELD_OLD") == nullptr;
    static const bool kAimOld = std::getenv("OMC_SCRIPT_AIM_OLD") != nullptr;
    const AbilTargetMode aim = kAimOld ? AbilTargetMode::Unit : ability_target_mode(*ctx.cat, order.abil);
    if (aim == AbilTargetMode::Instant) return ctx.casts->cast_now(ctx.world, order.unit, order.abil, order.unit, order.queued, held);
    if (order.target < ctx.world.units().size()) {
        if (ctx.casts->cast_now(ctx.world, order.unit, order.abil, order.target, order.queued, held)) return true;
        const sim::Unit& t = ctx.world.units()[order.target];
        return (aim == AbilTargetMode::Point || aim == AbilTargetMode::UnitOrPoint) && t.alive && ctx.casts->cast_now_point(ctx.world, order.unit, order.abil, t.x, t.y, order.queued, held);
    }
    if (order.has_point)
        return ctx.casts->cast_now_point(ctx.world, order.unit, order.abil, order.x, order.y, order.queued, held);
    return ctx.casts->cast_now(ctx.world, order.unit, order.abil, order.unit, order.queued, held);
}

bool ScriptOrders::build_fits(const MatchContext& ctx, const ScriptBuild& b) const {
    const PlayerView view(ctx, ctx.world.units()[b.worker].player);
    const sim::Unit& w = ctx.world.units()[b.worker];
    sim::Unit proto = make_unit(*ctx.cat, b.unit, w.player);
    proto.speed = sim::Fixed();
    const data::UnitCost c = data::build_charge(*ctx.cat, b.unit, w.catalog_id, b.abil);
    const auto spent = paid.find(b.worker);
    const bool back = spent != paid.end() && ctx.world.has_worker_build(b.worker);
    const sim::Player& pp = ctx.world.player(w.player);
    return pp.minerals + (back ? spent->second.first : 0) >= c.minerals &&
        pp.gas + (back ? spent->second.second : 0) >= c.gas &&
           ctx.world.worker_build_fits(b.worker, b.x, b.y, proto);
}

bool ScriptOrders::start_build(const MatchContext& ctx, const OrderRules& rules, const ScriptBuild& b) {
    if (!ctx.cat || b.worker >= ctx.world.units().size()) return false;
    const sim::Unit& w = ctx.world.units()[b.worker];
    if (!w.alive) return false;
    const PlayerView view(ctx, w.player);
    sim::Unit proto = make_unit(*ctx.cat, b.unit, w.player);
    proto.speed = sim::Fixed();
    const data::UnitCost c = data::build_charge(*ctx.cat, b.unit, w.catalog_id, b.abil);
    const sim::Player& pp = ctx.world.player(w.player);
    if (pp.minerals < c.minerals || pp.gas < c.gas) return false;
    const bool started = ctx.world.issue_worker_build(b.worker, b.x, b.y, proto, c.minerals, c.gas,
                                                   b.time > 0 ? sim::Fixed::from_double(b.time) : sim::Fixed(),
                                                   sim::Fixed::from_int(2), rules.build_verb_for(ctx, b.worker));
    if (started) paid[b.worker] = {c.minerals, c.gas};
    return started;
}

void ScriptOrders::release(std::uint32_t id) {
    static const bool kBuildClearOld = std::getenv("OMC_SCRIPT_BUILD_CLEAR_OLD") != nullptr;
    if (kBuildClearOld || builds.empty()) return;
    builds.erase(std::remove_if(builds.begin(), builds.end(),
                                        [&](const ScriptBuild& s) { return s.worker == id; }),
                         builds.end());
}

void ScriptOrders::run_builds(const MatchContext& ctx, const OrderRules& rules) {
    std::vector<std::uint32_t> busy;
    for (std::size_t i = 0; i < builds.size();) {
        const ScriptBuild& b = builds[i];
        if (b.worker >= ctx.world.units().size() || !ctx.world.units()[b.worker].alive) {
            builds.erase(builds.begin() + long(i));
            continue;
        }
        if (ctx.world.worker_committed(b.worker) ||
            std::find(busy.begin(), busy.end(), b.worker) != busy.end()) {
            busy.push_back(b.worker);
            ++i;
            continue;
        }
        busy.push_back(b.worker);
        const sim::Unit& w = ctx.world.units()[b.worker];
        const PlayerView view(ctx, w.player);
        const data::UnitCost c = data::build_charge(*ctx.cat, b.unit, w.catalog_id, b.abil);
        const sim::Player& pp = ctx.world.player(w.player);
        if (pp.minerals < c.minerals || pp.gas < c.gas) {
            static const bool kBuildPayOld = std::getenv("OMC_SCRIPT_BUILD_PAY_OLD") != nullptr;
            if (kBuildPayOld) {
                ++i;
            } else {
                builds.erase(builds.begin() + long(i));
            }
            continue;
        }
        start_build(ctx, rules, b);
        builds.erase(builds.begin() + long(i));
    }
}

}
