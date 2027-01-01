#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <tuple>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/economy.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/sim/fixed_math.hpp"
#include "omc/sim/script_access.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

bool env_on(const char* name) {
    const char* e = std::getenv(name);
    return e && *e && *e != '0';
}

constexpr std::int64_t kRiseTicks = 5 * script::Vm::kTicksPerSecond;

using Spot = std::pair<sim::Fixed, sim::Fixed>;

Spot spot_of(double x, double y) { return {sim::Fixed::from_double(x), sim::Fixed::from_double(y)}; }

sim::Fixed fixed_arg(const NativeCall& c, int k) { return sim::Fixed::from_raw(std::int32_t(c.i(k))); }

std::int64_t raw_dist2(const sim::Unit& u, const Spot& at) {
    const std::int64_t dx = std::int64_t(u.x.raw()) - at.first.raw(), dy = std::int64_t(u.y.raw()) - at.second.raw();
    return dx * dx + dy * dy;
}

bool wave_leave_old() {
    static const bool old = std::getenv("OMC_WAVE_LEAVE_OLD") != nullptr;
    return old;
}

Spot escort_place(const sim::Unit& followed, sim::Fixed offset, sim::Fixed angle) {
    static const bool compass_old = env_on("OMC_WAVE_ESCORT_ANGLE_OLD");
    constexpr std::int64_t kDegreesQ16 = 3754936;
    if (!compass_old) angle = angle + sim::Fixed::from_raw(std::int32_t(std::int64_t(followed.facing.raw()) * kDegreesQ16 / 65536));
    return {followed.x + offset * sim::cos_degrees(angle), followed.y + offset * sim::sin_degrees(angle)};
}

bool rests_at(const sim::Unit& u, const Spot& at) {
    return u.orders.empty() && u.arrived && u.arrive_x == at.first && u.arrive_y == at.second;
}

bool centre_of(const sim::World& world, const std::vector<std::int64_t>& units, Spot& out) {
    std::int64_t x = 0, y = 0, n = 0;
    for (std::int64_t h : units) {
        if (h < 1 || std::size_t(h) > world.units().size()) continue;
        const sim::Unit& u = world.units()[std::size_t(h - 1)];
        if (!u.alive) continue;
        x += u.x.raw();
        y += u.y.raw();
        ++n;
    }
    if (n == 0) return false;
    out = {sim::Fixed::from_raw(std::int32_t(x / n)), sim::Fixed::from_raw(std::int32_t(y / n))};
    return true;
}

}

static bool wave_retry_old() {
    static const bool old = env_on("OMC_WAVE_RETRY_OLD");
    return old;
}

Value MissionScript::send_wave(NativeCall& c) {
    if (wave_life()) return plan_wave(c);
    ++waves_sent_;
    const int player = int(c.i(0));
    WaveSetup setup = wave_setup_[player];
    wave_setup_.erase(player);
    const int dd = difficulty_ + 1;
    std::map<std::string, int> need;
    for (const WaveAdd& a : wave_adds_)
        if (a.difficulty == dd && a.count > 0) need[a.type] += a.count;
    wave_adds_.clear();

    Wave w;
    w.player = player;
    w.tick = rt_.vm().now();
    auto usable = [this, player](std::uint32_t i) {
        const sim::Unit& u = world_.units()[i];
        return u.alive && script_player(u.player) == player && !u.hidden && !u.loaded && u.speed.raw() > 0 &&
               !in_wave_.count(unit_handle(i)) && !natives_.script_controlled.count(unit_handle(i)) && !rebuilt_units_.count(unit_handle(i));
    };
    for (std::int64_t h : setup.use_units)
        if (h > 0 && std::size_t(h - 1) < world_.units().size() && usable(std::uint32_t(h - 1))) {
            w.units.push_back(h);
            in_wave_.insert(h);
        }
    const bool train = !env_on("OMC_WAVE_TRAIN_OLD") && cat_ && c.i(1) > 0;
    std::map<std::string, int> left;
    for (auto& [type, n] : need) {
        int got = 0;
        for (std::uint32_t i = 0; i < world_.units().size() && got < n; ++i) {
            if (!usable(i)) continue;
            const bool match = (i < types_.size() && types_[i] == type) || world_.units()[i].catalog_id == type;
            if (!match) continue;
            w.units.push_back(unit_handle(i));
            in_wave_.insert(unit_handle(i));
            ++got;
        }
        if (n > got && train) {
            const int queued = train_for_wave(player, type, n - got);
            if (queued >= 0 && !wave_retry_old()) {
                left[type] = n - got;
                continue;
            }
            if (queued > 0) left[type] = queued;
            const int lost = n - got - std::max(queued, 0);
            wstats_.wave_missing += std::size_t(lost);
            if (lost > 0) rt_.log("wave_missing", type + " p" + std::to_string(player) + " x" + std::to_string(lost));
        } else {
            wstats_.wave_missing += std::size_t(n - got);
            if (n - got > 0) rt_.log("wave_missing", type + " p" + std::to_string(player) + " x" + std::to_string(n - got));
        }
    }

    if (setup.target_kind == 1) {
        w.has_target = true;
        w.tx = setup.tx;
        w.ty = setup.ty;
    } else if (setup.target_kind == 2) {
        if (sim::Unit* t = unit(setup.target_unit); t && t->alive) {
            w.has_target = true;
            w.tx = t->x.to_double();
            w.ty = t->y.to_double();
        }
    } else if (setup.target_kind == 3) {
        auto is_target = [&](int p) {
            if (p <= 0 || p == player || world_.are_allied(world_player(p), world_player(player))) return false;
            if (setup.target_players.empty()) return true;
            return std::find(setup.target_players.begin(), setup.target_players.end(), p) != setup.target_players.end();
        };
        const sim::Unit* pick = nullptr;
        for (const sim::Unit& u : world_.units()) {
            if (!u.alive || u.hidden || !is_target(script_player(u.player))) continue;
            if (u.attributes & sim::kAttrStructure) {
                pick = &u;
                break;
            }
            if (!pick) pick = &u;
        }
        if (pick) {
            w.has_target = true;
            w.tx = pick->x.to_double();
            w.ty = pick->y.to_double();
        }
    }

    std::vector<std::pair<double, double>> legs = setup.waypoints;
    if (w.has_target) legs.push_back({w.tx, w.ty});
    if (!left.empty()) {
        int queued = 0;
        for (const auto& [type, n] : left) queued += n;
        rt_.log("wave", "player " + std::to_string(player) + " gathers " + std::to_string(w.units.size()) + " units, trains " +
                            std::to_string(queued) + " for up to " + std::to_string(c.i(1)) + " s");
        pending_waves_.push_back({std::move(w), std::move(legs), std::move(left),
                                  rt_.vm().now() + c.i(1) * script::Vm::kTicksPerSecond});
    } else {
        rt_.log("wave", "player " + std::to_string(player) + " units " + std::to_string(w.units.size()) +
                            (w.has_target ? " target" : " no target") + " in " + std::to_string(c.i(1)) + " s");
        dispatch_wave(std::move(w), legs);
    }
    if (c.b(2)) c.wait_ticks(std::max<std::int64_t>(1, c.i(1) * script::Vm::kTicksPerSecond));
    return Value::of_int(std::int64_t(waves_sent_));
}

