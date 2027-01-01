#include "match_internal.hpp"
#include "omc/sim/set_down.hpp"

namespace omc::app {

void MeleeGame::begin_research(int player, const std::string& id, sim::Fixed delay, std::uint32_t producer,
                               int minerals, int gas) {
    if (ctx_.research) ctx_.research->begin(player, id, delay, producer, minerals, gas);
}

const std::vector<std::string>& MeleeGame::researched(int player) const {
    static const std::vector<std::string> kNone{};
    return ctx_.research ? ctx_.research->researched(player) : kNone;
}

int MeleeGame::research_in_progress() const {
    return ctx_.research ? ctx_.research->in_progress() : 0;
}

const char* MeleeGame::player_order_refusal(int player, const std::vector<std::uint32_t>& units) const {
    static const bool kForeignOld = std::getenv("OMC_FOREIGN_ORDER_OLD") != nullptr;
    if (kForeignOld || player < 0) return nullptr;
    for (const std::uint32_t id : units) {
        if (id >= world_.units().size() || !world_.units()[id].alive) continue;
        if (world_.units()[id].player != player) return "YouCantControlThatUnit";
    }
    return nullptr;
}

bool MeleeGame::order_unit(std::uint32_t id, const sim::Order& o, bool queued) {
    TimedOrder t;
    t.unit_id = id;
    t.order = o;
    t.queued = queued;
    return ctx_.match.command(cfg_.human_player, t);
}

bool MeleeGame::stop_unit(std::uint32_t id) {
    TimedOrder t;
    t.unit_id = id;
    t.is_stop = true;
    return ctx_.match.command(cfg_.human_player, t);
}

bool MeleeGame::rally_unit(std::uint32_t id, sim::Fixed x, sim::Fixed y, bool queued, int row) {
    TimedOrder t;
    t.unit_id = id;
    t.is_command = true;
    t.command.kind = sim::CommandKind::RallySet;
    t.command.x = x;
    t.command.y = y;
    if (!sim::SetDown::rally_queue_old()) {
        t.queued = queued;
        t.command.addon_kind = row;
    }
    return ctx_.match.command(cfg_.human_player, t);
}

bool MeleeGame::rally_selection(sim::Fixed x, sim::Fixed y, bool queued) {
    bool any = false;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const Unit& u = world_.unit(id);
        if (!u.alive || u.player != cfg_.human_player) continue;
        const std::string props = u.flying ? cat_->liftoff_target(u.catalog_id) : u.catalog_id;
        const std::string rally = props.empty() ? std::string() : cat_->unit_rally_ability(props);
        if (rally.empty()) continue;
        rally_unit(id, x, y, queued, cat_->rally_command_serves_workers(rally, armed_.cast_cmd) ? sim::kWorkerRallyRow : 0);
        any = true;
    }
    return any;
}

bool MeleeGame::train_unit(std::uint32_t producer, const sim::Unit& proto, int minerals, int gas, sim::Fixed time,
                           int pending_cap, int count) {
    const int n = count > 1 ? count : 1;
    if (!MeleeCommands::can_train(world_, producer, proto, minerals * n, gas * n, pending_cap, n).allowed()) return false;
    TimedOrder t;
    t.unit_id = producer;
    t.is_command = true;
    t.command.kind = sim::CommandKind::Train;
    t.command.proto = proto;
    t.command.mineral_cost = minerals;
    t.command.gas_cost = gas;
    t.command.build_time = time;
    t.command.count = n;
    return ctx_.match.command(cfg_.human_player, t);
}

bool MeleeGame::worker_build(std::uint32_t worker, sim::Fixed x, sim::Fixed y, const sim::Unit& proto, int minerals,
                             int gas, sim::Fixed time, sim::Fixed arrive, sim::BuildVerb verb) {
    TimedOrder t;
    t.unit_id = worker;
    t.is_command = true;
    t.command.kind = sim::CommandKind::WorkerBuild;
    t.command.proto = proto;
    t.command.x = x;
    t.command.y = y;
    t.command.mineral_cost = minerals;
    t.command.gas_cost = gas;
    t.command.build_time = time;
    t.command.arrive = arrive;
    t.command.verb = verb;
    const bool sent = net_ && net_->takes_orders();
    const bool taken = ctx_.match.command(cfg_.human_player, t);
    if (sent && taken && !ctx_.match.executing()) net_builds_.push_back({worker, minerals, gas});
    return taken;
}

static bool action_check_old() {
    static const bool v = std::getenv("OMC_ACTION_CHECK_OLD") != nullptr;
    return v;
}

bool MeleeGame::remote_cue_blocked() const {
    static const bool kOld = std::getenv("OMC_ACTION_CUE_OLD") != nullptr;
    return remote_act_ && !kOld;
}

bool MeleeGame::route_action() const {
    return !Match::command_bus_old() && !Match::action_bus_old() && cfg_.human_player >= 0 && !replay_drive_ &&
           !ctx_.match.executing() && rules_depth_ == 0 && script_orders_.depth == 0 &&
               order_rules_.morph_as_player < 0;
}

bool MeleeGame::act(ClientAction a) {
    if (!route_action()) return dispatch_action(a);
    std::vector<std::uint32_t> own;
    for (const std::uint32_t id : a.units)
        if (ctx_.match.controls(cfg_.human_player, id)) own.push_back(id);
    if (own.empty() && !a.units.empty()) return false;
    if (own.size() > 500) own.resize(500);
    a.units = std::move(own);
    a.page = armed_.card_page;
    if (a.kind == ActionKind::CastTarget || a.kind == ActionKind::CastPoint || a.kind == ActionKind::CastInstant ||
        a.kind == ActionKind::Cast) {
        a.lead = human_lead_caster();
        if (armed_.cast_queued) a.flags = std::uint8_t(a.flags | 8);
    }
    TimedOrder t;
    t.is_action = true;
    t.unit_id = a.units.empty() ? 0 : a.units.front();
    t.action = std::move(a);
    return ctx_.match.command(cfg_.human_player, t);
}

