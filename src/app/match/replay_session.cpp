#include "match_internal.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>
#include "omc/app/view_note.hpp"
#include "omc/campaign/mission_natives_state.hpp"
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
    if (!ctx.cat || !up || level > sim::RuleAccess::upgrade_level(ctx.world, proto.player)) return false;
    proto = make_unit_upgraded(*ctx.cat, *up, proto.catalog_id, proto.player,
                               std::vector<std::string>(done.begin(), done.begin() + std::ptrdiff_t(sim::RuleAccess::upgrades_below(ctx.world, proto.player, std::uint32_t(level)))));
    proto.upgrades_folded = std::uint32_t(level);
    return true;
}

void ReplaySession::rebuild_proto(const MatchContext& ctx, const OrderRules::HumanBuildConfig& build,
                                   std::int32_t player, sim::Unit& proto) {
    const sim::Unit recorded = proto;
    const PlayerView view(ctx, player);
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
        const std::size_t n = sim::RuleAccess::upgrades_below(ctx.world, player, recorded.upgrades_folded);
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
        case NoteKind::View: return true;
        case NoteKind::MissionInput: return false;
    }
    return true;
}

std::string MeleeGame::ability_name(std::uint32_t effect) const {
    return cast_policy_ ? cast_policy_->abil_of_effect(std::int32_t(effect)) : std::string();
}

void MeleeGame::resume_live() {
    if (!replay_drive_) return;
    restore_view(replay_.source);
    for (auto t = replay_.source.orders.rbegin(); t != replay_.source.orders.rend() && t->tick >= world_.tick(); ++t)
        if (t->note.minerals == std::int32_t(MissionInputKind::HandOrder) && t->note.abil.rfind("!hand ", 0) == 0) mission_view_.hooks.hand_kept = t->note.abil;
    if (const int p = cfg_.human_player; !OMC_ENV_ONCE("OMC_SAVE_VIEW_OLD") && p >= 0 && std::size_t(p) < replay_.seen.size()) {
        replay_look_at(p);
        fog_view_.vision = replay_.seen[std::size_t(p)];
        show_replay_fog(p);
    }
    replay_.continue_from_source(world_.tick());
    replay_drive_ = false;
    world_.set_order_sink(replay_.recorder.get());
    finish_mission_feed();
}

std::string ViewNote::text() const {
    std::ostringstream out;
    out << x << ' ' << y;
    const auto put = [&out](const std::vector<std::uint32_t>& ids) {
        out << ' ' << ids.size();
        for (const std::uint32_t id : ids) out << ' ' << id;
    };
    put(selection);
    for (const std::vector<std::uint32_t>& g : groups) put(g);
    if (distance > 0.0f) out << ' ' << distance;
    if (distance > 0.0f && !camera.empty()) out << " camera " << camera;
    if (!armed.empty()) out << "\narmed " << armed;
    return out.str();
}

bool ViewNote::read(const std::string& from, std::size_t units) {
    *this = ViewNote{};
    std::istringstream in(from);
    if (!(in >> x >> y)) return false;
    const auto take = [&](std::vector<std::uint32_t>& ids) {
        std::size_t n = 0;
        if (!(in >> n) || n > units) return false;
        for (std::uint32_t id = 0; n > 0 && in >> id; --n)
            if (id < units) ids.push_back(id);
        return bool(in);
    };
    selection_read = take(selection);
    while (selection_read && groups_read < ControlGroups::kSlotCount && take(groups[std::size_t(groups_read)])) ++groups_read;
    if (groups_read < ControlGroups::kSlotCount) return true;
    if (float d = 0.0f; in >> d && std::isfinite(d) && d > 0.0f) distance = d;
    std::string word;
    if (distance > 0.0f && in >> word && word == "camera") {
        std::getline(in, camera);
        word.clear();
        in >> word;
    }
    if (word == "armed") std::getline(in >> std::ws, armed);
    return true;
}