void MissionScript::bind_waves() {
    bind_campaign_ai();
    bind_ai_settings();
    bind_wave_members();
    bind_town();
    if (env_on("OMC_ATTACK_WAVE_OLD")) return;
    script::Vm& vm = rt_.vm();
    vm.bind("AIAttackWaveAddUnits", [this](NativeCall& c) {
        wave_adds_.push_back({int(c.i(0)), int(c.i(1)), c.s(2)});
        return Value{};
    });
    vm.bind("AIAttackWaveAddWaypoint", [this](NativeCall& c) {
        if (const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1)))
            wave_setup_[int(c.i(0))].waypoints.push_back({p->x, p->y});
        return Value{};
    });
    vm.bind("AIAttackWaveClearWaypoints", [this](NativeCall& c) {
        wave_setup_[int(c.i(0))].waypoints.clear();
        return Value{};
    });
    vm.bind("AIAttackWaveSetTargetPoint", [this](NativeCall& c) {
        if (const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1))) {
            WaveSetup& s = new_wave_target(int(c.i(0)));
            s.target_kind = 1;
            s.tx = p->x;
            s.ty = p->y;
        }
        return Value{};
    });
    auto target_unit = [this](NativeCall& c) {
        WaveSetup& s = new_wave_target(int(c.i(0)));
        s.target_kind = 2;
        s.target_unit = c.i(1);
        return Value{};
    };
    vm.bind("AIAttackWaveSetTargetUnit", target_unit);
    vm.bind("AIAttackWaveSetTargetUnitPoint", target_unit);
    vm.bind("AIAttackWaveSetTargetUnitGroup", [this](NativeCall& c) {
        const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(c.i(1));
        WaveSetup& s = new_wave_target(int(c.i(0)));
        s.target_kind = 2;
        s.target_unit = g && !g->units.empty() ? g->units.front() : 0;
        return Value{};
    });
    vm.bind("AIAttackWaveSetTargetPlayer", [this](NativeCall& c) {
        const script::PlayerGroupObj* g = rt_.vm().as<script::PlayerGroupObj>(c.i(1));
        WaveSetup& s = new_wave_target(int(c.i(0)));
        s.target_kind = 3;
        s.target_players = g ? g->players : std::vector<int>{};
        return Value{};
    });
    auto melee = [this](NativeCall& c) {
        WaveSetup& s = new_wave_target(int(c.i(0)));
        s.target_kind = 3;
        s.target_players.clear();
        return Value{};
    };
    for (const char* n : {"AIAttackWaveSetTargetMelee", "AIAttackWaveSetTargetMeleeHarass",
                          "AIAttackWaveSetTargetMeleeDefend"})
        vm.bind(n, melee);
    vm.bind("AIAttackWaveUseUnit", [this](NativeCall& c) {
        wave_setup_[int(c.i(0))].use_units.push_back(c.i(1));
        return Value{};
    });
    vm.bind("AIAttackWaveUseGroup", [this](NativeCall& c) {
        if (const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(c.i(1)))
            for (std::int64_t h : g->units) wave_setup_[int(c.i(0))].use_units.push_back(h);
        return Value{};
    });
    for (const char* n : {"AIAttackWaveSetGatherPoint", "AIAttackWaveSetKeepAlive", "AIAttackWaveSetGatherEarlyNoReplace",
                          "AIAttackWaveCancel"})
        vm.bind(n, [](NativeCall&) { return Value{}; });

    vm.bind("AIAttackWaveSend", [this](NativeCall& c) { return send_wave(c); });
    bind_wave_life();
}

void MissionScript::dispatch_wave(Wave w, const std::vector<std::pair<double, double>>& legs, const LiveWave* from) {
    if (!w.units.empty()) {
        ++wstats_.waves_formed;
        wstats_.wave_units += w.units.size();
    }
    for (std::int64_t h : w.units) {
        bool first = !(from && !legs.empty() && by_gathering(*from, h) && wave_order(h, sim::OrderType::AttackMove, from->gather.first, from->gather.second, false));
        for (const auto& [x, y] : legs) {
            sim::Order o;
            o.type = sim::OrderType::AttackMove;
            o.tx = sim::Fixed::from_double(x);
            o.ty = sim::Fixed::from_double(y);
            static const bool kWaveTriggerOld = env_on("OMC_SCRIPT_BEHAVIOR_APPLY_OLD");
            world_.issue(std::uint32_t(h - 1), o, !first, true, !kWaveTriggerOld);
            first = false;
        }
        if (!legs.empty()) {
            if (ordered_.size() >= 4096) ordered_.erase(ordered_.begin());
            const sim::Unit& u = world_.units()[std::size_t(h - 1)];
            ordered_.push_back({h, u.x.to_double(), u.y.to_double(), rt_.vm().now(), "wave"});
        }
    }
    waves_.push_back(std::move(w));
}