bool MeleeGame::run_action(std::int32_t player, const ClientAction& a) {
    if (player < 0 || std::uint8_t(a.kind) == 0 || std::uint8_t(a.kind) > kActionKindLast) return false;
    const int was_player = cfg_.human_player;
    bool same_sel = player == was_player;
    if (same_sel && action_check_old()) {
        std::vector<std::uint32_t> own_now;
        for (const std::uint32_t id : selection_)
            if (id < world_.units().size() && world_.units()[id].player == player) own_now.push_back(id);
        same_sel = own_now == a.units;
    } else if (same_sel) {
        same_sel = selection_ == a.units;
    }
    const bool swap_sel = !same_sel;
    const bool swap_page = a.page != armed_.card_page;
    const bool queued = (a.flags & 8) != 0;
    const bool swap_queued = queued != armed_.cast_queued;
    std::vector<std::uint32_t> was_selection;
    const int was_page = armed_.card_page;
    const std::uint32_t was_lead = lead_override_;
    const bool was_acting = acting_, was_queued = armed_.cast_queued;
    cfg_.human_player = player;
    if (swap_sel) {
        was_selection = selection_;
        selection_ = a.units;
    }
    if (swap_page) armed_.card_page = a.page;
    if (swap_queued) armed_.cast_queued = queued;
    lead_override_ = a.lead;
    acting_ = true;
    const bool was_remote = remote_act_;
    remote_act_ = player != was_player || replay_drive_;
    LogRecorder* rec = ctx_.match.recorder();
    if (rec) rec->add_action(world_.tick(), ctx_.match.issuer(player), a);
    bool ok = false;
    {
        LogRecorder::Mute mute(rec);
        ok = dispatch_action(a);
    }
    remote_act_ = was_remote;
    cfg_.human_player = was_player;
    if (swap_sel) selection_ = std::move(was_selection);
    if (swap_page) armed_.card_page = was_page;
    if (swap_queued) armed_.cast_queued = was_queued;
    lead_override_ = was_lead;
    acting_ = was_acting;
    return ok;
}

bool MeleeGame::unit_refuses(std::uint32_t id, const ClientAction& a) const {
    if (id >= world_.units().size() || world_.units()[id].abils_off.empty()) return false;
    if (a.kind == ActionKind::CancelEffect || a.kind == ActionKind::CancelMorph) return false;
    if (a.kind == ActionKind::Unload) return world_.order_off(world_.units()[id], sim::Order{sim::OrderType::Unload});
    if (a.kind == ActionKind::LiftOff) return cat_ && ability_off(id, cat_->liftoff_ability(world_.units()[id].catalog_id));
    return ability_off(id, a.abil);
}

