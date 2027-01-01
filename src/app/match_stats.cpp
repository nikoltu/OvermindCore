#include "omc/app/match_stats.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <tuple>

#include "omc/app/match_rules.hpp"
#include "omc/sim/weapon.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

using sim::Fixed;

namespace {

constexpr double kTicksPerMinute = 60.0 * sim::World::kTicksPerSecond;

std::int32_t clamp32(std::int64_t v) {
    return std::int32_t(std::clamp<std::int64_t>(v, 0, std::numeric_limits<std::int32_t>::max()));
}

bool is_structure(const sim::Unit& u) {
    return (u.attributes & sim::kAttrStructure) != 0 || (u.attributes == 0 && u.speed.raw() == 0);
}

StatKind kind_of(const sim::Unit& u) { return is_structure(u) ? StatKind::Structure : StatKind::Unit; }

std::int32_t halves(Fixed f) { return (f * Fixed::from_int(2)).round(); }

std::int64_t cost(const sim::Unit& u) { return std::int64_t(u.cost_minerals) + u.cost_gas; }

bool counts_as_loss(const sim::Unit& u) { return cost(u) > 0 || u.supply_uses.raw() > 0; }

}

const StatInfo& stat_line_info(StatLine line) {
    static const StatInfo kLines[int(StatLine::Count)] = {{"army", "Army value"},
                                                          {"minerals", "Minerals collected"},
                                                          {"vespene", "Vespene collected"},
                                                          {"mineral_rate", "Mineral income per minute"},
                                                          {"vespene_rate", "Vespene income per minute"},
                                                          {"unspent_minerals", "Unspent minerals"},
                                                          {"unspent_vespene", "Unspent vespene"},
                                                          {"supply", "Supply used"},
                                                          {"supply_limit", "Supply limit"},
                                                          {"workers", "Workers"},
                                                          {"action_rate", "Actions per minute"}};
    return kLines[std::clamp(int(line), 0, int(StatLine::Count) - 1)];
}

std::string stat_number(double v) {
    std::string digits = std::to_string((long long)std::llround(std::fabs(v)));
    for (int at = int(digits.size()) - 3; at > 0; at -= 3) digits.insert(std::size_t(at), ",");
    return std::llround(v) < 0 ? "-" + digits : digits;
}

std::size_t StatLog::points() const {
    std::size_t n = 0;
    for (const StatPlayer& p : players) n = std::max(n, p.points.size());
    return n;
}

double StatLog::value(int player, StatLine line, std::size_t i) const {
    if (player < 0 || std::size_t(player) >= players.size() || i >= players[std::size_t(player)].points.size()) return 0.0;
    const std::vector<StatPoint>& all = players[std::size_t(player)].points;
    const StatPoint& p = all[i];
    const std::size_t back = std::min(i, std::size_t(std::max(1, int(kTicksPerMinute) / stride)));
    const StatPoint& was = all[i - back];
    const auto rate = [&](std::int32_t now, std::int32_t before) {
        return back == 0 ? 0.0 : double(now - before) * kTicksPerMinute / double(int(back) * stride);
    };
    switch (line) {
        case StatLine::Army: return p.army;
        case StatLine::Minerals: return p.mined;
        case StatLine::Vespene: return p.gas;
        case StatLine::MineralRate: return rate(p.mined, was.mined);
        case StatLine::VespeneRate: return rate(p.gas, was.gas);
        case StatLine::UnspentMinerals: return p.bank_minerals;
        case StatLine::UnspentVespene: return p.bank_gas;
        case StatLine::SupplyUsed: return p.used * 0.5;
        case StatLine::SupplyLimit: return p.limit * 0.5;
        case StatLine::Workers: return p.workers;
        case StatLine::ActionRate: return rate(p.actions, was.actions);
        case StatLine::Count: break;
    }
    return 0.0;
}

double StatLog::value_at(int player, StatLine line, double tick) const {
    const std::size_t n = player >= 0 && std::size_t(player) < players.size() ? players[std::size_t(player)].points.size() : 0;
    if (n == 0) return 0.0;
    const double at = std::clamp(tick / double(stride), 0.0, double(n - 1));
    const std::size_t i = std::min(std::size_t(at), n - 1), j = std::min(i + 1, n - 1);
    const double a = value(player, line, i), b = value(player, line, j);
    return a + (b - a) * (at - double(i));
}

