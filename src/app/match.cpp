#include "omc/app/match.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <utility>

#include "omc/ai/difficulty.hpp"
#include "omc/app/auto_rally.hpp"
#include "omc/app/match_result.hpp"
#include "omc/app/melee_commands.hpp"
#include "omc/core/env_once.hpp"
#include "omc/data/catalog.hpp"
#include "omc/core/frame_prof.hpp"

namespace omc::app {

void Match::create_ais(const MeleeLayout& layout, float map_w, float map_h, int ai_difficulty,
                       const std::vector<int>& slot_difficulty) {
    ais_.clear();
    ai_own_period_.clear();
    ai_own_counter_.clear();
    players_ = layout.players.size();
    for (size_t p = 0; p < layout.players.size(); ++p) {
        ai::MeleeConfig cfg = layout.players[p].config;
        if (!is_human(int(p))) {
            cfg.smart_combat = true;
            cfg.num_scouts = 1;
            const int rung = p < slot_difficulty.size() && slot_difficulty[p] > 0 ? slot_difficulty[p] : ai_difficulty;
            if (rung > 0 && rung != ai_difficulty) {
                int own = cfg_.ai_period_ticks;
                ai::apply_difficulty(cfg, ai::Difficulty(rung), own);
                if (ai_own_period_.size() <= p) ai_own_period_.resize(p + 1, 0);
                ai_own_period_[p] = own > 0 ? own : 1;
            } else if (rung > 0) {
                ai::apply_difficulty(cfg, ai::Difficulty(rung), cfg_.ai_period_ticks);
            }
        }
        auto ai = std::make_unique<ai::MeleeAI>(int(p), cfg);
        ai->set_base(layout.players[p].base);
        if (map_w > 0.0f && map_h > 0.0f)
            ai->set_map_bounds(sim::Bounds{sim::Fixed(), sim::Fixed(), sim::Fixed::from_double(map_w),
                                           sim::Fixed::from_double(map_h)});
        ais_.push_back(std::move(ai));
    }
}

void Match::feed(ReplayPhase phase) {
    if (recorder_) recorder_->set_phase(phase);
    if (replay_drive_ && feed_) feed_(phase);
}

void Match::record_ai_writes(int player, const std::function<void()>& body) {
    LogRecorder* rec = recorder();
    if (!rec || rec->muted()) {
        body();
        return;
    }
    struct Link {
        std::uint32_t target, depot;
        std::int32_t left;
        bool gas;
    };
    auto link_of = [](const sim::Unit& u) { return Link{u.gather_target, u.home_depot, u.resource_left, u.gathers_gas}; };
    std::vector<Link> before;
    before.reserve(world_.units().size());
    for (const sim::Unit& u : world_.units()) before.push_back(link_of(u));
    const std::int32_t minerals = world_.player(player).minerals, gas = world_.player(player).gas;
    body();
    for (std::uint32_t id = 0; id < before.size(); ++id) {
        const Link was = before[id], now = link_of(world_.units()[id]);
        if (was.target == now.target && was.depot == now.depot && was.left == now.left && was.gas == now.gas) continue;
        ReplayNote n;
        n.kind = NoteKind::GatherLink;
        n.unit = id;
        n.target = now.target;
        n.depot = now.depot;
        n.gas = now.gas;
        n.minerals = now.left;
        rec->add_note(world_.tick(), player, std::move(n));
    }
    const sim::Player& bank = world_.player(player);
    if (bank.minerals != minerals || bank.gas != gas) {
        ReplayNote n;
        n.kind = NoteKind::Bank;
        n.minerals = bank.minerals;
        n.vespene = bank.gas;
        rec->add_note(world_.tick(), player, std::move(n));
    }
}

void Match::tick(MatchRules& rules) {
    OMC_PROF_SCOPE_LIVE("st.tick", Sim);
    struct Depth {
        int& d;
        explicit Depth(int& v) : d(v) { ++d; }
        ~Depth() { --d; }
    } depth(nested_);
    if (!start_grants_done_) {
        start_grants_done_ = true;
        apply_start_grants();
        LogRecorder::Mute mute(recorder());
        rules.on_start_grants();
    }
    feed(ReplayPhase::BeforeRules);
    if (replay_drive_) {
        start_rally_done_ = true;
        const bool rally_new = !OMC_ENV_ONCE("OMC_AUTO_RALLY_NEW_OLD");
        if (rally_new && !OMC_ENV_ONCE("OMC_RALLY_AT_CREATE_OLD")) {
            world_.set_track_creations(true);
            world_.take_created();
        }
        if (rally_new && !OMC_ENV_ONCE("OMC_LAND_RALLY_OLD")) {
            world_.set_track_landings(true);
            world_.take_landed();
        }
    }
    if (!replay_drive_ && !start_rally_done_) {
        start_rally_done_ = true;
        apply_start_rally();
    } else if (!replay_drive_ && start_rally_done_ && world_.tick() % 16 == 0 && !OMC_ENV_ONCE("OMC_AUTO_RALLY_NEW_OLD")) {
        apply_start_rally();
    }
    if (!replay_drive_ && start_rally_done_ && !OMC_ENV_ONCE("OMC_RALLY_AT_CREATE_OLD") && !OMC_ENV_ONCE("OMC_AUTO_RALLY_NEW_OLD")) {
        world_.set_track_creations(true);
        for (const std::uint32_t made : world_.take_created()) auto_rally_hall(made, false);
    }
    if (!replay_drive_ && !OMC_ENV_ONCE("OMC_LAND_RALLY_OLD") && !OMC_ENV_ONCE("OMC_AUTO_RALLY_NEW_OLD")) {
        world_.set_track_landings(true);
        for (const std::uint32_t landed : world_.take_landed()) auto_rally_hall(landed, true);
    }
    {
        LogRecorder::Mute mute(recorder());
        rules.before_world();
    }
    feed(ReplayPhase::BeforeStep);
    static const bool kAutocastFirstOld = std::getenv("OMC_AUTOCAST_FIRST_OLD") != nullptr;
    if (!kAutocastFirstOld && !replay_drive_ && cast_policy_) {
        if (cfg_.human_slots.empty()) {
            if (cfg_.human_player >= 0) cast_policy_->prime_autocast(world_, cfg_.human_player, autocast_primed_);
        } else {
            if (slot_primed_.size() < cfg_.human_slots.size()) slot_primed_.resize(cfg_.human_slots.size(), 0);
            if (autocast_primed_ == 0) std::fill(slot_primed_.begin(), slot_primed_.end(), std::size_t(0));
            for (std::size_t i = 0; i < cfg_.human_slots.size(); ++i)
                cast_policy_->prime_autocast(world_, cfg_.human_slots[i], slot_primed_[i]);
            autocast_primed_ = slot_primed_.empty() ? 0 : slot_primed_[0];
        }
        if (cfg_.mission) {
            if (autocast_primed_ == 0 || others_primed_.size() != players_) others_primed_.assign(players_, 0);
            for (int p = 0; p < int(players_); ++p)
                if (!is_human(p) && autocasts(p)) cast_policy_->prime_autocast(world_, p, others_primed_[std::size_t(p)]);
        }
    }
    {
        OMC_PROF_SCOPE("st.world");
        world_.step();
    }
    {
        LogRecorder::Mute mute(recorder());
        for (const auto& [did, dcmd] : world_.take_deferred()) rules.deferred(did, dcmd);
        rules.after_world();
        if (research_) research_->apply_completed(upgrade_fold_new_);
        rules.after_research();
    }
    feed(ReplayPhase::AfterStep);
    auto drive_ai = [&](size_t p) {
        if (ai_paused_ || cfg_.mission || world_.player(int32_t(p)).defeated) return;
        OMC_PROF_SCOPE("st.ai");
        record_ai_writes(int(p), [&] {
            ais_[p]->update(world_);
            maybe_ai_research(int(p));
            if (ai_inject_) run_ai_inject(int(p));
            if (cast_policy_) cast_policy_->run(world_, int(p));
        });
    };
    auto own_period = [&](size_t p) { return p < ai_own_period_.size() ? ai_own_period_[p] : 0; };
    if (!ai_own_period_.empty()) {
        if (ai_own_counter_.size() < ai_own_period_.size()) ai_own_counter_.resize(ai_own_period_.size(), 0);
        for (size_t p = 0; p < ais_.size(); ++p)
            if (own_period(p) > 0 && !is_human(int(p)) &&
                ++ai_own_counter_[p] >= own_period(p)) {
                ai_own_counter_[p] = 0;
                if (!replay_drive_) drive_ai(p);
            }
    }
    const bool ai_due = ++tick_counter_ >= cfg_.ai_period_ticks;
    if (ai_due) tick_counter_ = 0;
    if (!replay_drive_ && ai_due) {
        for (size_t p = 0; p < ais_.size(); ++p)
            if (!is_human(int(p)) && own_period(p) == 0) drive_ai(p);
        static const bool kScanOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
        if (kScanOld && cast_policy_)
            for (const int h : humans()) cast_policy_->run_autocast(world_, h);
    }
    static const bool kScanFastOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
    if (!kScanFastOld && !replay_drive_ && cast_policy_) {
        for (const int h : humans()) {
            if (world_.scan_phase())
                cast_policy_->run_autocast(world_, h, true);
            else if (world_.tick() % 4 == 0)
                cast_policy_->run_autocast(world_, h);
        }
        for (int p = 0; cfg_.mission && p < int(players_); ++p) {
            if (is_human(p) || !autocasts(p) || (!world_.scan_phase() && world_.tick() % 4 != 0)) continue;
            record_ai_writes(p, [&] { cast_policy_->run_autocast(world_, p, world_.scan_phase()); });
        }
    }
    {
        LogRecorder::Mute mute(recorder());
        rules.end_of_tick();
    }
    if (players_ > 2 && !defeat_per_frame_old() && !MatchResult::sole_player_rule()) world_.refresh_defeats();
    if (watcher_) watcher_();
    if (recorder_) recorder_->set_phase(ReplayPhase::Input);
}

bool Match::defeat_per_frame_old() {
    static const bool kOld = std::getenv("OMC_DEFEAT_PER_FRAME_OLD") != nullptr;
    return kOld;
}

bool Match::command_bus_old() {
    static const bool kOld = std::getenv("OMC_COMMAND_BUS_OLD") != nullptr;
    return kOld;
}

bool Match::action_bus_old() {
    static const bool kOld = std::getenv("OMC_ACTION_BUS_OLD") != nullptr;
    return kOld;
}

bool Match::executor_check_old() {
    static const bool kOld = std::getenv("OMC_EXECUTOR_CHECK_OLD") != nullptr;
    return kOld;
}

bool Match::net_price_old() {
    static const bool kOld = std::getenv("OMC_NET_PRICE_OLD") != nullptr;
    return kOld;
}

bool Match::is_human(std::int32_t player) const {
    if (player < 0) return false;
    if (cfg_.human_slots.empty()) return player == cfg_.human_player;
    return std::find(cfg_.human_slots.begin(), cfg_.human_slots.end(), int(player)) != cfg_.human_slots.end();
}

bool Match::autocasts(std::int32_t player) const {
    static const bool kOld = std::getenv("OMC_MISSION_AUTOCAST_OLD") != nullptr;
    return is_human(player) || (!kOld && cfg_.mission && player >= 0);
}

std::vector<int> Match::humans() const {
    if (!cfg_.human_slots.empty()) return cfg_.human_slots;
    if (cfg_.human_player >= 0) return {cfg_.human_player};
    return {};
}

static bool carries_proto(const TimedOrder& t) {
    if (!t.is_command) return false;
    const sim::CommandKind k = t.command.kind;
    return k == sim::CommandKind::Train || k == sim::CommandKind::TrainAt || k == sim::CommandKind::TrainLarva ||
           k == sim::CommandKind::WorkerBuild;
}

bool Match::owned(std::int32_t player, const TimedOrder& t) const {
    if (player < 0 || player_rules_.left(player)) return false;
    if (t.is_action) {
        for (const std::uint32_t id : t.action.units)
            if (!controls(player, id)) return false;
        return true;
    }
    if (t.is_command && t.command.kind == sim::CommandKind::Research) return t.command.player == player;
    if (!controls(player, t.unit_id)) return false;
    return world_.units()[t.unit_id].player == player || !carries_proto(t) || t.command.proto.upgrades_folded == 0;
}

bool Match::controls(std::int32_t player, std::uint32_t unit) const {
    return unit < world_.units().size() && player_rules_.controls(world_, player, world_.units()[unit].player);
}

std::int32_t Match::command_owner(std::int32_t player, const TimedOrder& t) const {
    if (t.is_command && t.command.kind == sim::CommandKind::Research) return player;
    if (t.is_action && t.action.units.empty()) return player;
    const std::uint32_t id = t.is_action ? t.action.units.front() : t.unit_id;
    return id < world_.units().size() ? world_.units()[id].player : player;
}

bool Match::leave(std::int32_t player) {
    TimedOrder t;
    t.is_action = true;
    t.action = PlayerRules::leave_action();
    return command(player, std::move(t));
}

bool Match::share_control(std::int32_t player, std::int32_t with, bool on) {
    TimedOrder t;
    t.is_action = true;
    t.action = PlayerRules::share_control_action(with, on);
    return command(player, std::move(t));
}

bool Match::run_rule(std::int32_t player, const ClientAction& a) {
    if (players_ > 0 && std::size_t(player) >= players_) return false;
    if (!player_rules_.apply(world_, player, a)) return false;
    if (LogRecorder* rec = recorder()) rec->add_action(world_.tick(), player, a);
    return true;
}

bool Match::run_as_owners(std::int32_t player, const ClientAction& a) {
    if (!runner_) return false;
    std::vector<std::pair<std::int32_t, ClientAction>> parts;
    for (const std::uint32_t id : a.units) {
        const std::int32_t owner = world_.units()[id].player;
        auto it = std::find_if(parts.begin(), parts.end(), [&](const auto& p) { return p.first == owner; });
        if (it == parts.end()) {
            parts.emplace_back(owner, a);
            parts.back().second.units.clear();
            it = parts.end() - 1;
        }
        it->second.units.push_back(id);
    }
    if (parts.empty()) return runner_(player, a);
    const std::int32_t was = issuer_;
    issuer_ = player;
    bool any = false;
    for (const auto& [owner, part] : parts) any = runner_(owner, part) || any;
    issuer_ = was;
    return any;
}

bool Match::admitted(const TimedOrder& t) const {
    if (executor_check_old() || !t.is_command) return true;
    const sim::Command& c = t.command;
    const std::int64_t n = c.count > 1 ? c.count : 1;
    if (c.kind == sim::CommandKind::Train || c.kind == sim::CommandKind::TrainAt) {
        const std::int64_t minerals = c.mineral_cost * n, gas = c.gas_cost * n;
        constexpr std::int64_t most = std::numeric_limits<std::int32_t>::max();
        if (minerals < 0 || gas < 0 || minerals > most || gas > most) return false;
        return MeleeCommands::can_train(world_, t.unit_id, c.proto, int(minerals), int(gas), MeleeCommands::kPendingCap, int(n))
            .allowed();
    }
    return true;
}

bool Match::run(std::int32_t player, const TimedOrder& t) {
    if (!admitted(t)) {
        ++not_admitted_;
        return false;
    }
    ++executed_;
    struct Depth {
        int& d;
        explicit Depth(int& v) : d(v) { ++d; }
        ~Depth() { --d; }
    } depth(nested_);
    if (PlayerRules::is_rule(t)) return run_rule(player, t.action);
    if (t.is_action) return run_as_owners(player, t.action);
    if (carries_proto(t) && t.command.proto.player != world_.units()[t.unit_id].player) {
        TimedOrder whole = t;
        whole.command.proto.player = world_.units()[t.unit_id].player;
        return execute_timed_order(world_, whole);
    }
    return execute_timed_order(world_, t);
}

bool Match::command(std::int32_t player, TimedOrder t) {
    if (command_bus_old() && PlayerRules::is_rule(t)) return run_rule(player, t.action);
    if (command_bus_old() || player < 0)
        return t.is_action ? (runner_ && runner_(player, t.action)) : execute_timed_order(world_, t);
    t.player = player;
    t.tick = world_.tick();
    if (!owned(player, t)) {
        ++refused_;
        return false;
    }
    if (sender_ && nested_ == 0) {
        ++sent_;
        sender_(t);
        return true;
    }
    return run(player, t);
}

bool Match::execute(std::int32_t player, TimedOrder t) {
    t.player = player;
    t.tick = world_.tick();
    if (!owned(player, t)) {
        ++refused_;
        return false;
    }
    if (localizer_ && !net_price_old()) {
        ++nested_;
        const std::int32_t owner = command_owner(player, t);
        const std::int32_t was = std::exchange(issuer_, owner == player ? issuer_ : player);
        const Localized l = localizer_(owner, t);
        issuer_ = was;
        --nested_;
        if (l == Localized::Refuse) {
            ++not_admitted_;
            return false;
        }
        if (l == Localized::Done) {
            ++executed_;
            return true;
        }
    }
    return run(player, t);
}

void Match::apply_start_grants() {
    if (std::getenv("OMC_NO_START_GRANTS") || !cat_) return;
    for (std::uint32_t h = 0; h < world_.units().size(); ++h) {
        const sim::Unit& hall = world_.unit(h);
        if (!hall.alive || hall.player < 0 || hall.catalog_id.empty() || !cat_->find("CUnit", hall.catalog_id)) continue;
        std::string create_set;
        for (const core::XmlNode& n : cat_->resolved("CUnit", hall.catalog_id))
            if (n.name == "EffectArray" && n.attr_or("index", "") == "Create")
                if (const std::string* v = n.attr("value"); v && !v->empty()) create_set = *v;
        if (create_set.empty() || !cat_->find("CEffect", create_set)) continue;
        for (const core::XmlNode& m : cat_->resolved("CEffect", create_set)) {
            if (m.name != "EffectArray") continue;
            const std::string* eff = m.attr("value");
            if (!eff || eff->empty() || !cat_->find("CEffect", *eff)) continue;
            for (const core::XmlNode& u : cat_->resolved("CEffect", *eff))
                if (u.name == "Upgrades")
                    if (const std::string* up = u.attr("Upgrade"); up && !up->empty() && u.attr_or("Count", "1") != "0") {
                        world_.grant_upgrade(hall.player, *up);
                        if (std::getenv("OMC_START_RALLY_TRACE"))
                            std::fprintf(stderr, "[start-grant] %s %u (player %d): %s -> %s\n", hall.catalog_id.c_str(), h, hall.player, eff->c_str(), up->c_str());
                    }
        }
    }
}

void Match::apply_start_rally() {
    if (!std::getenv("OMC_NO_START_RALLY") && cat_) {
        const std::size_t n = world_.units().size();
        for (std::uint32_t h = 0; h < n; ++h) auto_rally_hall(h, false);
    }
}

void Match::auto_rally_hall(std::uint32_t h, bool replace) {
    if (!std::getenv("OMC_NO_START_RALLY") && cat_ && h < world_.units().size()) {
        sim::Fixed reach = sim::Fixed::from_ratio(13, 2);
        bool farthest = true;
        const std::size_t n = world_.units().size();
        {
            const sim::Unit& hall = world_.unit(h);
            if (std::getenv("OMC_START_RALLY_TRACE") && (hall.catalog_id == "CommandCenter" || hall.catalog_id == "Nexus" || hall.catalog_id == "Hatchery"))
                std::fprintf(stderr, "[start-rally] candidate %s %u alive %d player %d dropoff %d has_rally %d worker_rally %d rally_abil '%s'\n", hall.catalog_id.c_str(), h,
                             int(hall.alive), hall.player, int(hall.drop_off_ground), int(hall.has_rally), int(hall.has_worker_rally),
                             cat_->unit_rally_ability(hall.catalog_id).c_str());
            if (!hall.alive || hall.player < 0 || hall.is_worker || !hall.drop_off_ground || hall.catalog_id.empty() ||
                (!replace && (hall.has_rally || hall.has_worker_rally)) || cat_->unit_rally_ability(hall.catalog_id).empty())
                return;
            if (!OMC_ENV_ONCE("OMC_AUTO_RALLY_DATA_OLD")) {
                const AutoRallyRule rule = auto_rally_rule(*cat_, hall.catalog_id);
                if (rule.found) {
                    reach = rule.radius;
                    farthest = rule.farthest;
                }
                if (std::getenv("OMC_START_RALLY_TRACE"))
                    std::fprintf(stderr, "[start-rally] %s search '%s' radius %.3f farthest %d\n", hall.catalog_id.c_str(),
                                 rule.found ? rule.search.c_str() : "", reach.to_double(), int(farthest));
            }
            std::uint32_t best = sim::kNoTarget;
            sim::Fixed best_d2;
            for (std::uint32_t f = 0; f < n; ++f) {
                const sim::Unit& fld = world_.unit(f);
                if (!fld.alive || fld.resource_left <= 0 || fld.is_gas) continue;
                const sim::Fixed dx = fld.x - hall.x, dy = fld.y - hall.y;
                const sim::Fixed d2 = dx * dx + dy * dy;
                const sim::Fixed one = sim::Fixed::from_int(1), half = sim::Fixed::from_ratio(1, 2);
                sim::Fixed bx = (dx.raw() < 0 ? sim::Fixed() - dx : dx) - one, by = (dy.raw() < 0 ? sim::Fixed() - dy : dy) - half;
                if (bx.raw() < 0) bx = sim::Fixed();
                if (by.raw() < 0) by = sim::Fixed();
                if (std::getenv("OMC_START_RALLY_TRACE"))
                    std::fprintf(stderr, "[start-rally]   field %u at (%.2f, %.2f): centre %.2f, footprint %.2f\n", f, fld.x.to_double(), fld.y.to_double(),
                                 std::sqrt(d2.to_double()), std::sqrt((bx * bx + by * by).to_double()));
                if (bx * bx + by * by > reach * reach) continue;
                if (best == sim::kNoTarget || (farthest ? d2 > best_d2 : d2 < best_d2)) { best = f; best_d2 = d2; }
            }
            if (best == sim::kNoTarget) return;
            world_.set_rally(h, world_.unit(best).x, world_.unit(best).y);
            if (std::getenv("OMC_START_RALLY_TRACE"))
                std::fprintf(stderr, "[start-rally] %s %u at (%.2f, %.2f) -> field %u at (%.2f, %.2f), %.2f away (radius %.3f)\n", hall.catalog_id.c_str(), h,
                             hall.x.to_double(), hall.y.to_double(), best, world_.unit(best).x.to_double(), world_.unit(best).y.to_double(),
                             std::sqrt(best_d2.to_double()), world_.unit(best).radius.to_double());
        }
    }
}

void Match::maybe_ai_research(int player) {
    if (!research_ || !cat_ || player < 0 || std::size_t(player) >= ai_research_.size()) return;
    const AiResearchPlan& plan = ai_research_[player];
    if (plan.tech_id.empty() || plan.upgrades.empty()) return;
    std::string next;
    for (const std::string& tier : plan.upgrades) {
        if (research_->has(player, tier)) continue;
        if (research_->pending(player, tier)) return;
        next = tier;
        break;
    }
    if (next.empty()) return;
    static const bool kAiAllowOld = std::getenv("OMC_AI_RESEARCH_ALLOW_OLD") != nullptr;
    if (!kAiAllowOld && !world_.unit_allowed(player, next)) return;
    bool tech_stands = false;
    std::uint32_t tech_body = sim::kNoTarget;
    for (const sim::Unit& u : world_.units())
        if (u.alive && u.player == player && !u.constructing && u.catalog_id == plan.tech_id) {
            tech_stands = true;
            tech_body = u.id;
            break;
        }
    if (!tech_stands) return;
    const data::Catalog::ResearchInfo info = cat_->research_info(next);
    if (!info.found || info.time <= 0) return;
    sim::Player& pp = world_.player(player);
    if (pp.minerals < info.minerals || pp.gas < info.gas) return;
    pp.minerals -= info.minerals;
    pp.gas -= info.gas;
    research_->begin(player, next, sim::Fixed::from_double(info.time),
                     std::getenv("OMC_RESEARCH_OUTLIVES_HOST") ? sim::kNoTarget : tech_body, info.minerals, info.gas);
}

void Match::run_ai_inject(int player) {
    if (!cast_policy_ || !cat_) return;
    const std::size_t U = world_.units().size();
    for (std::uint32_t q = 0; q < U; ++q) {
        const sim::Unit& qu = world_.units()[q];
        if (!qu.alive || qu.player != player || qu.constructing || qu.loaded) continue;
        if (!qu.orders.empty() && qu.orders.front().type != sim::OrderType::Move) continue;
        auto it = inject_abil_.find(qu.catalog_id);
        if (it == inject_abil_.end()) {
            const data::Catalog::InjectInfo ii = cat_->inject_ability(qu.catalog_id);
            it = inject_abil_.emplace(qu.catalog_id, ii.found ? ii.ability : std::string()).first;
        }
        if (it->second.empty()) continue;
        std::uint32_t best = sim::kNoTarget;
        sim::Fixed bd;
        for (const sim::Unit& h : world_.units()) {
            if (!h.alive || h.player != player || h.spawner_proto < 0 || h.constructing || h.speed.raw() != 0) continue;
            if (world_.inject_pending(h.id)) continue;
            const sim::Fixed dx = h.x - qu.x, dy = h.y - qu.y, d2 = dx * dx + dy * dy;
            if (d2 > sim::Fixed::from_int(12 * 12)) continue;
            if (best == sim::kNoTarget || d2 < bd) { best = h.id; bd = d2; }
        }
        if (best == sim::kNoTarget) continue;
        LogRecorder* rec = recorder();
        cast_policy_->book(world_, world_.units()[q].catalog_id, it->second);
        bool cast = false;
        {
            LogRecorder::Mute mute(rec);
            cast = cast_policy_->cast_now(world_, q, it->second, best);
        }
        if (cast) ++ai_injects_;
        if (cast && rec) {
            ReplayNote n;
            n.kind = NoteKind::CastNow;
            n.unit = q;
            n.target = best;
            n.abil = it->second;
            rec->add_note(world_.tick(), player, std::move(n));
        }
    }
}
}