bool MeleeGame::dispatch_action(const ClientAction& a) {
    const PlayerView view(ctx_, cfg_.human_player);
    const auto refuses = [&](std::uint32_t id) { return unit_refuses(id, a); };
    if (std::any_of(a.units.begin(), a.units.end(), refuses)) {
        ClientAction rest = a;
        rest.units.erase(std::remove_if(rest.units.begin(), rest.units.end(), refuses), rest.units.end());
        if (rest.units.empty()) return false;
        std::vector<std::uint32_t> was = rest.units;
        selection_.swap(was);
        const bool ok = dispatch_action(rest);
        selection_.swap(was);
        return ok;
    }
    const std::uint32_t one = a.units.empty() ? sim::kNoTarget : a.units.front();
    const bool flag = (a.flags & 2) != 0;
    switch (a.kind) {
        case ActionKind::None:
        case ActionKind::PlayerRule: return false;
        case ActionKind::Gather: {
            bool any = false;
            for (const std::uint32_t id : a.units) any = control_gather(world_, cfg_.human_player, id, a.target) || any;
            return any;
        }
        case ActionKind::GatherNode: return gather_node(a);
        case ActionKind::GeyserBuild: return geyser_build(one, a.target);
        case ActionKind::AssignBuilder:
            if (!action_check_old() &&
                (one >= world_.units().size() || a.target >= world_.units().size() ||
                 world_.units()[one].player != cfg_.human_player ||
                 world_.units()[a.target].player != cfg_.human_player))
                return false;
            return one < world_.units().size() && world_.assign_builder(one, a.target);
        case ActionKind::CancelEffect: return human_cancel_effect(a.abil);
        case ActionKind::CancelMorph: return human_cancel_morph(a.abil);
        case ActionKind::SiegeDefender: return human_siege_defender(one, a.x, a.y);
        case ActionKind::Deferred: return run_deferred_action(a);
        case ActionKind::RootWalk: return start_root_walk(one, a.abil, a.x, a.y);
        case ActionKind::Burrow: return one < world_.units().size() && human_burrow(one, flag);
        case ActionKind::Depot: return one < world_.units().size() && human_depot(one, flag);
        case ActionKind::MorphSelection: action_count_ = human_morph_selection(a.abil); return action_count_ > 0;
        case ActionKind::Salvage: return human_salvage(a.abil);
        case ActionKind::Merge: return human_merge();
        case ActionKind::ToggleCloak: return human_toggle_cloak(a.abil, a.arg);
        case ActionKind::ToggleWeapon: return human_toggle_weapon(a.abil, a.arg);
        case ActionKind::ToggleCreep: return human_toggle_creep(a.abil, a.arg);
        case ActionKind::Research: return human_research(a.abil, a.arg, action_check_old() ? a.target : one);
        case ActionKind::WarpTrain: return human_warp_train(one, a.abil, a.x, a.y);
        case ActionKind::LoadAll: return human_load_all(a.abil);
        case ActionKind::AddonNow: return addon_now(one, a.abil);
        case ActionKind::LandAddon: return human_land_addon(one, a.x, a.y, a.abil);
        case ActionKind::RelocateAddon: return human_relocate_addon(one, a.x, a.y, a.abil);
        case ActionKind::Autocast: return one < world_.units().size() && toggle_autocast(one, a.abil);
        case ActionKind::AutocastSet: return set_autocast_units(a.units, a.abil, (a.flags & 4) != 0);
        case ActionKind::CastTarget: return human_cast_target(a.abil, a.target);
        case ActionKind::CastPoint: return human_cast_point(a.abil, a.x, a.y);
        case ActionKind::CastInstant: action_count_ = human_cast_instant(a.abil); return action_count_ > 0;
        case ActionKind::Unload:
            return one < world_.units().size() && world_.unload_one(one, int(a.target)) != sim::kNoTarget;
        case ActionKind::CancelTrainSlot: return one < world_.units().size() &&
            world_.cancel_train_slot(one, int(a.target));
        case ActionKind::CancelEggs: {
            bool any = false;
            for (const std::uint32_t egg : a.units) any = world_.cancel_egg(egg) || any;
            return any;
        }
        case ActionKind::CancelChannel: {
            bool any = false;
            for (const std::uint32_t id : a.units)
                if (id < world_.units().size()) any = world_.cancel_channel(id) || any;
            return any;
        }
        case ActionKind::CancelTrain: return one < world_.units().size() && world_.cancel_train(one);
        case ActionKind::CancelConstruction: {
            if (!cat_) return false;
            bool any = false;
            for (const std::uint32_t site : a.units) {
                if (site >= world_.units().size()) continue;
                const sim::Unit& b = world_.units()[site];
                const data::UnitCost bc = data::build_charge(*cat_, b.catalog_id);
                const auto rf = cat_->refund_fraction(cat_->build_ability_of(b.catalog_id), "Minerals");
                const sim::Fixed refund = rf ? sim::Fixed::from_double(*rf) : sim::Fixed::from_ratio(3, 4);
                if (world_.cancel_construction(site, bc.minerals, bc.gas, refund)) {
                    selection_.erase(std::remove(selection_.begin(), selection_.end(), site), selection_.end());
                    any = true;
                }
            }
            return any;
        }
        case ActionKind::LiftOff: {
            if (!cat_ || one >= world_.units().size()) return false;
            const auto ls = cat_->liftoff_spec(cat_->liftoff_ability(world_.units()[one].catalog_id));
            return world_.lift_off(one, ls ? sim::Fixed::from_double(ls->lock) : sim::Fixed(),
                                   ls ? sim::Fixed::from_double(ls->rise_delay) : sim::Fixed(),
                                   ls ? sim::Fixed::from_double(ls->rise) : sim::Fixed());
        }
        case ActionKind::Land: return one < world_.units().size() && world_.order_land(one, a.x, a.y);
        case ActionKind::ArmHangar: return human_arm_hangar(a.abil);
        case ActionKind::Morph: return human_morph(one, a.abil);
        case ActionKind::Cast: return human_cast(a.abil, a.target);
        case ActionKind::ReturnCargo: return human_return_cargo(one);
    }
    return false;
}

bool MeleeGame::gather_node(const ClientAction& a) {
    const std::uint32_t node = a.target;
    if (node >= world_.units().size() || cfg_.human_player < 0) return false;
    const std::uint32_t depot = size_t(cfg_.human_player) < layout_.players.size()
                                    ? layout_.players[size_t(cfg_.human_player)].base.depot
                                    : sim::kNoTarget;
    const bool gas_node = world_.unit(node).is_gas;
    bool any = false;
    for (const std::uint32_t id : a.units) {
        if (id >= world_.units().size()) continue;
        Unit& w = world_.unit(id);
        if (depot != sim::kNoTarget || !(a.flags & 16)) w.home_depot = depot;
        w.gather_target = node;
        w.gathers_gas = gas_node;
        world_.issue(id, sim::Order{sim::OrderType::Gather, sim::Fixed(), sim::Fixed(), sim::kNoTarget},
            (a.flags & 1) != 0);
        any = true;
    }
    return any;
}

bool MeleeGame::geyser_build(std::uint32_t bw, std::uint32_t geyser) {
    const PlayerView view(ctx_, cfg_.human_player);
    if (!cat_ || cfg_.human_player < 0 || bw >= world_.units().size() || geyser >= world_.units().size()) return false;
    if (!world_.unit(geyser).alive || world_.unit(geyser).resource_left <= 0 || !world_.unit(bw).alive) return false;
    if (!action_check_old() &&
        (!world_.unit(geyser).is_gas || world_.unit(geyser).player >= 0 ||
            world_.unit(bw).player != cfg_.human_player ||
         !world_.unit(bw).is_worker))
        return false;
    const std::string gas = human_gas_structure();
    const int cost = data::build_charge(*cat_, gas, world_.unit(bw).catalog_id).minerals;
    if (world_.player(cfg_.human_player).minerals < cost) return false;
    Unit& gy = world_.unit(geyser);
    sim::Unit proto = make_unit(*cat_, gas, cfg_.human_player);
    proto.speed = sim::Fixed();
    proto.is_gas = true;
    proto.resource_left = gy.resource_left;
    const sim::Fixed gpx = gy.x, gpy = gy.y;
    const double gas_time = order_rules_.production.time_of(gas);
    if (!world_.issue_worker_build(bw, gpx, gpy, proto, cost, 0,
                                   gas_time > 0.0 ? sim::Fixed::from_double(gas_time) : sim::Fixed::from_int(30),
                                   sim::Fixed::from_int(2), build_verb_for(bw)))
        return false;
    world_.unit(geyser).resource_left = 0;
    cue_build_issued(bw, gpx, gpy, gas);
    return true;
}