double StatLog::total(int player, StatTotal t) const {
    if (player < 0 || std::size_t(player) >= players.size()) return 0.0;
    const StatTotals& s = players[std::size_t(player)].totals;
    const double beats = std::max(1, s.beats);
    switch (t) {
        case StatTotal::AverageUnspentMinerals: return double(s.unspent_minerals) / beats;
        case StatTotal::AverageUnspentVespene: return double(s.unspent_gas) / beats;
        case StatTotal::SupplyCapped: return 100.0 * s.capped / beats;
        case StatTotal::WorkersTrained: return s.workers_trained;
        case StatTotal::HighestArmy: return s.army_peak;
        case StatTotal::UnitsTrained: return s.units_trained;
        case StatTotal::UnitsKilled: return s.units_killed;
        case StatTotal::UnitsLost: return s.units_lost;
        case StatTotal::StructuresBuilt: return s.built;
        case StatTotal::StructuresRazed: return s.razed;
        case StatTotal::StructuresLost: return s.structures_lost;
        case StatTotal::MineralsCollected: return double(s.mined);
        case StatTotal::VespeneCollected: return double(s.gas);
        case StatTotal::MineralsLost: return double(s.lost_minerals);
        case StatTotal::VespeneLost: return double(s.lost_gas);
        case StatTotal::Actions: return s.actions;
        case StatTotal::ActionsPerMinute: return s.active_ticks > 0 ? s.actions * kTicksPerMinute / s.active_ticks : 0.0;
        case StatTotal::Count: break;
    }
    return 0.0;
}

std::vector<int> StatLog::shown_players() const {
    std::vector<int> out;
    for (std::size_t p = 0; p < players.size(); ++p)
        if (players[p].seen) out.push_back(int(p));
    return out;
}

std::uint64_t StatLog::digest() const {
    std::uint64_t h = 14695981039346656037ull;
    const auto put = [&h](std::int64_t v) {
        for (int i = 0; i < 8; ++i) h = (h ^ ((std::uint64_t(v) >> (8 * i)) & 0xffu)) * 1099511628211ull;
    };
    put(ticks);
    put(stride);
    for (const std::string& n : names) {
        for (const char c : n) put(static_cast<unsigned char>(c));
        put(-1);
    }
    for (const StatPlayer& p : players) {
        put(p.seen);
        put(p.out);
        put(p.items_dropped);
        for (const StatPoint& q : p.points)
            for (const std::int32_t v : {q.army, q.mined, q.gas, q.bank_minerals, q.bank_gas, q.used, q.limit, q.workers, q.actions}) put(v);
        for (const StatItem& i : p.items)
            for (const std::int32_t v : {i.start, i.end, i.used, i.limit, std::int32_t(i.name), std::int32_t(i.count), std::int32_t(i.kind), std::int32_t(i.state)}) put(v);
        const StatTotals& t = p.totals;
        for (const std::int64_t v : {t.mined, t.gas, t.lost_minerals, t.lost_gas, t.unspent_minerals, t.unspent_gas}) put(v);
        for (const std::int32_t v : {t.beats, t.capped, t.active_ticks, t.workers_trained, t.units_trained, t.units_killed, t.units_lost, t.built, t.razed,
                                     t.structures_lost, t.army_peak, t.actions})
            put(v);
    }
    return h;
}

StatPlayer* StatRecorder::slot(std::int32_t player) {
    if (player < 0 || player >= StatLog::kMaxPlayers) return nullptr;
    if (std::size_t(player) >= log_.players.size()) log_.players.resize(std::size_t(player) + 1);
    return &log_.players[std::size_t(player)];
}

std::uint16_t StatRecorder::name_of(const std::string& id) {
    const auto it = name_index_.find(id);
    if (it != name_index_.end()) return it->second;
    if (log_.names.size() >= 65535) return 0;
    const std::uint16_t n = std::uint16_t(log_.names.size());
    log_.names.push_back(id);
    name_index_.emplace(id, n);
    return n;
}

void StatRecorder::on_income(std::int32_t player, std::int32_t minerals, std::int32_t gas) {
    StatPlayer* p = slot(player);
    if (!p) return;
    p->totals.mined += std::max(0, minerals);
    p->totals.gas += std::max(0, gas);
}