static double second_form_time(const data::Catalog& cat, const std::string& first, const std::string& type) {
    for (const data::Catalog::TrainProduct& p : cat.unit_train_products(first))
        if (p.unit == type) return std::max(p.time, 0.0);
    for (const std::string& ability : cat.array_links("CUnit", first, "AbilArray")) {
        const auto spec = ability.empty() ? std::nullopt : cat.morph_spec(ability);
        if (spec && (spec->target == type || (!spec->stages.empty() && spec->stages.back().unit == type))) return spec->morph_time;
    }
    return -1;
}

std::vector<WaveMaker> MissionScript::wave_makers(int side, const std::string& type) const {
    std::vector<WaveMaker> producers;
    static const bool tech_kept = env_on("OMC_CAMPAIGN_TECH_OLD");
    const auto producer_of = [&](std::uint32_t id, const data::Catalog::TrainProduct& p) {
        const auto row = cat_->ability_info_row(p.ability, p.command);
        const int batch = row && row->unit_count > 1 && !wave_retry_old() ? row->unit_count : 1;
        if (world_.has_train_rows()) return WaveMaker{id, 0, 0, row && row->time > 0 ? row->time : p.time, batch};
        return WaveMaker{id, row ? row->minerals / batch : 0, row ? row->gas / batch : 0, row && row->time > 0 ? row->time : p.time, batch};
    };
    for (std::uint32_t i = 0; i < world_.units().size(); ++i) {
        const sim::Unit& u = world_.units()[i];
        if (!u.alive || u.player != side || u.constructing || !(u.attributes & sim::kAttrStructure)) continue;
        bool found = false;
        for (const data::Catalog::TrainProduct& p : cat_->unit_train_products(u.catalog_id)) {
            if (p.unit != type) continue;
            producers.push_back(producer_of(i, p));
            found = true;
            break;
        }
        static const bool kWaveLarvaOld = env_on("OMC_WAVE_LARVA_OLD");
        if (!found && !kWaveLarvaOld && u.spawner_proto >= 0)
            for (const data::Catalog::TrainProduct& p : cat_->unit_train_products("Larva")) {
                const double more = p.unit == type ? 0 : tech_kept ? -1 : second_form_time(*cat_, p.unit, type);
                if (more < 0) continue;
                producers.push_back(producer_of(i, p));
                producers.back().time += more;
                producers.back().from_larva = true;
                if (more > 0) producers.back().batch = 1;
                break;
            }
    }
    return producers;
}

static void keep_nearest_town(std::vector<WaveMaker>& makers, const sim::World& world, const AiSettings& settings, const RebuildMark& post) {
    const auto town_of = [&](const WaveMaker& m) { return nearest_town(settings, world.units()[m.id].x, world.units()[m.id].y); };
    AiSettings living;
    for (const WaveMaker& m : makers)
        if (const auto town = settings.towns.find(town_of(m)); town != settings.towns.end()) living.towns.insert(*town);
    if (living.towns.size() < 2) return;
    const int nearest = nearest_town(living, post.x, post.y);
    makers.erase(std::remove_if(makers.begin(), makers.end(), [&](const WaveMaker& m) { return town_of(m) != nearest; }), makers.end());
}

int MissionScript::train_for_wave(int player, const std::string& type, int n, std::uint32_t* paid_at, std::int64_t in_ticks, const RebuildMark* post) {
    const app::PlayerCatalogScope view(natives_.player_catalogs, cat_, world_, world_player(player));
    if (!cat_ || n <= 0) return 0;
    const int wp = world_player(player);
    std::vector<WaveMaker> producers = wave_makers(wp, type);
    if (producers.empty()) return wave_retry_old() ? 0 : -1;
    if (const auto known = ai_settings_.find(player); post && known != ai_settings_.end() && known->second.near_town_refill)
        keep_nearest_town(producers, world_, known->second, *post);
    auto it = type_protos_.find(type);
    sim::Unit proto;
    if (it == type_protos_.end() || cat_->layered_on()) {
        try {
            proto = app::make_unit(*cat_, type, 0);
        } catch (const std::exception&) {
            return 0;
        }
        if (!cat_->layered_on()) type_protos_.emplace(type, proto);
    } else {
        proto = it->second;
    }
    proto.player = wp;
    static const bool free_waves = env_on("OMC_WAVE_FREE_OLD");
    const bool pays = paid_at || !free_waves;
    const data::UnitCost price = pays ? data::unit_cost(*cat_, type) : data::UnitCost{};
    int queued = 0;
    while (queued < n && !producers.empty()) {
        auto best = producers.begin();
        for (auto p = producers.begin(); p != producers.end(); ++p)
            if (world_.queue_count(p->id) < world_.queue_count(best->id)) best = p;
        if (in_ticks >= 0 && sim::ScriptAccess::train_ticks(world_, best->id, sim::Fixed::from_double(best->time), best->from_larva) > in_ticks) {
            producers.erase(best);
            continue;
        }
        const int minerals = best->minerals + price.minerals, gas = best->gas + price.gas;
        if (pays && (world_.player(wp).minerals < minerals * best->batch || world_.player(wp).gas < gas * best->batch)) break;
        if (world_.queue_train(best->id, proto, minerals, gas, sim::Fixed::from_double(best->time), best->batch)) {
            queued += best->batch;
            if (paid_at) *paid_at = best->id;
            continue;
        }
        if (wave_retry_old()) break;
        producers.erase(best);
    }
    if (!paid_at) wstats_.wave_trained += std::size_t(queued);
    return queued;
}