bool MeleeGame::addon_now(std::uint32_t worker, const std::string& structure_unit_id) {
    const PlayerView view(ctx_, cfg_.human_player);
    if (!cat_ || cfg_.human_player < 0 || worker >= world_.units().size()) return false;
    const sim::Unit& w = world_.units()[worker];
    if (!w.alive || w.player != cfg_.human_player) return false;
    sim::Fixed time;
    bool found = false, instant = false;
    std::string build_ability;
    for (const data::Catalog::BuildProduct& bp : cat_->unit_build_products(w.catalog_id))
        if (bp.unit == structure_unit_id) {
            time = bp.time > 0 ? sim::Fixed::from_double(bp.time) : sim::Fixed();
            instant = bp.instant_placement;
            build_ability = bp.ability;
            found = true;
            break;
        }
    if (!found) return false;
    const std::int32_t kind = OrderRules::addon_kind_of(*cat_, structure_unit_id);
    if (kind == sim::World::kAddonNone) return false;
    static const bool kRelocateOld = std::getenv("OMC_ADDON_RELOCATE_OLD") != nullptr;
    if (!action_check_old() &&
        (!instant || w.flying ||
            !order_rules_.production.can_produce(*cat_, build_ability, structure_unit_id, human_tech_state(worker)) ||
         (!kRelocateOld && !world_.addon_slot_clear(worker, w.x, w.y, kind))))
        return false;
    const data::UnitCost c = data::unit_cost(*cat_, structure_unit_id);
    sim::Player& hp = world_.player(cfg_.human_player);
    if (hp.minerals < c.minerals || hp.gas < c.gas) return false;
    if (!world_.build_addon(worker, kind, time)) return false;
    hp.minerals -= c.minerals;
    hp.gas -= c.gas;
    return true;
}

bool MeleeGame::land_unit(std::uint32_t id, sim::Fixed x, sim::Fixed y) {
    if (!route_action()) return world_.order_land(id, x, y);
    ClientAction a;
    a.kind = ActionKind::Land;
    a.units = {id};
    a.x = x;
    a.y = y;
    return act(a);
}

bool MeleeGame::start_root_walk(std::uint32_t id, const std::string& abil, sim::Fixed x, sim::Fixed y) {
    if (id >= world_.units().size()) return false;
    order_unit(id, sim::Order{sim::OrderType::Move, x, y, sim::kNoTarget});
    begin_root_walk(id, abil, x, y);
    return true;
}

bool MeleeGame::set_autocast_units(const std::vector<std::uint32_t>& units, const std::string& abil, bool each_old) {
    if (!cast_policy_ || !cat_) return false;
    if (toggle_hangar_auto_build(abil)) return true;
    std::uint32_t lead = sim::kNoTarget;
    if (!each_old)
        for (std::uint32_t id : units) {
            if (id >= world_.units().size()) continue;
            const sim::Unit& su = world_.units()[id];
            if (!su.alive || su.player != cfg_.human_player) continue;
            if (lead == sim::kNoTarget) lead = id;
            const std::vector<std::string> abils = cat_->array_links("CUnit", su.catalog_id, "AbilArray");
            if (std::find(abils.begin(), abils.end(), abil) != abils.end()) { lead = id; break; }
        }
    const bool turn_on = lead != sim::kNoTarget && !cast_policy_->autocast_state(world_, lead, abil);
    bool any = false;
    for (std::uint32_t id : units) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& su = world_.units()[id];
        if (!su.alive || su.player != cfg_.human_player) continue;
        if (lead != sim::kNoTarget) cast_policy_->set_autocast(id, abil, turn_on);
        else cast_policy_->toggle_autocast(world_, id, abil);
        any = true;
    }
    return any;
}

bool MeleeGame::human_halt_build(const std::string& abil) {
    if (!cat_ || cfg_.human_player < 0) return false;
    const data::Catalog::Entry* ce = cat_->find("CAbil", abil);
    if (!ce || ce->tag != "CAbilBuild") return false;
    bool any = false;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || !world_.is_building_now(id)) continue;
        order_unit(id, sim::Order{sim::OrderType::Idle, u.x, u.y, sim::kNoTarget});
        any = true;
    }
    return any;
}

