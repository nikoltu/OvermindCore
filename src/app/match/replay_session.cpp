#include "match_internal.hpp"
#include "omc/render/actor_support.hpp"

namespace omc::app {

void ReplaySession::start_log(const MatchContext& ctx) {
    log = OrderLog{};
    log.sim_revision = ctx.cfg.sim_revision;
    log.seed = ctx.world.seed();
    log.initial_units.assign(ctx.world.units().begin(), ctx.world.units().end());
    log.exact_from = 0;
    log.has_difficulty = true;
    log.ai_difficulty = ctx.cfg.ai_difficulty;
    log.slot_difficulty.assign(ctx.cfg.slot_difficulty.begin(), ctx.cfg.slot_difficulty.end());
    recorder = std::make_unique<LogRecorder>(log);
}

void ReplaySession::begin(const OrderLog& played) {
    source = played;
    cursor = 0;
    speeds = 0;
    finished = false;
    diverged = false;
    total = played.total_ticks;
}

const SpeedChange* ReplaySession::next_speed(int tick) {
    if (speeds >= source.speeds.size() || source.speeds[speeds].tick > tick) return nullptr;
    return &source.speeds[speeds++];
}

const TimedOrder* ReplaySession::next_order(int tick, ReplayPhase phase) {
    if (cursor >= source.orders.size()) return nullptr;
    const TimedOrder& t = source.orders[cursor];
    if (t.tick > tick || (t.tick == tick && t.phase > phase)) return nullptr;
    ++cursor;
    return &t;
}

void ReplaySession::continue_from_source(int tick) {
    states.clear();
    seek_target = -1;
    exact_now = false;
    log.orders.assign(source.orders.begin(), source.orders.begin() + std::ptrdiff_t(cursor));
    log.speeds.assign(source.speeds.begin(), source.speeds.begin() + std::ptrdiff_t(speeds));
    log.exact_from = source.exact_from >= 0 ? source.exact_from : tick;
    if (log.map_id.empty()) log.map_id = source.map_id;
    if (log.player_races.empty()) log.player_races = source.player_races;
}

void ReplaySession::apply_plain(const MatchContext& ctx, const OrderRules::HumanBuildConfig& build,
                                const TimedOrder& t) const {
    if (!t.is_command && !t.is_stop && t.order.type == sim::OrderType::Cast && !t.cast_abil.empty()) {
        TimedOrder named = t;
        name_cast(ctx, named);
        apply_timed_order(ctx.world, named);
    } else if (t.is_command && !t.command.proto.catalog_id.empty() && exact_at(t.tick)) {
        TimedOrder whole = t;
        rebuild_proto(ctx, build,
                      t.unit_id < ctx.world.units().size() ? ctx.world.units()[t.unit_id].player : -1,
                      whole.command.proto);
        apply_timed_order(ctx.world, whole);
    } else {
        apply_timed_order(ctx.world, t);
    }
}

bool ReplaySession::proto_at_level(const MatchContext& ctx, sim::Unit& proto) {
    const data::UpgradeCatalog* up = ctx.research ? ctx.research->upgrades() : nullptr;
    const std::vector<std::string>& done = ctx.world.researched(proto.player);
    const std::size_t level = proto.upgrades_folded;
    if (!ctx.cat || !up || level > done.size()) return false;
    proto = make_unit_upgraded(*ctx.cat, *up, proto.catalog_id, proto.player,
                               std::vector<std::string>(done.begin(), done.begin() + std::ptrdiff_t(level)));
    proto.upgrades_folded = std::uint32_t(level);
    return true;
}

void ReplaySession::rebuild_proto(const MatchContext& ctx, const OrderRules::HumanBuildConfig& build,
                                   std::int32_t player, sim::Unit& proto) {
    const sim::Unit recorded = proto;
    auto dressed = [&](sim::Unit base) {
        base.id = recorded.id;
        base.player = recorded.player;
        base.x = recorded.x;
        base.y = recorded.y;
        base.gather_target = recorded.gather_target;
        base.home_depot = recorded.home_depot;
        base.gathers_gas = recorded.gathers_gas;
        base.is_gas = recorded.is_gas;
        base.resource_left = recorded.resource_left;
        return base;
    };
    bool found = false;
    sim::Unit first;
    auto matches = [&](const sim::Unit& candidate) {
        if (candidate.catalog_id != recorded.catalog_id || candidate.upgrades_folded != recorded.upgrades_folded)
            return false;
        sim::Unit whole = dressed(candidate);
        const bool same = recorded_unit_equal(whole, recorded);
        if (same || !found) first = std::move(whole);
        found = true;
        return same;
    };
    auto from_catalog = [&] {
        if (!ctx.cat || !ctx.cat->find("CUnit", recorded.catalog_id)) return false;
        const data::UpgradeCatalog* up = ctx.research ? ctx.research->upgrades() : nullptr;
        if (!up || recorded.upgrades_folded == 0)
            return matches(make_unit(*ctx.cat, recorded.catalog_id, recorded.player));
        const std::vector<std::string>& done = ctx.world.researched(player);
        const std::size_t n = std::min(done.size(), std::size_t(recorded.upgrades_folded));
        sim::Unit u = make_unit_upgraded(*ctx.cat, *up, recorded.catalog_id, recorded.player,
                                         std::vector<std::string>(done.begin(), done.begin() + std::ptrdiff_t(n)));
        u.upgrades_folded = recorded.upgrades_folded;
        return matches(u);
    };
    auto from_config = [&] {
        if (player < 0 || std::size_t(player) >= ctx.match.ais().size()) return false;
        const ai::MeleeConfig& c = ctx.match.ais()[std::size_t(player)]->config();
        for (const ai::BuildItem* item : {&c.worker_unit, &c.army_unit, &c.army_unit2, &c.supply_unit, &c.producer_unit,
                                          &c.expansion_unit})
            if (matches(item->proto)) return true;
        for (const std::vector<ai::BuildItem>* list : {&c.build_order, &c.tech_chain})
            for (const ai::BuildItem& item : *list)
                if (matches(item.proto)) return true;
        for (const std::vector<ai::StockStep>* list : {&c.stock, &c.hd_stock})
            for (const ai::StockStep& step : *list)
                if (matches(step.item.proto)) return true;
        return false;
    };
    auto from_human = [&] {
        return matches(build.worker_proto) || matches(build.supply_proto) ||
               matches(build.producer_proto);
    };
    const bool human = ctx.match.is_human(player);
    const bool same = human ? from_catalog() || from_human() || from_config()
                            : from_config() || from_catalog() || from_human();
    if (!found) return;
    if (!same) overlay_recorded_unit(recorded, first);
    proto = std::move(first);
}

void ReplaySession::name_cast(const MatchContext& ctx, TimedOrder& t) {
    if (!ctx.casts || t.unit_id >= ctx.world.units().size()) return;
    if (ctx.casts->abil_of_effect(std::int32_t(t.order.ability)) == t.cast_abil) return;
    const std::string unit_type = ctx.world.units()[t.unit_id].catalog_id;
    std::int32_t effect = ctx.casts->effect_of(unit_type, t.cast_abil);
    if (effect < 0 && ctx.casts->book(ctx.world, unit_type, t.cast_abil))
        effect = ctx.casts->effect_of(unit_type, t.cast_abil);
    if (effect >= 0) t.order.ability = std::uint32_t(effect);
}

void ReplaySession::tier_morph(const MatchContext& ctx, std::uint32_t id, const std::string& unit_type) {
    const std::int32_t player = ctx.world.units()[id].player;
    if (player < 0 || std::size_t(player) >= ctx.match.ais().size()) return;
    for (const ai::BuildItem& item : ctx.match.ais()[std::size_t(player)]->config().tech_chain) {
        if (!item.morph_self || item.proto.catalog_id != unit_type) continue;
        const std::int32_t whole = ctx.world.add_spawn_proto(item.proto);
        std::vector<std::int32_t> bodies;
        for (const sim::Unit& b : item.morph_bodies) bodies.push_back(ctx.world.add_spawn_proto(b));
        std::vector<sim::MorphStep> steps;
        for (sim::MorphStep s : item.morph_steps) {
            if (s.proto >= std::int32_t(bodies.size())) continue;
            s.proto = s.proto < 0 ? whole : bodies[std::size_t(s.proto)];
            steps.push_back(s);
        }
        ctx.world.begin_morph(id, whole, item.build_time, item.morph_finish_beh, std::move(steps), item.morph_extras);
        return;
    }
}

bool ReplaySession::apply_note(const MatchContext& ctx, const OrderRules::HumanBuildConfig& build,
                               const TimedOrder& t) {
    const ReplayNote& n = t.note;
    const bool unit_ok = n.unit < ctx.world.units().size();
    switch (n.kind) {
        case NoteKind::None: return true;
        case NoteKind::Bank:
            if (t.player < 0) return true;
            ctx.world.player(t.player).minerals = n.minerals;
            ctx.world.player(t.player).gas = n.vespene;
            return true;
        case NoteKind::GatherLink: {
            if (!unit_ok) return true;
            sim::Unit& u = ctx.world.unit(n.unit);
            u.gather_target = n.target;
            u.home_depot = n.depot;
            u.gathers_gas = n.gas;
            u.resource_left = n.minerals;
            return true;
        }
        case NoteKind::CastNow:
            if (unit_ok && ctx.casts) ctx.casts->cast_now(ctx.world, n.unit, n.abil, n.target);
            return true;
        case NoteKind::TierMorph:
            if (unit_ok) tier_morph(ctx, n.unit, n.unit_type);
            return true;
        case NoteKind::ChargedBuild: {
            if (!unit_ok || t.player < 0) return true;
            sim::Command c = t.command;
            if (!c.proto.catalog_id.empty()) rebuild_proto(ctx, build, t.player, c.proto);
            if (ctx.world.found_charged_build(n.unit, c.proto, c.x, c.y, c.build_time) == sim::kNoTarget) return true;
            if (ctx.cat) run_build_removals(*ctx.cat, ctx.world, n.unit, c.proto.catalog_id);
            ctx.world.player(t.player).minerals -= c.mineral_cost;
            ctx.world.player(t.player).gas -= c.gas_cost;
            return true;
        }
        case NoteKind::NovaLaunch:
            ctx.world.launch_nova(n.unit, n.x, n.y);
            return true;
        case NoteKind::Book:
            if (ctx.casts) ctx.casts->book(ctx.world, n.unit_type, n.abil);
            return true;
        case NoteKind::BookAutocast:
            if (ctx.casts) ctx.casts->book_autocast(ctx.world, n.unit_type);
            return true;
        case NoteKind::MissionInput: return false;
    }
    return true;
}

std::string MeleeGame::ability_name(std::uint32_t effect) const {
    return cast_policy_ ? cast_policy_->abil_of_effect(std::int32_t(effect)) : std::string();
}

void MeleeGame::begin_replay(const OrderLog& log) {
    if (log.seed != world_.seed()) return;
    replay_.begin(log);
    replay_drive_ = true;
    render::actor_during_replay() = true;
    world_.set_order_sink(nullptr);
    start_replay_control();
}

void MeleeGame::feed_replay(ReplayPhase phase) {
    const int tick = world_.tick();
    if (phase == ReplayPhase::BeforeRules) replay_.exact_now = replay_.exact_at(tick);
    if (phase == ReplayPhase::Input)
        while (const SpeedChange* s = replay_.next_speed(tick)) take_speed(s->speed);
    while (const TimedOrder* t = replay_.next_order(tick, phase)) apply_replay_order(*t);
}

void MeleeGame::apply_replay_order(const TimedOrder& t) {
    if (t.scripted && mission_view_.tick_hook) return;
    if (t.is_note()) {
        const ReplayNote& n = t.note;
        if (!ReplaySession::apply_note(ctx_, order_rules_.build, t))
            run_mission_input({MissionInputKind(n.minerals), n.target, n.vespene, n.abil});
    } else if (t.is_action) {
        ctx_.match.execute(t.player, t);
    } else {
        replay_.apply_plain(ctx_, order_rules_.build, t);
    }
}

bool MeleeGame::launch_nova(std::uint32_t caster, sim::Fixed x, sim::Fixed y) {
    if (net_ && !ctx_.match.executing()) return net_send_nova(caster, x, y);
    if (!world_.launch_nova(caster, x, y)) return false;
    if (LogRecorder* rec = ctx_.match.recorder()) {
        ReplayNote n;
        n.kind = NoteKind::NovaLaunch;
        n.unit = caster;
        n.x = x;
        n.y = y;
        rec->add_note(world_.tick(), cfg_.human_player, std::move(n));
    }
    return true;
}

void MeleeGame::finish_replay() {
    if (replay_.finished) return;
    replay_.finished = true;
    feed_replay(ReplayPhase::Input);
    replay_.diverged = replay_.source.has_state_hash && !ctx_.match.state_matches(replay_.source.state_hash);
    if (replay_.diverged)
        std::fprintf(stderr, "replay: the state at tick %d differs from the recorded match\n", world_.tick());
}

struct ReplaySession::FastReplay {
    std::unique_ptr<MeleeAudio> speaker;
    MessageLog shown;
    std::string alert_sound, error_sound;
};

bool MeleeGame::begin_fast_replay() {
    if (!replay_drive_ || replay_.fast) return false;
    replay_.fast = std::make_shared<ReplaySession::FastReplay>(ReplaySession::FastReplay{std::move(sound_.speaker),
        messages_, sound_.last_alert, sound_.last_error});
    return true;
}

bool MeleeGame::fast_replay(int max_ticks, ReplayTrace* trace) {
    for (; max_ticks > 0 && world_.tick() < replay_.total; --max_ticks) {
        replay_tick();
        if (trace) trace->hashes.push_back(ctx_.match.state_hash());
        message_log_forward();
    }
    order_rules_.train_events.clear();
    world_.take_hit_events();
    world_.take_launch_events();
    world_.take_resource_empty_events();
    return world_.tick() >= replay_.total;
}

void MeleeGame::end_fast_replay() {
    if (!replay_.fast) return;
    finish_replay();
    fast_replay(0);
    world_.clear_last_error();
    MessageLog unheard;
    sound_.alerts.observe(world_, unheard, 0.0f);
    scene_.prev_pos = scene_.curr_pos;
    messages_ = std::move(replay_.fast->shown);
    sound_.last_alert = std::move(replay_.fast->alert_sound);
    sound_.last_error = std::move(replay_.fast->error_sound);
    sound_.speaker = std::move(replay_.fast->speaker);
    replay_.fast.reset();
}

ReplayTrace MeleeGame::run_replay_to_end() {
    ReplayTrace trace;
    if (!begin_fast_replay()) return trace;
    trace.hashes.reserve(std::size_t(std::clamp(replay_.total, 0, 1 << 21)));
    fast_replay(replay_.total, &trace);
    end_fast_replay();
    return trace;
}

}