void MissionScript::cover_need(int player, const std::map<std::string, int>& need,
                               std::map<int, std::unordered_map<std::string, int>>& coming, std::int64_t in_ticks) {
    const auto known = coming.find(player);
    std::unordered_map<std::string, int>& due = known == coming.end() ? coming[player] : known->second;
    if (known == coming.end()) {
        world_.pending_by_type(world_player(player), due);
        leave_out_rebuilt(player, due);
    }
    for (const auto& [type, n] : need) {
        const int covered = std::min(n, due[type]);
        due[type] -= covered;
        if (n > covered) due[type] += std::max(0, train_for_wave(player, type, n - covered, nullptr, in_ticks) - (n - covered));
    }
}

void MissionScript::train_missing() {
    std::map<int, std::unordered_map<std::string, int>> coming;
    cancel_late_training();
    for (const PendingWave& pw : pending_waves_) cover_need(pw.w.player, pw.need, coming);
    for (const LiveWave& w : live_waves_)
        if (!w.sent && wave_raises(w)) cover_need(w.player, w.need, coming, late_training_old() ? -1 : std::max<std::int64_t>(0, w.deadline - rt_.vm().now()));
}

void MissionScript::step_waves() {
    if (pending_waves_.empty() && live_waves_.empty()) return;
    if (natives_.ai_time_paused) {
        for (PendingWave& p : pending_waves_) ++p.deadline;
        for (LiveWave& w : live_waves_) ++w.deadline;
        return;
    }
    const std::int64_t now = rt_.vm().now();
    static const bool trains_twice = env_on("OMC_WAVE_TRAIN_TWICE_OLD");
    const bool trains = now % script::Vm::kTicksPerSecond == 0 && !wave_retry_old();
    if (trains && trains_twice) train_missing();
    for (std::size_t k = 0; k < pending_waves_.size();) {
        PendingWave& pw = pending_waves_[k];
        const int player = pw.w.player;
        for (auto& [type, n] : pw.need) {
            for (std::uint32_t i = 0; i < world_.units().size() && n > 0; ++i) {
                const sim::Unit& u = world_.units()[i];
                if (!u.alive || script_player(u.player) != player || u.hidden || u.loaded || u.speed.raw() <= 0 || u.catalog_id != type ||
                    in_wave_.count(unit_handle(i)) || natives_.script_controlled.count(unit_handle(i)) || rebuilt_units_.count(unit_handle(i)))
                    continue;
                pw.w.units.push_back(unit_handle(i));
                in_wave_.insert(unit_handle(i));
                --n;
            }
        }
        int left = 0;
        for (const auto& [type, n] : pw.need) left += n;
        if (left > 0 && now < pw.deadline) {
            ++k;
            continue;
        }
        wstats_.wave_missing += std::size_t(left);
        rt_.log("wave", "player " + std::to_string(player) + " units " + std::to_string(pw.w.units.size()) +
                            (pw.w.has_target ? " target" : " no target") + " after gathering, " + std::to_string(left) + " missing");
        dispatch_wave(std::move(pw.w), pw.legs);
        pending_waves_.erase(pending_waves_.begin() + std::ptrdiff_t(k));
    }
    step_live_waves();
    if (trains && !trains_twice) train_missing();
}

bool MissionScript::wave_life() const {
    static const bool old = env_on("OMC_WAVE_LIFE_OLD");
    return !old && !rt_.vm().first_run_version();
}

void MissionScript::bind_campaign_ai() {
    static const bool fed = env_on("OMC_CAMPAIGN_SUPPLY_OLD");
    rt_.vm().bind_since(script::kRunVersion, "AIStart", [this](NativeCall& c) {
        if (!fed) world_.set_supply_ceiling(world_player(int(c.i(0))), sim::Fixed::from_int(c.b(1) ? -1 : 200));
        if (c.b(1)) campaign_ai_.insert(int(c.i(0)));
        else campaign_ai_.erase(int(c.i(0)));
        apply_ai_targets();
        return Value{};
    });
}

MissionScript::WaveSetup& MissionScript::new_wave_target(int player) {
    if (const auto it = wave_plans_.find(player); it != wave_plans_.end()) {
        it->second.patrol = false;
        it->second.group.clear();
    }
    return wave_setup_[player];
}

void MissionScript::bind_wave_life() {
    if (env_on("OMC_WAVE_LIFE_OLD")) return;
    auto bind = [this](const char* name, script::NativeFn fn) { rt_.vm().bind_since(script::kRunVersion, name, std::move(fn)); };
    bind("AIAttackWaveSetGatherPoint", [this](NativeCall& c) {
        if (const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1))) wave_gather_[int(c.i(0))] = spot_of(p->x, p->y);
        else wave_gather_.erase(int(c.i(0)));
        return Value{};
    });
    bind("AIAttackWaveSetGatherEarlyNoReplace", [this](NativeCall& c) {
        wave_plans_[int(c.i(0))].gather_early = true;
        return Value{};
    });
    bind("AIAttackWaveSetKeepAlive", [this](NativeCall& c) {
        wave_plans_[int(c.i(0))].keep_alive = true;
        return Value{};
    });
    bind("AIAttackWaveSetTargetPatrol", [this](NativeCall& c) {
        new_wave_target(int(c.i(0))).target_kind = 0;
        wave_plans_[int(c.i(0))].patrol = true;
        return Value{};
    });
    bind("AIAttackWaveSetTargetRegion", [this](NativeCall& c) {
        const Value centre = rt_.vm().call_native("RegionGetCenter", {Value::of_handle(c.i(1))});
        if (const script::PointObj* p = rt_.vm().as<script::PointObj>(centre.i)) {
            WaveSetup& s = new_wave_target(int(c.i(0)));
            s.target_kind = 1;
            s.tx = p->x;
            s.ty = p->y;
        }
        return Value{};
    });
    bind_wave_hunt();
    bind_wave_escorts();
    bind_wave_handles();
}