bool MeleeGame::human_cancel_morph(const std::string& morph_abil) {
    const PlayerView view(ctx_, cfg_.human_player);
    if (!cat_ || cfg_.human_player < 0) return false;
    if (card_route_old() && route_action()) return act(ClientAction{ActionKind::CancelMorph, selection_, morph_abil});
    if (route_action()) {
        bool hit = false;
        for (std::uint32_t id : selection_) {
            if (id >= world_.units().size() || world_.unit(id).player != cfg_.human_player) continue;
            if (const auto rw = order_rules_.kept.root_walks.find(id); rw != order_rules_.kept.root_walks.end() &&
                rw->second.abil == morph_abil) hit = true;
            const auto it = order_rules_.kept.morph_abil.find(id);
            if (it != order_rules_.kept.morph_abil.end() && it->second == morph_abil &&
                world_.is_morphing(id)) hit = true;
        }
        if (!hit) return false;
        return act(ClientAction{ActionKind::CancelMorph, selection_, morph_abil});
    }
    bool any = false;
    for (std::uint32_t id : selection_) {
        if (id >= world_.units().size() || world_.unit(id).player != cfg_.human_player) continue;
        if (const auto rw = order_rules_.kept.root_walks.find(id); rw != order_rules_.kept.root_walks.end() &&
            rw->second.abil == morph_abil) {
            order_rules_.kept.root_walks.erase(rw);
            stop_unit(id);
            any = true;
            continue;
        }
        const auto it = order_rules_.kept.morph_abil.find(id);
        if (it == order_rules_.kept.morph_abil.end() || it->second != morph_abil || !world_.is_morphing(id)) continue;
        if (!world_.cancel_morph(id)) continue;
        const auto paid = order_rules_.kept.morph_paid.count(id)
            ? order_rules_.kept.morph_paid[id] : std::pair<std::int32_t, std::int32_t>{0, 0};
        const auto rf = cat_->refund_fraction(morph_abil, "Minerals");
        const auto rg = cat_->refund_fraction(morph_abil, "Vespene");
        sim::Player& hp = world_.player(cfg_.human_player);
        const double back_m = double(paid.first) * (rf ? *rf : 0.75);
        const double back_g = double(paid.second) * (rg ? *rg : 0.75);
        hp.minerals += std::int32_t(std::ceil(back_m - 0.125));
        hp.gas += std::int32_t(std::ceil(back_g - 0.125));
        order_rules_.kept.morph_abil.erase(id);
        order_rules_.kept.morph_paid.erase(id);
        any = true;
    }
    return any;
}

std::vector<MeleeGame::PaneQueueSlot> MeleeGame::pane_queue(std::uint32_t sel) const {
    std::vector<PaneQueueSlot> out;
    if (sel >= world_.units().size()) return out;
    const sim::Unit& u = world_.units()[sel];
    static const bool kMorphOld = std::getenv("OMC_MORPH_PANE_OLD") != nullptr;
    if (!kMorphOld && cat_ && world_.is_morphing(sel)) {
        const auto it = order_rules_.kept.morph_abil.find(sel);
        bool show = false;
        if (it != order_rules_.kept.morph_abil.end())
            for (const core::XmlNode& n : cat_->resolved("CAbil", it->second))
                if (n.name == "Flags" &&
                    n.attr_or("index", "") == "ShowProgress") show = n.attr_or("value", "0") != "0";
        if (show) {
            PaneQueueSlot s;
            s.subject = world_.morph_target_id(sel);
            if (u.morph_total.raw() > 0) {
                const double f = 1.0 - u.morph_timer.to_double() / u.morph_total.to_double();
                s.progress = float(f < 0.0 ? 0.0 : (f > 1.0 ? 1.0 : f));
            }
            s.activity = cat_->scalar("CAbil", it->second, "Activity").value_or("");
            if (s.activity.empty()) s.activity = cat_->tag_default_scalar("CAbilMorph",
                "Activity").value_or("UI/Morphing");
            out.push_back(std::move(s));
        }
    }
    for (const sim::World::QueueSlotView& q : world_.queue_view(sel)) {
        PaneQueueSlot s;
        s.subject = q.catalog_id;
        s.progress = q.progress;
        s.activity = "UI/Training";
        out.push_back(std::move(s));
    }
    for (const sim::World::ResearchSlotView& r : world_.research_at(sel)) {
        PaneQueueSlot s;
        s.subject = r.id;
        s.progress = r.progress;
        s.activity = cat_
            ? cat_->tag_default_scalar("CAbilResearch", "Activity").value_or("UI/Researching") : "UI/Researching";
        if (s.activity.empty()) s.activity = "UI/Researching";
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<std::uint32_t> MeleeGame::producers_by_queue(std::uint32_t first) const {
    std::vector<std::uint32_t> out;
    static const bool kOld = std::getenv("OMC_GROUP_PRODUCE_OLD") != nullptr;
    if (kOld || first >= world_.units().size()) {
        out.push_back(first);
        return out;
    }
    const std::string type = card_unit_id(world_.units()[first]);
    struct Cand {
        std::uint32_t id;
        std::size_t queue;
        std::size_t order;
    };
    std::vector<Cand> cands;
    for (std::size_t k = 0; k < selection_.size(); ++k) {
        const std::uint32_t id = selection_[k];
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[id];
        if (!u.alive || u.player != cfg_.human_player || u.constructing || card_unit_id(u) != type) continue;
        cands.push_back({id, pane_queue(id).size(), k});
    }
    std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
        return a.queue != b.queue ? a.queue < b.queue : a.order > b.order;
    });
    for (const Cand& c : cands) out.push_back(c.id);
    if (std::find(out.begin(), out.end(), first) == out.end()) out.push_back(first);
    return out;
}