void StatRecorder::on_kill(std::uint32_t victim, std::uint32_t killer) { kills_.emplace_back(victim, killer); }

void StatRecorder::on_salvage(std::uint32_t id) {
    if (id < shadow_.size()) shadow_[id].salvaged = true;
}

void StatRecorder::on_train(Step step, std::uint32_t key, const sim::Unit& proto, std::int32_t count) {
    events_.push_back({step, proto.player, key, name_of(proto.catalog_id), std::max(1, count), kind_of(proto), proto.is_worker});
}

void StatRecorder::on_research(Step step, std::int32_t player, const std::string& id) {
    events_.push_back({step, player, sim::kNoTarget, name_of(id), 1, StatKind::Upgrade, false});
}

std::pair<std::int32_t, std::int32_t> StatRecorder::supply(const sim::World& w, std::int32_t player) {
    const std::size_t p = std::size_t(player);
    if (supply_tick_[p] != tick_ + 1) {
        supply_tick_[p] = tick_ + 1;
        supply_[p] = {halves(w.supply_used(player)), halves(w.supply_max(player))};
    }
    return supply_[p];
}

void StatRecorder::open(const sim::World& w, std::int32_t player, std::uint32_t key, std::uint16_t name, StatKind kind, int count) {
    StatPlayer* p = slot(player);
    if (!p) return;
    if (p->items.size() >= StatLog::kMaxItems) {
        ++p->items_dropped;
        return;
    }
    StatItem i;
    i.start = tick_;
    std::tie(i.used, i.limit) = supply(w, player);
    i.name = name;
    i.count = std::uint16_t(std::min(count, 65535));
    i.kind = kind;
    open_[std::size_t(player)].push_back({key, std::uint32_t(p->items.size()), name});
    p->items.push_back(i);
}

void StatRecorder::close(std::int32_t player, std::uint32_t key, std::uint16_t name, StatState state, bool newest) {
    if (!slot(player)) return;
    std::vector<Open>& all = open_[std::size_t(player)];
    const auto same = [&](const Open& o) { return o.key == key && o.name == name; };
    auto it = std::find_if(all.begin(), all.end(), same);
    if (it == all.end()) return;
    if (newest) it = std::find_if(all.rbegin(), all.rend(), same).base() - 1;
    StatItem& i = log_.players[std::size_t(player)].items[it->item];
    i.end = tick_;
    i.state = state;
    all.erase(it);
}

void StatRecorder::admit(const sim::World& w, std::uint32_t id) {
    const sim::Unit& u = w.units()[id];
    Shadow& s = shadow_[id];
    s = Shadow{};
    if (!u.alive || u.player < 0 || u.player >= StatLog::kMaxPlayers) return;
    s.player = std::int8_t(u.player);
    s.kind = kind_of(u);
    s.live = true;
    s.name = name_of(u.catalog_id);
    live_.push_back(id);
    StatPlayer* p = slot(u.player);
    p->seen = true;
    if (!primed_ || !u.constructing) return;
    s.building = true;
    open(w, u.player, id, s.name, s.kind, 1);
}

void StatRecorder::apply_events(const sim::World& w) {
    for (const Event& e : events_) {
        StatPlayer* p = slot(e.player);
        if (!p) continue;
        if (e.step == Step::Start) {
            open(w, e.player, e.key, e.name, e.kind, e.count);
            continue;
        }
        close(e.player, e.key, e.name, e.step == Step::Finish ? StatState::Finished : StatState::Cancelled, e.step == Step::Cancel);
        if (e.step != Step::Finish) continue;
        if (e.kind == StatKind::Unit) p->totals.units_trained += e.count;
        if (e.kind == StatKind::Structure) p->totals.built += e.count;
        if (e.worker) p->totals.workers_trained += e.count;
    }
    events_.clear();
}