void MissionScript::bind_wave_escorts() {
    auto bind = [this](const char* name, script::NativeFn fn) { rt_.vm().bind_since(script::kRunVersion, name, std::move(fn)); };
    auto escort = [this](NativeCall& c) {
        WaveSetup& s = new_wave_target(int(c.i(0)));
        s.target_kind = 3;
        s.target_players.clear();
        if (const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(c.i(1))) wave_plans_[int(c.i(0))].group = g->units;
        return Value{};
    };
    bind("AIAttackWaveSetTargetEscort", escort);
    bind("AIAttackWaveSetTargetEscortNL", escort);
    static const bool any_followed = env_on("OMC_WAVE_ESCORT_GROUP_OLD");
    const auto escorted = [this](int player, std::int64_t followed) {
        const auto& group = wave_plans_[player].group;
        return any_followed || std::find(group.begin(), group.end(), followed) != group.end();
    };
    bind("AIAttackWaveAddEscortType", [this, escorted](NativeCall& c) {
        if (!escorted(int(c.i(0)), c.i(2))) return Value{};
        wave_plans_[int(c.i(0))].escorts.push_back({0, c.s(1), c.i(2), fixed_arg(c, 3), fixed_arg(c, 4)});
        return Value{};
    });
    bind("AIAttackWaveAddEscortUnit", [this, escorted](NativeCall& c) {
        if (!escorted(int(c.i(0)), c.i(2))) return Value{};
        wave_plans_[int(c.i(0))].escorts.push_back({c.i(1), std::string(), c.i(2), fixed_arg(c, 3), fixed_arg(c, 4)});
        return Value{};
    });
}

void MissionScript::bind_wave_handles() {
    auto bind = [this](const char* name, script::NativeFn fn) { rt_.vm().bind_since(script::kRunVersion, name, std::move(fn)); };
    auto find = [this](std::int64_t id) {
        return std::find_if(live_waves_.begin(), live_waves_.end(), [id](const LiveWave& w) { return w.id == id; });
    };
    bind("AIGetAllEscortsGroup", [this](NativeCall& c) {
        std::vector<std::int64_t> units;
        const std::int64_t arg = c.argc > 0 ? c.i(c.argc - 1) : 0;
        static const bool one_only = env_on("OMC_ESCORTS_OF_GROUP_OLD");
        const script::Program& program = rt_.vm().program();
        const std::vector<int>& params = program.natives[std::size_t(c.native)].params;
        const bool grouped = !one_only && !params.empty() && program.type(params.back()).name == "unitgroup";
        const script::UnitGroupObj* g = grouped ? rt_.vm().as<script::UnitGroupObj>(arg) : nullptr;
        const std::vector<std::int64_t> followed = g ? g->units : std::vector<std::int64_t>{grouped ? 0 : arg};
        for (const LiveWave& w : live_waves_)
            for (const WaveEscort& e : w.escorts)
                if (std::find(followed.begin(), followed.end(), e.followed) != followed.end() && in_live_wave(w, e.unit)) units.push_back(e.unit);
        return Value::of_handle(new_group(std::move(units)));
    });
    bind("AIUnitGetWave", [this](NativeCall& c) {
        for (const LiveWave& w : live_waves_)
            if (in_live_wave(w, c.i(0))) return Value::of_handle(w.id);
        return Value{};
    });
    bind("AIWaveGetUnits", [this, find](NativeCall& c) {
        std::vector<std::int64_t> units;
        if (const auto w = find(c.i(0)); w != live_waves_.end())
            for (std::int64_t h : w->units)
                if (in_live_wave(*w, h)) units.push_back(h);
        return Value::of_handle(new_group(std::move(units)));
    });
    const auto drop = [this, find](NativeCall& c) {
        const auto w = find(c.i(0));
        if (w == live_waves_.end()) return Value{};
        for (std::int64_t h : w->units) in_wave_.erase(h);
        live_waves_.erase(w);
        return Value{};
    };
    bind("AIAttackWaveCancel", drop);
    if (env_on("OMC_WAVE_DELETE_OLD")) return;
    bind("AIWaveDelete", drop);
    bind("WaveLastCreated", [this](NativeCall&) { return Value::of_handle(std::int64_t(waves_sent_)); });
}

bool MissionScript::wave_can_use(int player, std::uint32_t id, bool rebuilt_too) const {
    const sim::Unit& u = world_.units()[id];
    return u.alive && script_player(u.player) == player && !u.hidden && !u.loaded && u.speed.raw() > 0 &&
           !in_wave_.count(unit_handle(id)) && !natives_.script_controlled.count(unit_handle(id)) &&
           (rebuilt_too || !rebuilt_units_.count(unit_handle(id)));
}

bool MissionScript::in_live_wave(const LiveWave& w, std::int64_t handle) const {
    if (handle < 1 || std::size_t(handle) > world_.units().size() || !in_wave_.count(handle)) return false;
    const sim::Unit& u = world_.units()[std::size_t(handle - 1)];
    return u.alive && script_player(u.player) == w.player && !natives_.script_controlled.count(handle) &&
           std::find(w.units.begin(), w.units.end(), handle) != w.units.end();
}

void MissionScript::join_wave(LiveWave& w, std::int64_t handle) {
    for (LiveWave& o : live_waves_) {
        o.units.erase(std::remove(o.units.begin(), o.units.end(), handle), o.units.end());
        o.picked.erase(handle);
    }
    w.units.push_back(handle);
    in_wave_.insert(handle);
}

void MissionScript::prune_wave(LiveWave& w) {
    std::vector<std::int64_t> kept;
    for (std::int64_t h : w.units) {
        if (in_live_wave(w, h)) {
            kept.push_back(h);
            continue;
        }
        w.sent_to.erase(h);
        static const bool lost_old = env_on("OMC_WAVE_LOST_UNIT_OLD");
        if (const sim::Unit& u = world_.units()[std::size_t(h - 1)]; !lost_old && u.alive && script_player(u.player) != w.player) in_wave_.erase(h);
        const auto it = w.picked.find(h);
        if (it == w.picked.end()) continue;
        if (w.gathers && !w.gather_early && !world_.units()[std::size_t(h - 1)].alive) ++w.need[it->second];
        w.picked.erase(it);
    }
    w.units = std::move(kept);
}

bool MissionScript::unit_fights(const sim::Unit& u) const {
    return u.target < world_.units().size() && world_.units()[u.target].alive;
}