bool MeleeGame::human_train(std::uint32_t producer, const std::string& unit_id) {
    const PlayerView view(ctx_, cfg_.human_player);
    if (!cat_ || unit_id.empty() || producer >= world_.units().size()) return false;
    const sim::Unit& p = world_.units()[producer];
    if (!p.alive || p.player != cfg_.human_player) return false;
    if (morph_blocks_queue(producer)) return false;
    sim::Fixed time;
    bool trains_it = false;
    std::string train_ability;
    int train_count = 1;
    for (const data::Catalog::TrainProduct& tp : cat_->unit_train_products(p.catalog_id))
        if (tp.unit == unit_id) {
            const double ft = folded_train_time(tp.ability, tp.command, tp.time);
            time = ft > 0 ? sim::Fixed::from_double(ft) : sim::Fixed();
            train_ability = tp.ability;
            if (!OMC_ENV_ONCE("OMC_TRAIN_PAIR_SINGLE"))
                if (const auto row = cat_->ability_info_row(tp.ability, tp.command)) train_count = row->unit_count;
            trains_it = true;
            break;
        }
    if (!trains_it) return false;
    if (unpowered_offer_blocked(producer, train_ability)) return false;
    if (!order_rules_.production.can_produce(*cat_, train_ability, unit_id, human_tech_state(producer)))
        return false;
    const data::UnitCost c = data::unit_cost(*cat_, unit_id);
    sim::Unit proto = make_unit(*cat_, unit_id, cfg_.human_player);
    return train_unit(producer, proto, c.minerals, c.gas, time, MeleeCommands::kPendingCap,
                                train_count);
}

bool MeleeGame::human_warp_train(std::uint32_t producer, const std::string& unit_id, sim::Fixed tx,
                                 sim::Fixed ty) {
    const PlayerView view(ctx_, cfg_.human_player);
    if (!cat_ || unit_id.empty() || producer >= world_.units().size()) return false;
    if (route_action()) {
        ClientAction a;
        a.kind = ActionKind::WarpTrain;
        a.units = {producer};
        a.abil = unit_id;
        a.x = tx;
        a.y = ty;
        return act(a);
    }
    const sim::Unit& p = world_.units()[producer];
    if (!p.alive || p.player != cfg_.human_player || p.constructing) return false;
    const data::Catalog::TrainProduct* found = nullptr;
    const std::vector<data::Catalog::TrainProduct> ws = cat_->unit_warp_products(p.catalog_id);
    for (const data::Catalog::TrainProduct& wp : ws)
        if (wp.unit == unit_id) { found = &wp; break; }
    if (!found) return false;
    if (unpowered_offer_blocked(producer, found->ability)) return false;
    if (!order_rules_.production.can_produce(*cat_, found->ability, found->unit, human_tech_state(producer)))
        return false;
    const sim::Unit proto = app::make_unit(*cat_, unit_id, cfg_.human_player);
    const data::UnitCost c = data::unit_cost(*cat_, unit_id);
    const double rate = cat_->warp_progress_rate(unit_id, world_.power_level_at(tx, ty, cfg_.human_player));
    const sim::Fixed forming =
        found->time > 0 ? sim::Fixed::from_double(found->time / (rate > 0 ? rate : 1.0)) : sim::Fixed();
    const sim::Fixed charge =
        found->warp_charge > 0 ? sim::Fixed::from_double(found->warp_charge) : sim::Fixed();
    return world_.warp_train(producer, proto, tx, ty, forming, charge, c.minerals, c.gas);
}

bool MeleeGame::human_build(std::uint32_t worker, const std::string& structure_unit_id) {
    const PlayerView view(ctx_, cfg_.human_player);
    if (!cat_ || structure_unit_id.empty() || worker >= world_.units().size()) return false;
    const sim::Unit& w = world_.units()[worker];
    if (!w.alive || w.player != cfg_.human_player) return false;
    sim::Fixed time;
    bool is_gas = false, builds_it = false, instant = false;
    std::string build_ability;
    for (const data::Catalog::BuildProduct& bp : cat_->unit_build_products(w.catalog_id))
        if (bp.unit == structure_unit_id) {
            time = bp.time > 0 ? sim::Fixed::from_double(bp.time) : sim::Fixed();
            is_gas = bp.is_gas;
            instant = bp.instant_placement;
            build_ability = bp.ability;
            builds_it = !ability_off(worker, build_ability);
            break;
        }
    if (!builds_it) return false;
    static const bool kRemoteOld = std::getenv("OMC_NYDUS_REMOTE_OLD") != nullptr;
    const bool remote = !kRemoteOld && !instant && !w.is_worker && w.build_charges < 0 && w.speed.raw() == 0;
    const bool charged = !instant && !w.is_worker && (w.build_charges >= 0 || remote);
    if (!instant && !w.is_worker && !charged) return false;
    if (charged && !remote && !world_.build_charge_ready(worker)) return false;
    if (!order_rules_.production.can_produce(*cat_, build_ability, structure_unit_id, human_tech_state(worker)))
        return false;
    armed_.clear_moves();
    cancel_ability_cast();
    if (instant) {
        const std::int32_t kind = OrderRules::addon_kind_of(*cat_, structure_unit_id);
        if (kind == sim::World::kAddonNone) return false;
        if (w.flying && !std::getenv("OMC_LAND_CARD_OLD")) {
            if (std::getenv("OMC_FLY_ADDON_REFUSED") || (w.lift_lock.raw() > 0 &&
                !world_.can_wait_to_land(worker))) return false;
            const data::UnitCost fc = data::unit_cost(*cat_, structure_unit_id);
            const sim::Player& fp = world_.player(cfg_.human_player);
            if (fp.minerals < fc.minerals || fp.gas < fc.gas) return false;
            armed_.land = true;
            armed_.land_unit = worker;
            armed_.land_addon = structure_unit_id;
            armed_.defender = false;
            return true;
        }
        const data::UnitCost c = data::unit_cost(*cat_, structure_unit_id);
        sim::Player& hp = world_.player(cfg_.human_player);
        if (hp.minerals < c.minerals || hp.gas < c.gas) return false;
        static const bool kRelocateOld = std::getenv("OMC_ADDON_RELOCATE_OLD") != nullptr;
        if (!kRelocateOld && !world_.addon_slot_clear(worker, w.x, w.y, kind)) {
            const std::string lift = cat_->scalar("CAbil", build_ability, "BuildMorphAbil").value_or("");
            if (lift.empty() || !cat_->liftoff_spec(lift)) return false;
            armed_.land = true;
            armed_.land_unit = worker;
            armed_.land_addon = structure_unit_id;
            armed_.defender = false;
            return true;
        }
        if (route_action()) return act(ClientAction{ActionKind::AddonNow, {worker}, structure_unit_id});
        if (!world_.build_addon(worker, kind, time)) return false;
        hp.minerals -= c.minerals;
        hp.gas -= c.gas;
        return true;
    }
    if (is_gas) {
        armed_.refinery = true;
        armed_.build = false;
        armed_.proto = make_unit(*cat_, structure_unit_id, cfg_.human_player);
        armed_.proto.speed = sim::Fixed();
        {
            const data::UnitCost bc = data::build_charge(*cat_, structure_unit_id, w.catalog_id, build_ability);
            armed_.cost = bc.minerals;
            armed_.gas_cost = bc.gas;
        }
        armed_.time = time;
        return true;
    }
    armed_.build = true;
    armed_.build_caster = charged ? worker : sim::kNoTarget;
    armed_.build_transfers_selection = charged && !remote && cat_->ability_transfers_selection(build_ability);
    armed_.proto = make_unit(*cat_, structure_unit_id, cfg_.human_player);
    armed_.proto.speed = sim::Fixed();
    {
        const data::UnitCost bc = data::build_charge(*cat_, structure_unit_id, w.catalog_id, build_ability);
        armed_.cost = bc.minerals;
        armed_.gas_cost = bc.gas;
    }
    armed_.time = time;
    return true;
}