void StatRecorder::note_death(const sim::World& w, const sim::Unit& u, const Shadow& s) {
    const bool in_wreck = u.loaded && u.transport_id < w.units().size() && !w.units()[u.transport_id].alive;
    const bool lost = !s.salvaged && (u.hp.raw() <= 0 || in_wreck);
    const std::int32_t owner = s.player;
    if (s.building || s.morphing) {
        std::vector<Open>& all = open_[std::size_t(owner)];
        for (std::size_t k = 0; k < all.size();) {
            if (all[k].key == u.id && (s.morphing || all[k].name == s.name)) {
                StatItem& i = log_.players[std::size_t(owner)].items[all[k].item];
                i.end = tick_;
                i.state = lost ? StatState::Lost : StatState::Cancelled;
                all.erase(all.begin() + std::ptrdiff_t(k));
            } else ++k;
        }
    }
    if (!lost || !counts_as_loss(u)) return;
    StatTotals& t = log_.players[std::size_t(owner)].totals;
    ++(s.kind == StatKind::Structure ? t.structures_lost : t.units_lost);
    t.lost_minerals += std::max(0, u.cost_minerals);
    t.lost_gas += std::max(0, u.cost_gas);
    const std::uint32_t cause = in_wreck ? u.transport_id : u.id;
    for (const auto& [victim, killer] : kills_) {
        if (victim != cause || killer >= w.units().size()) continue;
        const std::int32_t by = w.units()[killer].player;
        StatPlayer* k = by == owner || w.are_allied(by, owner) ? nullptr : slot(by);
        if (k) ++(s.kind == StatKind::Structure ? k->totals.razed : k->totals.units_killed);
        break;
    }
}

void StatRecorder::walk(const sim::World& w, bool beat) {
    const std::vector<sim::Unit>& units = w.units();
    if (beat) {
        now_ = {};
        used_ = {};
        provided_ = {};
    }
    std::size_t keep = 0;
    for (std::size_t k = 0; k < live_.size(); ++k) {
        const std::uint32_t id = live_[k];
        const sim::Unit& u = units[id];
        Shadow& s = shadow_[id];
        if (!u.alive) {
            note_death(w, u, s);
            s = Shadow{};
            continue;
        }
        live_[keep++] = id;
        if (u.player != s.player) {
            if (u.player < 0 || u.player >= StatLog::kMaxPlayers) {
                --keep;
                s = Shadow{};
                continue;
            }
            s.player = std::int8_t(u.player);
            slot(u.player)->seen = true;
        }
        if (s.building && !u.constructing) {
            s.building = false;
            close(s.player, id, s.name, StatState::Finished, false);
            StatTotals& t = log_.players[std::size_t(s.player)].totals;
            ++(s.kind == StatKind::Structure ? t.built : t.units_trained);
            if (u.is_worker) ++t.workers_trained;
        }
        if (u.morph_proto >= 0 && !s.morphing) {
            const sim::Unit* to = w.spawn_proto(u.morph_proto);
            s.morphing = true;
            if (to && cost(*to) > cost(u)) open(w, s.player, id, name_of(to->catalog_id), kind_of(*to), 1);
        } else if ((s.morphing && u.morph_proto < 0) || (beat && log_.names[s.name] != u.catalog_id)) {
            s.name = name_of(u.catalog_id);
            s.kind = kind_of(u);
            if (s.morphing) {
                std::vector<Open>& all = open_[std::size_t(s.player)];
                const auto it = std::find_if(all.begin(), all.end(), [id](const Open& o) { return o.key == id; });
                if (it != all.end()) close(s.player, id, it->name, it->name == s.name ? StatState::Finished : StatState::Cancelled, false);
            }
            s.morphing = u.morph_proto >= 0;
        }
        if (!beat) continue;
        const std::size_t p = std::size_t(s.player);
        used_[p] = used_[p] + u.supply_counted();
        if (u.constructing) continue;
        provided_[p] = provided_[p] + u.supply_provides;
        if (u.is_worker) ++now_[p].workers;
        else if (s.kind == StatKind::Unit) now_[p].army = clamp32(std::int64_t(now_[p].army) + cost(u));
    }
    live_.resize(keep);
}

void StatRecorder::add_points() {
    for (std::size_t p = 0; p < log_.players.size(); ++p) {
        log_.players[p].points.resize(std::size_t(tick_ / log_.stride));
        log_.players[p].points.push_back(now_[p]);
    }
    if (log_.points() < StatLog::kMaxPoints) return;
    for (StatPlayer& p : log_.players) {
        std::size_t n = 0;
        for (std::size_t i = 0; i < p.points.size(); i += 2) p.points[n++] = p.points[i];
        p.points.resize(n);
    }
    log_.stride *= 2;
}