bool MissionScript::wave_order(std::int64_t handle, sim::OrderType type, sim::Fixed x, sim::Fixed y, bool queued) {
    static const bool kTriggerOld = env_on("OMC_SCRIPT_BEHAVIOR_APPLY_OLD");
    const sim::Unit& u = world_.units()[std::size_t(handle - 1)];
    if (u.hidden || u.loaded) return false;
    sim::Order o;
    o.type = type;
    o.tx = x;
    o.ty = y;
    return world_.issue(std::uint32_t(handle - 1), o, queued, true, !kTriggerOld);
}

Value MissionScript::plan_wave(NativeCall& c) {
    ++waves_sent_;
    const int player = int(c.i(0));
    const WaveSetup setup = wave_setup_[player];
    wave_setup_.erase(player);
    WavePlan plan = wave_plans_[player];
    wave_plans_.erase(player);
    if (!env_on("OMC_WAVE_TARGET_OLD")) {
        WaveSetup kept = setup;
        kept.waypoints.clear();
        kept.use_units.clear();
        if (kept.target_kind != 0) wave_setup_[player] = std::move(kept);
        if (plan.patrol) wave_plans_[player].patrol = true;
        if (!plan.group.empty()) wave_plans_[player].group = plan.group;
    }

    LiveWave w;
    w.id = std::int64_t(waves_sent_);
    w.player = player;
    for (const WaveAdd& a : wave_adds_)
        if (a.difficulty == difficulty_ + 1 && a.count > 0) w.need[a.type] += a.count;
    wave_adds_.clear();
    w.gather_early = plan.gather_early;
    w.keep_alive = plan.keep_alive;
    if (const auto g = wave_gather_.find(player); g != wave_gather_.end()) {
        w.gathers = true;
        w.gather = g->second;
    }
    w.deadline = rt_.vm().now() + c.i(1) * script::Vm::kTicksPerSecond;
    for (const auto& [x, y] : setup.waypoints) w.legs.push_back(spot_of(x, y));
    w.target_players = setup.target_players;
    w.group = std::move(plan.group);
    w.escorts = std::move(plan.escorts);
    if (plan.patrol && !w.legs.empty()) {
        w.goal = std::uint8_t(WaveGoal::Patrol);
    } else if (!w.group.empty()) {
        w.goal = std::uint8_t(WaveGoal::Group);
    } else if (setup.target_kind == 1) {
        w.goal = std::uint8_t(WaveGoal::Point);
        std::tie(w.tx, w.ty) = spot_of(setup.tx, setup.ty);
    } else if (setup.target_kind == kHuntTarget) {
        w.goal = std::uint8_t(WaveGoal::Hunt);
        w.goal_unit = setup.target_unit;
    } else if (setup.target_kind >= 2 || plan.patrol) {
        w.goal = std::uint8_t(WaveGoal::Unit);
        w.goal_unit = setup.target_kind == 2 ? setup.target_unit : 0;
    } else if (!w.legs.empty()) {
        w.goal = std::uint8_t(WaveGoal::Point);
        std::tie(w.tx, w.ty) = w.legs.back();
        w.legs.pop_back();
    }

    static const bool named_stay = env_on("OMC_WAVE_NAMED_UNIT_OLD");
    const auto take = [&](std::int64_t h) {
        if (h < 1 || std::size_t(h) > world_.units().size()) return;
        const bool elsewhere = !named_stay && in_wave_.erase(h) > 0;
        if (!wave_can_use(player, std::uint32_t(h - 1))) {
            if (elsewhere) in_wave_.insert(h);
            rt_.log("wave_unit_refused", unit_type(h) + "#" + std::to_string(h) + " p" + std::to_string(player));
            return;
        }
        join_wave(w, h);
        if (gather_call(w, h)) send_to_gathering(w, h);
    };
    for (std::int64_t h : setup.use_units) take(h);
    for (const WaveEscort& e : w.escorts) {
        if (e.type.empty()) take(e.unit);
        else ++w.need[e.type];
    }
    pick_for_wave(w, WaveStage::Sent);
    if (c.i(1) <= 0) pick_for_wave(w, WaveStage::Last);

    int left = 0;
    static const bool gives_up = env_on("OMC_WAVE_POSTS_OLD");
    const bool train = !env_on("OMC_WAVE_TRAIN_OLD") && cat_ && c.i(1) > 0, raises = wave_raises(w);
    for (auto& [type, n] : w.need) {
        if (n > 0 && train) {
            const int queued = !raises ? (wave_makers(world_player(player), type).empty() ? -1 : 0) : train_for_wave(player, type, n, nullptr, late_training_old() ? -1 : std::max<std::int64_t>(0, w.deadline - rt_.vm().now()));
            if (wave_retry_old()) {
                wstats_.wave_missing += std::size_t(std::max(0, n - std::max(queued, 0)));
                n = std::min(n, std::max(queued, 0));
            } else if (queued < 0 && (gives_up || w.gather_early)) {
                wstats_.wave_missing += std::size_t(n);
                rt_.log("wave_missing", type + " p" + std::to_string(player) + " x" + std::to_string(n));
                n = 0;
            }
        } else if (n > 0) {
            wstats_.wave_missing += std::size_t(n);
            rt_.log("wave_missing", type + " p" + std::to_string(player) + " x" + std::to_string(n));
            n = 0;
        }
        left += n;
    }
    rt_.log("wave", "player " + std::to_string(player) + " gathers " + std::to_string(w.units.size()) + " units, trains " +
                        std::to_string(left) + " for up to " + std::to_string(c.i(1)) + " s");
    if (left == 0 && (wave_leave_old() ? !w.gathers || w.gather_early : w.gather_early || c.i(1) <= 0) && !wave_rises(w)) launch_wave(w);
    live_waves_.push_back(std::move(w));
    if (c.b(2)) c.wait_ticks(std::max<std::int64_t>(1, c.i(1) * script::Vm::kTicksPerSecond));
    return Value::of_int(std::int64_t(waves_sent_));
}