OrderLog MeleeGame::current_replay_log() const {
    OrderLog snap = replay_.log;
    snap.total_ticks = world_.tick();
    note_speed(snap);
    if (replay_drive_) return snap;
    snap.has_state_hash = true;
    snap.state_hash = ctx_.match.state_hash();
    if (!mission_view_.hooks.hand_state) return snap;
    TimedOrder t;
    t.tick = snap.total_ticks;
    t.player = cfg_.human_player;
    t.note.kind = NoteKind::MissionInput;
    t.note.minerals = std::int32_t(MissionInputKind::HandOrder);
    t.note.abil = mission_view_.hooks.hand_state();
    if (!t.note.abil.empty()) snap.orders.push_back(std::move(t));
    return snap;
}

OrderLog MeleeGame::replay_log_head(const std::vector<TimedOrder>*& live) {
    std::vector<TimedOrder> held = std::exchange(replay_.log.orders, {});
    OrderLog head = current_replay_log();
    replay_.log.orders = std::move(held);
    live = &replay_.log.orders;
    return head;
}

static std::string armed_text(const ArmedCommand& a) {
    std::ostringstream out;
    const bool places = !campaign::native_switch("OMC_SAVE_PLACE_OLD");
    if (places && a.card_page > 0) out << "page " << a.card_page << ' ';
    if (a.attack) out << "attack";
    else if (a.move) out << "move";
    else if (a.patrol) out << "patrol";
    else if (a.casting()) out << "cast " << int(a.cast_mode) << ' ' << a.cast_abil << ' ' << a.cast_cmd;
    else if (!places) return {};
    else if (a.build || a.refinery) out << (a.build ? "build " : "gas ") << a.build_caster << ' ' << a.build_transfers_selection << ' ' << a.cost << ' ' << a.gas_cost << ' ' << a.time.raw() << ' ' << a.proto.catalog_id;
    else if (a.warp) out << "warp " << a.warp_gate << ' ' << a.warp_unit;
    else if (a.land) out << "land " << a.land_unit << ' ' << a.land_addon;
    else if (a.root) out << "root " << a.root_abil;
    else if (a.unload) out << "unload " << a.unload_unit;
    else if (a.defender) out << "defender " << a.liberator;
    return out.str();
}

static void arm_place(const std::string& kind, std::istream& in, const MatchContext& ctx, ArmedCommand& a) {
    if (kind == "root") {
        a.root = bool(in >> a.root_abil);
        return;
    }
    std::uint32_t who = sim::kNoTarget;
    std::string what;
    const std::vector<sim::Unit>& units = ctx.world.units();
    const auto own = [&] { return who < units.size() && units[who].alive && units[who].player == ctx.cfg.human_player; };
    if (!(in >> who)) return;
    if (kind == "build" || kind == "gas") {
        std::int32_t time = 0;
        bool transfers = false;
        int cost = 0, gas = 0;
        if (!(in >> transfers >> cost >> gas >> time >> what) || !ctx.cat || (who != sim::kNoTarget && !own())) return;
        a.build = kind == "build";
        a.refinery = !a.build;
        a.build_caster = who;
        a.build_transfers_selection = transfers;
        a.cost = cost;
        a.gas_cost = gas;
        a.time = sim::Fixed::from_raw(time);
        a.proto = make_unit(*ctx.cat, what, ctx.cfg.human_player);
        a.proto.speed = sim::Fixed();
        return;
    }
    if (!own()) return;
    in >> what;
    if (kind == "warp" && !what.empty()) {
        a.warp = true;
        a.warp_gate = who;
        a.warp_unit = what;
    } else if (kind == "land") {
        a.land = true;
        a.land_unit = who;
        a.land_addon = what;
    } else if (kind == "unload") {
        a.unload = true;
        a.unload_unit = who;
    } else if (kind == "defender") {
        a.defender = true;
        a.liberator = who;
    }
}

