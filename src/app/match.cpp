#include "omc/app/match.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "omc/ai/difficulty.hpp"
#include "omc/app/match_result.hpp"
#include "omc/app/melee_commands.hpp"
#include "omc/core/env_once.hpp"
#include "omc/render/frame_prof.hpp"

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

void Match::tick(MatchRules& rules) {
    struct Depth {
        int& d;
        explicit Depth(int& v) : d(v) { ++d; }
        ~Depth() { --d; }
    } depth(nested_);
    if (!start_grants_done_) {
        start_grants_done_ = true;
        apply_start_grants();
        rules.on_start_grants();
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
    rules.before_world();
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
    }
    {
        OMC_PROF_SCOPE("st.world");
        world_.step();
    }
    for (const auto& [did, dcmd] : world_.take_deferred()) rules.deferred(did, dcmd);
    rules.after_world();
    if (research_) research_->apply_completed(upgrade_fold_new_);
    rules.after_research();
    auto drive_ai = [&](size_t p) {
        if (ai_paused_ || cfg_.mission || world_.player(int32_t(p)).defeated) return;
        OMC_PROF_SCOPE("st.ai");
        ais_[p]->update(world_);
        maybe_ai_research(int(p));
        if (ai_inject_) run_ai_inject(int(p));
        if (cast_policy_) cast_policy_->run(world_, int(p));
    };
    auto own_period = [&](size_t p) { return p < ai_own_period_.size() ? ai_own_period_[p] : 0; };
    if (!replay_drive_ && !ai_own_period_.empty()) {
        if (ai_own_counter_.size() < ai_own_period_.size()) ai_own_counter_.resize(ai_own_period_.size(), 0);
        for (size_t p = 0; p < ais_.size(); ++p)
            if (own_period(p) > 0 && !is_human(int(p)) &&
                ++ai_own_counter_[p] >= own_period(p)) {
                ai_own_counter_[p] = 0;
                drive_ai(p);
            }
    }
    if (!replay_drive_ && ++tick_counter_ >= cfg_.ai_period_ticks) {
        tick_counter_ = 0;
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
    }
    rules.end_of_tick();
    if (players_ > 2 && !defeat_per_frame_old() && !MatchResult::sole_player_rule()) world_.refresh_defeats();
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

bool Match::is_human(std::int32_t player) const {
    if (player < 0) return false;
    if (cfg_.human_slots.empty()) return player == cfg_.human_player;
    return std::find(cfg_.human_slots.begin(), cfg_.human_slots.end(), int(player)) != cfg_.human_slots.end();
}

std::vector<int> Match::humans() const {
    if (!cfg_.human_slots.empty()) return cfg_.human_slots;
    if (cfg_.human_player >= 0) return {cfg_.human_player};
    return {};
}

bool Match::owned(std::int32_t player, const TimedOrder& t) const {
    if (player < 0) return false;
    if (t.is_action) {
        for (const std::uint32_t id : t.action.units)
            if (id >= world_.units().size() || world_.units()[id].player != player) return false;
        return true;
    }
    if (t.is_command && t.command.kind == sim::CommandKind::Research) return t.command.player == player;
    if (t.unit_id >= world_.units().size()) return false;
    return world_.units()[t.unit_id].player == player;
}

bool Match::admitted(const TimedOrder& t) const {
    if (executor_check_old() || !t.is_command) return true;
    const sim::Command& c = t.command;
    const int n = c.count > 1 ? c.count : 1;
    if (c.kind == sim::CommandKind::Train || c.kind == sim::CommandKind::TrainAt)
        return MeleeCommands::can_train(world_, t.unit_id, c.proto, c.mineral_cost * n, c.gas_cost * n,
                                        MeleeCommands::kPendingCap)
            .allowed();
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
    if (t.is_action) return runner_ && runner_(player, t.action);
    return execute_timed_order(world_, t);
}

bool Match::command(std::int32_t player, TimedOrder t) {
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
        const sim::Fixed reach = sim::Fixed::from_ratio(13, 2);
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
                if (best == sim::kNoTarget || d2 > best_d2) { best = f; best_d2 = d2; }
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
        if (cast_policy_->cast_now(world_, q, it->second, best)) ++ai_injects_;
    }
}
}