static bool wave_takes_busy_old() {
    static const bool old = env_on("OMC_WAVE_TAKES_BUSY_OLD");
    return old;
}

void MissionScript::send_to_gathering(const LiveWave& w, std::int64_t handle) {
    if (!w.gathers) return;
    static const bool stays_down = env_on("OMC_WAVE_BURROWED_OLD");
    if (world_.units()[std::size_t(handle - 1)].burrowed && !stays_down) {
        raise_unit(std::uint32_t(handle - 1));
        return;
    }
    if (!wave_takes_busy_old() && (unit_fights(world_.units()[std::size_t(handle - 1)]) || town_calls_.count(handle))) return;
    static const bool walks = env_on("OMC_WAVE_GATHER_MOVE_OLD");
    wave_order(handle, walks ? sim::OrderType::Move : sim::OrderType::AttackMove, w.gather.first, w.gather.second, false);
}

bool MissionScript::wave_due(const LiveWave& w) {
    static const bool waits_for_all = env_on("OMC_WAVE_ON_TIME_OLD");
    static const bool part_leaves = env_on("OMC_WAVE_PART_OLD");
    const std::int64_t now = rt_.vm().now();
    if (now >= w.deadline) return true;
    if (wave_leave_old() || w.gather_early) {
        if (wave_gathered(w)) return true;
        if (wave_leave_old()) return false;
    }
    if (wave_is_hit(w)) return true;
    return wave_leaves_now(w) && (part_leaves || wave_gathered(w) || (!waits_for_all && !wave_grows(w)));
}

bool MissionScript::next_wave_goal(LiveWave& w) {
    w.goal = std::uint8_t(WaveGoal::Unit);
    w.goal_unit = 0;
    Spot centre = w.gather;
    if (!centre_of(world_, w.units, centre) && (w.sent || !w.gathers || env_on("OMC_WAVE_RAISE_AT_ONCE_OLD"))) return false;
    const auto wanted = [&](int p) {
        if (p <= 0 || p == w.player || world_.are_allied(world_player(p), world_player(w.player))) return false;
        return w.target_players.empty() || std::find(w.target_players.begin(), w.target_players.end(), p) != w.target_players.end();
    };
    bool structure = false;
    std::int64_t best = 0;
    for (std::uint32_t i = 0; i < world_.units().size(); ++i) {
        const sim::Unit& u = world_.units()[i];
        if (!u.alive || u.hidden || u.loaded || world_.out_of_weapons(u) || !wanted(script_player(u.player))) continue;
        const bool building = (u.attributes & sim::kAttrStructure) != 0;
        if (structure && !building) continue;
        const std::int64_t d = raw_dist2(u, centre);
        if (w.goal_unit != 0 && building == structure && d >= best) continue;
        structure = building;
        best = d;
        w.goal_unit = unit_handle(i);
        w.tx = u.x;
        w.ty = u.y;
    }
    return w.goal_unit != 0;
}

void MissionScript::renew_wave_goal(LiveWave& w) {
    if (w.goal == std::uint8_t(WaveGoal::Hunt)) {
        hunt_group(w);
    } else if (w.goal == std::uint8_t(WaveGoal::Group)) {
        Spot centre;
        if (centre_of(world_, w.group, centre)) {
            std::tie(w.tx, w.ty) = centre;
            return;
        }
        w.group.clear();
        next_wave_goal(w);
    } else if (w.goal == std::uint8_t(WaveGoal::Unit)) {
        const sim::Unit* t = unit(w.goal_unit);
        if (t && t->alive) {
            w.tx = t->x;
            w.ty = t->y;
        } else {
            next_wave_goal(w);
        }
    } else if (w.goal == std::uint8_t(WaveGoal::Point)) {
        const Spot at{w.tx, w.ty};
        if (std::any_of(w.units.begin(), w.units.end(), [&](std::int64_t h) {
                const sim::Unit& u = world_.units()[std::size_t(h - 1)];
                return rests_at(u, at) && !unit_fights(u);
            }))
            next_wave_goal(w);
    }
}

bool MissionScript::wave_rises(const LiveWave& w) {
    static const bool stays_down = env_on("OMC_WAVE_BURROWED_OLD");
    if (stays_down || rt_.vm().now() >= w.deadline + kRiseTicks) return false;
    bool rises = false;
    for (std::int64_t h : w.units) {
        const sim::Unit& u = world_.units()[std::size_t(h - 1)];
        if (u.alive && u.burrowed && !u.hidden && !u.loaded && raise_unit(std::uint32_t(h - 1))) rises = true;
    }
    return rises;
}

void MissionScript::launch_wave(LiveWave& w) {
    prune_wave(w);
    w.sent = true;
    if (escort_over(w)) return;
    w.need.clear();
    for (WaveEscort& e : w.escorts) {
        if (e.type.empty()) continue;
        for (const auto& [h, type] : w.picked)
            if (type == e.type && std::none_of(w.escorts.begin(), w.escorts.end(), [h = h](const WaveEscort& o) { return o.unit == h; })) e.unit = h;
    }
    w.picked.clear();
    renew_wave_goal(w);
    const bool goal = w.goal == std::uint8_t(WaveGoal::Point) || w.goal == std::uint8_t(WaveGoal::Group) ||
                      w.goal == std::uint8_t(WaveGoal::Hunt) || (w.goal == std::uint8_t(WaveGoal::Unit) && w.goal_unit != 0);
    Wave sent;
    sent.player = w.player;
    sent.units = w.units;
    sent.has_target = goal;
    sent.tx = goal ? w.tx.to_double() : 0.0;
    sent.ty = goal ? w.ty.to_double() : 0.0;
    sent.tick = rt_.vm().now();
    std::vector<std::pair<double, double>> legs;
    for (const Spot& p : w.legs) legs.push_back({p.first.to_double(), p.second.to_double()});
    if (goal) legs.push_back({sent.tx, sent.ty});
    rt_.log("wave", "player " + std::to_string(w.player) + " units " + std::to_string(w.units.size()) + (goal ? " target" : " no target") +
                        " after gathering");
    dispatch_wave(std::move(sent), legs, &w);
    if (goal)
        for (std::int64_t h : w.units) w.sent_to[h] = {w.tx, w.ty};
    step_escorts(w, true);
}