void StatRecorder::end_beat(const sim::World& w) {
    for (std::size_t p = 0; p < log_.players.size(); ++p) {
        StatPlayer& s = log_.players[p];
        const std::int32_t id = std::int32_t(p);
        const sim::Player& bank = w.player(id);
        const Fixed ceiling = w.supply_ceiling(id);
        const Fixed used = used_[p] + w.supply_reserved(id), limit = provided_[p] > ceiling ? ceiling : provided_[p];
        StatPoint& n = now_[p];
        n.mined = clamp32(s.totals.mined);
        n.gas = clamp32(s.totals.gas);
        n.bank_minerals = bank.minerals;
        n.bank_gas = bank.gas;
        n.used = halves(used);
        n.limit = halves(limit);
        n.actions = s.totals.actions;
        s.totals.army_peak = std::max(s.totals.army_peak, n.army);
        if (bank.defeated) s.out = true;
        if (s.out || !s.seen || tick_ <= 0) continue;
        ++s.totals.beats;
        s.totals.active_ticks = tick_;
        s.totals.unspent_minerals += std::max(0, bank.minerals);
        s.totals.unspent_gas += std::max(0, bank.gas);
        if (limit.raw() > 0 && used >= limit && limit < ceiling) ++s.totals.capped;
    }
}

void StatRecorder::observe(const sim::World& w) {
    const bool first = !primed_;
    const bool same = !first && w.tick() == tick_;
    tick_ = w.tick();
    log_.ticks = tick_;
    const std::size_t known = shadow_.size(), count = w.units().size();
    shadow_.resize(count);
    const bool beat = first || (!same && tick_ % StatLog::kBeatTicks == 0);
    if (beat && tick_ % StatLog::kPointTicks == 0) {
        bool back = false;
        for (std::uint32_t id = 0; id < known; ++id)
            if (!shadow_[id].live && w.units()[id].alive && w.units()[id].player >= 0) {
                admit(w, id);
                back = true;
            }
        if (back) std::sort(live_.begin(), live_.end());
    }
    for (std::size_t id = known; id < count; ++id) admit(w, std::uint32_t(id));
    primed_ = true;
    apply_events(w);
    walk(w, beat);
    kills_.clear();
    if (!beat) return;
    end_beat(w);
    if (first || tick_ % log_.stride == 0) add_points();
}

bool StatRecorder::ActionKey::operator==(const ActionKey& o) const {
    return player == o.player && kind == o.kind && type == o.type && target == o.target && queued == o.queued && word == o.word;
}

void StatRecorder::observe_orders(const sim::World& w, const std::vector<TimedOrder>& orders, std::size_t upto) {
    upto = std::min(upto, orders.size());
    for (; order_cursor_ < upto; ++order_cursor_) {
        const TimedOrder& t = orders[order_cursor_];
        if (t.phase != ReplayPhase::Input || t.scripted || t.trigger_order || t.is_note() || PlayerRules::is_rule(t)) continue;
        if (!t.is_action && !t.is_command && !t.is_stop && !t.player_order) continue;
        ActionKey key;
        key.player = t.player;
        if (key.player < 0 && t.unit_id < w.units().size()) key.player = w.units()[t.unit_id].player;
        std::uint32_t unit = t.unit_id;
        if (t.is_action) {
            key.kind = 1;
            key.type = int(t.action.kind);
            key.target = t.action.target;
            key.word = t.action.abil + '\x1f' + t.action.arg;
        } else if (t.is_command) {
            key.kind = 2;
            key.type = int(t.command.kind);
            key.word = t.command.proto.catalog_id;
        } else if (t.is_stop) {
            key.kind = 3;
        } else {
            key.kind = 4;
            key.type = int(t.order.type);
            key.target = t.order.target;
            key.queued = t.queued;
            key.word = t.cast_abil;
        }
        StatPlayer* p = slot(key.player);
        if (!p) continue;
        if (t.tick != action_tick_) {
            action_tick_ = t.tick;
            action_groups_.clear();
        }
        auto g = std::find_if(action_groups_.begin(), action_groups_.end(), [&](const ActionGroup& a) { return a.key == key; });
        if (g != action_groups_.end() && std::find(g->units.begin(), g->units.end(), unit) == g->units.end()) {
            g->units.push_back(unit);
            continue;
        }
        ++p->totals.actions;
        if (g != action_groups_.end()) g->units.assign(1, unit);
        else action_groups_.push_back({std::move(key), {unit}});
    }
}

}