std::uint32_t MeleeGame::place_charged_build(std::uint32_t caster, sim::Fixed x, sim::Fixed y) {
    const PlayerView view(ctx_, cfg_.human_player);
    static const bool kChargedCostOld = std::getenv("OMC_CHARGED_BUILD_COST_OLD") != nullptr;
    sim::Player& cp = world_.player(cfg_.human_player);
    if (!kChargedCostOld && (cp.minerals < armed_.cost || cp.gas < armed_.gas_cost)) return sim::kNoTarget;
    const std::uint32_t id = world_.found_charged_build(caster, armed_.proto, x, y, armed_.time);
    if (id != sim::kNoTarget && cat_) run_build_removals(*cat_, world_, caster, armed_.proto.catalog_id);
    if (id != sim::kNoTarget && !kChargedCostOld) {
        cp.minerals -= armed_.cost;
        cp.gas -= armed_.gas_cost;
    }
    if (LogRecorder* rec = ctx_.match.recorder(); rec && id != sim::kNoTarget) {
        TimedOrder t;
        t.tick = world_.tick();
        t.unit_id = caster;
        t.player = cfg_.human_player;
        t.is_command = true;
        t.command.kind = sim::CommandKind::WorkerBuild;
        t.command.proto = armed_.proto;
        t.command.x = x;
        t.command.y = y;
        t.command.build_time = armed_.time;
        t.command.mineral_cost = kChargedCostOld ? 0 : armed_.cost;
        t.command.gas_cost = kChargedCostOld ? 0 : armed_.gas_cost;
        t.note.kind = NoteKind::ChargedBuild;
        t.note.unit = caster;
        rec->add(std::move(t));
    }
    return id;
}

bool MeleeGame::human_land_addon(std::uint32_t host, sim::Fixed x, sim::Fixed y, const std::string& addon) {
    const PlayerView view(ctx_, cfg_.human_player);
    if (!cat_ || host >= world_.units().size()) return false;
    if (route_action()) {
        ClientAction a;
        a.kind = ActionKind::LandAddon;
        a.units = {host};
        a.abil = addon;
        a.x = x;
        a.y = y;
        return act(a);
    }
    const sim::Unit& u = world_.units()[host];
    if (!u.alive || !u.flying || u.player != cfg_.human_player) return false;
    const std::int32_t kind = OrderRules::addon_kind_of(*cat_, addon);
    if (kind == sim::World::kAddonNone) return false;
    sim::Fixed time;
    bool found = false;
    for (const data::Catalog::BuildProduct& bp : cat_->unit_build_products(u.catalog_id))
        if (bp.unit == addon && bp.instant_placement) {
            time = bp.time > 0 ? sim::Fixed::from_double(bp.time) : sim::Fixed();
            found = true;
            break;
        }
    if (!found) return false;
    if (!land_site(host, x, y)) return false;
    const data::UnitCost c = data::unit_cost(*cat_, addon);
    const sim::Player& hp = world_.player(cfg_.human_player);
    if (hp.minerals < c.minerals || hp.gas < c.gas) return false;
    return world_.order_land_addon(host, x, y, kind, time, c.minerals, c.gas);
}