void MissionScript::step_escorts(LiveWave& w, bool leaving) {
    static const bool script_orders_lost = env_on("OMC_WAVE_ESCORT_ORDERS_OLD");
    w.escorts.erase(std::remove_if(w.escorts.begin(), w.escorts.end(),
                                   [&](const WaveEscort& e) {
                                       return !unit(e.followed) || !in_live_wave(w, e.unit);
                                   }),
                    w.escorts.end());
    for (const WaveEscort& e : w.escorts) {
        const sim::Unit& f = *unit(e.followed);
        const sim::Unit& u = *unit(e.unit);
        if (!f.alive) continue;
        const Spot at = escort_place(f, e.offset, e.angle);
        const bool under_way = u.orders.size() == 1 && u.orders.front().type == sim::OrderType::AttackMove &&
                               u.orders.front().tx == at.first && u.orders.front().ty == at.second;
        if (unit_fights(u) || under_way || rests_at(u, at)) continue;
        const auto known = w.sent_to.find(e.unit);
        const bool own = u.orders.empty() || (known != w.sent_to.end() && u.orders.size() == 1 && u.orders.front().type == sim::OrderType::AttackMove &&
                                              known->second == Spot{u.orders.front().tx, u.orders.front().ty});
        if (!script_orders_lost && !leaving && !own) continue;
        if (wave_order(e.unit, sim::OrderType::AttackMove, at.first, at.second, false) && !script_orders_lost) w.sent_to[e.unit] = at;
    }
}

void MissionScript::step_sent_wave(LiveWave& w) {
    if (escort_over(w)) return;
    static const bool dead_target_kept = env_on("OMC_WAVE_DEAD_TARGET_OLD");
    static const bool last_goal_compared = env_on("OMC_WAVE_SENT_POINT_OLD");
    const Spot last_goal{w.tx, w.ty};
    static const bool new_target_ignored = env_on("OMC_WAVE_NEW_TARGET_OLD");
    static const bool dead_group_kept = env_on("OMC_WAVE_DEAD_GROUP_OLD");
    const std::int64_t target = w.goal == std::uint8_t(WaveGoal::Unit) ? w.goal_unit : 0;
    const bool had_group = !dead_group_kept && w.goal == std::uint8_t(WaveGoal::Group);
    const bool aimless = !new_target_ignored && w.goal == std::uint8_t(WaveGoal::Unit) && w.goal_unit == 0;
    renew_wave_goal(w);
    const bool group_gone = had_group && w.goal == std::uint8_t(WaveGoal::Unit);
    const bool turns = (group_gone || aimless || (!dead_target_kept && target != 0)) && w.goal_unit != 0 && w.goal_unit != target;
    step_escorts(w);
    const Spot goal{w.tx, w.ty};
    const bool follows = w.goal == std::uint8_t(WaveGoal::Group) || w.goal == std::uint8_t(WaveGoal::Hunt);
    for (std::int64_t h : w.units) {
        if (std::any_of(w.escorts.begin(), w.escorts.end(), [&](const WaveEscort& e) { return e.unit == h && unit(e.followed)->alive; })) continue;
        const sim::Unit& u = world_.units()[std::size_t(h - 1)];
        const auto known = w.sent_to.find(h);
        const Spot before = last_goal_compared || known == w.sent_to.end() ? last_goal : known->second;
        if (turns && !u.orders.empty()) {
            sim::Order& last = world_.unit(std::uint32_t(h - 1)).orders.back();
            if (last.type == sim::OrderType::AttackMove && last.tx == before.first && last.ty == before.second) {
                std::tie(last.tx, last.ty) = goal;
                w.sent_to[h] = goal;
            }
        }
        if (unit_fights(u)) continue;
        if (w.goal == std::uint8_t(WaveGoal::Patrol)) {
            if (!u.orders.empty()) continue;
            for (std::size_t k = 0; k < w.legs.size(); ++k)
                wave_order(h, sim::OrderType::AttackMove, w.legs[k].first, w.legs[k].second, k > 0);
            continue;
        }
        if (w.goal == std::uint8_t(WaveGoal::None) || (w.goal == std::uint8_t(WaveGoal::Unit) && w.goal_unit == 0)) continue;
        const bool behind = follows && before != goal && u.orders.size() == 1 && u.orders.front().type == sim::OrderType::AttackMove &&
                            u.orders.front().tx == before.first && u.orders.front().ty == before.second;
        if (!behind && (!u.orders.empty() || (follows && rests_at(u, goal)))) continue;
        if (wave_order(h, sim::OrderType::AttackMove, goal.first, goal.second, false)) w.sent_to[h] = goal;
    }
}

void MissionScript::step_live_waves() {
    const std::int64_t now = rt_.vm().now();
    for (std::size_t k = 0; k < live_waves_.size();) {
        LiveWave& w = live_waves_[k];
        prune_wave(w);
        if (!w.sent) {
            pick_for_wave(w, WaveStage::Waiting);
            if (now % script::Vm::kTicksPerSecond == 0) keep_gathering(w);
            const bool due = wave_due(w);
            if (due) fill_wave(w);
            if (due && !wave_rises(w)) {
                for (const auto& [type, n] : w.need) wstats_.wave_missing += std::size_t(n);
                launch_wave(w);
            }
        } else if (now % script::Vm::kTicksPerSecond == 0 && !w.units.empty()) {
            step_sent_wave(w);
        }
        if (w.sent && wave_over(w)) {
            for (std::int64_t h : w.units) in_wave_.erase(h);
            w.units.clear();
        }
        if (w.sent && w.units.empty()) live_waves_.erase(live_waves_.begin() + std::ptrdiff_t(k));
        else ++k;
    }
}

}