static void arm_again(const std::string& from, const MatchContext& ctx, ArmedCommand& a) {
    std::istringstream in(from);
    std::string kind, abil, cmd;
    int mode = 0, page = 0;
    in >> kind;
    if (kind == "page" && in >> page) {
        a.card_page = std::max(0, page);
        kind.clear();
        in >> kind;
    }
    a.attack = kind == "attack";
    a.move = kind == "move";
    a.patrol = kind == "patrol";
    if (kind != "cast") return arm_place(kind, in, ctx, a);
    if (!(in >> mode >> abil) || mode < 0 || mode > int(AbilTargetMode::UnitOrPoint)) return;
    in >> cmd;
    a.cast_mode = AbilTargetMode(mode);
    a.cast_abil = abil;
    a.cast_cmd = cmd;
}

void MeleeGame::note_view(OrderLog& log) const {
    if (OMC_ENV_ONCE("OMC_SAVE_VIEW_OLD")) return;
    ViewNote note;
    note.x = camera_.control.focus.x;
    note.y = camera_.control.focus.y;
    if (!OMC_ENV_ONCE("OMC_SAVE_DISTANCE_OLD")) note.distance = camera_.control.distance;
    if (cfg_.mission && !story_view() && !campaign::native_switch("OMC_SAVE_CAMERA_OLD")) note.camera = mission_view_.script_camera.text(camera_.control);
    note.selection = selection_;
    if (!campaign::native_switch("OMC_SAVE_ARMED_OLD")) note.armed = armed_text(armed_);
    for (int slot = 0; slot < ControlGroups::kSlotCount; ++slot) note.groups[std::size_t(slot)] = groups_.recall(slot);
    TimedOrder t;
    t.tick = log.total_ticks;
    t.player = cfg_.human_player;
    t.note.kind = NoteKind::View;
    t.note.abil = note.text();
    log.orders.push_back(std::move(t));
}

void MeleeGame::restore_view(const OrderLog& log) {
    if (log.orders.empty() || log.orders.back().note.kind != NoteKind::View || log.orders.back().tick != world_.tick()) return;
    ViewNote note;
    if (!note.read(log.orders.back().note.abil, world_.units().size()) || !note.selection_read) return;
    const auto living = [&](std::vector<std::uint32_t> ids) {
        ids.erase(std::remove_if(ids.begin(), ids.end(), [&](std::uint32_t id) { return !world_.units()[id].alive; }), ids.end());
        return ids;
    };
    set_selection(living(note.selection));
    if (!note.armed.empty() && !selection_.empty() && !campaign::native_switch("OMC_SAVE_ARMED_OLD")) arm_again(note.armed, ctx_, armed_);
    for (int slot = 0; slot < note.groups_read; ++slot) groups_.set(slot, living(note.groups[std::size_t(slot)]));
    if (note.groups_read < ControlGroups::kSlotCount || story_view()) return;
    camera_.control.focus = {note.x, note.y, ground_z_at(note.x, note.y)};
    if (note.distance > 0.0f && !OMC_ENV_ONCE("OMC_SAVE_DISTANCE_OLD"))
        camera_.control.distance = std::clamp(note.distance, camera_.control.min_distance, camera_.control.max_distance);
    if (cfg_.mission && !note.camera.empty() && !campaign::native_switch("OMC_SAVE_CAMERA_OLD")) mission_view_.script_camera.restore(note.camera, camera_.control);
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
        if (!OMC_ENV_ONCE("OMC_SAVE_VIEW_OLD") && world_.tick() % sim::World::kTicksPerSecond == 0) replay_look_at(cfg_.human_player);
        if (trace) trace->hashes.push_back(ctx_.match.state_hash());
        message_log_forward();
        if (score_by_frame() && !OMC_ENV_ONCE("OMC_LOAD_SCORE_OLD")) observe_score();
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