bool MeleeGame::human_relocate_addon(std::uint32_t host, sim::Fixed x, sim::Fixed y, const std::string& addon) {
    const PlayerView view(ctx_, cfg_.human_player);
    if (!cat_ || host >= world_.units().size()) return false;
    if (route_action()) {
        ClientAction a;
        a.kind = ActionKind::RelocateAddon;
        a.units = {host};
        a.abil = addon;
        a.x = x;
        a.y = y;
        return act(a);
    }
    const sim::Unit& u = world_.units()[host];
    if (!u.alive || u.flying || u.player != cfg_.human_player) return false;
    const std::int32_t kind = OrderRules::addon_kind_of(*cat_, addon);
    if (kind == sim::World::kAddonNone) return false;
    sim::Fixed time;
    std::string ability;
    for (const data::Catalog::BuildProduct& bp : cat_->unit_build_products(u.catalog_id))
        if (bp.unit == addon && bp.instant_placement) {
            time = bp.time > 0 ? sim::Fixed::from_double(bp.time) : sim::Fixed();
            ability = bp.ability;
            break;
        }
    if (ability.empty()) return false;
    const std::string lift = cat_->scalar("CAbil", ability, "BuildMorphAbil").value_or("");
    const auto ls = lift.empty() ? std::nullopt : cat_->liftoff_spec(lift);
    if (!ls) return false;
    double fx = 0.5, fy = 0.5;
    if (cat_->unit_placement_grid_phase(u.catalog_id, fx, fy)) {
        x = sim::Fixed::from_double(std::floor(x.to_double() - fx + 0.5) + fx);
        y = sim::Fixed::from_double(std::floor(y.to_double() - fy + 0.5) + fy);
    }
    if (x.to_double() > double(camera_.map_w) || y.to_double() > double(camera_.map_h)) return false;
    const data::UnitCost c = data::unit_cost(*cat_, addon);
    sim::Player& hp = world_.player(cfg_.human_player);
    if (hp.minerals < c.minerals || hp.gas < c.gas) return false;
    if (x == u.x && y == u.y) {
        if (!world_.addon_slot_clear(host, u.x, u.y, kind) || !world_.build_addon(host, kind, time)) return false;
        hp.minerals -= c.minerals;
        hp.gas -= c.gas;
        return true;
    }
    return world_.relocate_for_addon(host, kind, time, c.minerals, c.gas, sim::Fixed::from_double(ls->lock),
                                     sim::Fixed::from_double(ls->rise_delay), sim::Fixed::from_double(ls->rise), x, y);
}

bool MeleeGame::human_research(const std::string& abil_id, const std::string& index,
                               std::uint32_t producer) {
    const PlayerView view(ctx_, cfg_.human_player);
    if (!cat_ || !ctx_.research || cfg_.human_player < 0) return false;
    if (producer == sim::kNoTarget || producer >= world_.units().size()) return false;
    if (route_action()) {
        ClientAction a;
        a.kind = ActionKind::Research;
        a.units = {producer};
        a.abil = abil_id;
        a.arg = index;
        a.target = producer;
        return act(a);
    }
    if (world_.research_disabled(world_.unit(producer))) return false;
    if (research_unpowered(producer, abil_id)) return false;
    if (!action_check_old()) {
        const sim::Unit& pu = world_.unit(producer);
        if (!pu.alive || pu.player != cfg_.human_player) return false;
        const std::vector<std::string> abils = cat_->array_links("CUnit", pu.catalog_id, "AbilArray");
        if (std::find(abils.begin(), abils.end(), abil_id) == abils.end()) return false;
    }
    const std::string upgrade = cat_->research_slot_upgrade(abil_id, index);
    if (upgrade.empty()) return false;
    if (!card_unit_allowed(upgrade)) return false;
    if (ctx_.research->has(cfg_.human_player, upgrade) || ctx_.research->pending(cfg_.human_player, upgrade))
        return false;
    const std::string req = cat_->button_requirement(abil_id, index);
    if (!req.empty() &&
        !data::eval_requirement(*cat_, req, "Use", human_tech_state(producer)))
        return false;
    const data::Catalog::ResearchInfo info = cat_->research_slot_info(abil_id, index);
    sim::Player& hp = world_.player(cfg_.human_player);
    if (!info.found || info.time <= 0 || hp.minerals < info.minerals || hp.gas < info.gas) return false;
    hp.minerals -= info.minerals;
    hp.gas -= info.gas;
    begin_research(cfg_.human_player, upgrade, sim::Fixed::from_double(info.time),
                   std::getenv("OMC_RESEARCH_PANE_OLD") ? sim::kNoTarget : producer, info.minerals, info.gas);
    return true;
}

bool MeleeGame::human_load_all(const std::string& abil_id) {
    static const bool kOld = std::getenv("OMC_LOADALL_OLD") != nullptr;
    if (kOld || !cat_ || cfg_.human_player < 0) return false;
    if (card_route_old() && route_action()) return act(ClientAction{ActionKind::LoadAll, selection_, abil_id});
    const data::Catalog::Entry* ce = cat_->find("CAbil", abil_id);
    if (!ce || ce->tag != "CAbilTransport") return false;
    const double radius = std::atof(cat_->scalar("CAbil", abil_id, "SearchRadius").value_or("0").c_str());
    if (radius <= 0.0) return false;
    if (route_action()) return act(ClientAction{ActionKind::LoadAll, selection_, abil_id});
    for (std::uint32_t tid : selection_) load_all_into(tid, radius, cfg_.human_player);
    return true;
}

void MeleeGame::step_root_walks() {
    RootWalk walk;
    for (std::uint32_t id = 0; order_rules_.next_ready_walk(ctx_, id, walk); ++id) {
        const int was = cfg_.human_player;
        if (!Match::action_bus_old()) cfg_.human_player = world_.unit(id).player;
        sim::Fixed sx = walk.x, sy = walk.y;
        if (root_site(walk.abil, id, sx, sy)) {
            std::vector<sim::Order> parked;
            parked.swap(world_.unit(id).after_build);
            world_.stop(id);
            world_.teleport_unit(id, sx, sy);
            human_morph(id, walk.abil);
            parked.swap(world_.unit(id).after_build);
        }
        cfg_.human_player = was;
        order_rules_.kept.root_walks.erase(id);
    }
}

}
