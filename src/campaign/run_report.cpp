#include "omc/campaign/run_report.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>

#include "omc/campaign/mission_script.hpp"
#include "omc/platform/file.hpp"
#include "omc/sim/script_access.hpp"
#include "omc/sim/weapon.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

namespace {

constexpr double kBase = 25.0, kGoal = 10.0, kBeside = 6.0;
constexpr int kPlayer = 1, kSides = 16;
constexpr std::int64_t kSecond = script::Vm::kTicksPerSecond, kStill = 10 * kSecond;
constexpr double kStep = 2.0, kShort = 3.0;
const std::string kCutOff = " cut_off";

std::string number(double v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.2f", v);
    return text;
}

std::string word(std::string s) {
    for (char& c : s)
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '=' || c == ',') c = '_';
    return s.empty() ? "-" : s;
}

std::string field(const char* name, const std::string& v) { return std::string(" ") + name + "=" + word(v); }
std::string field(const char* name, std::int64_t v) { return std::string(" ") + name + "=" + std::to_string(v); }
std::string field(const char* name, double v) { return std::string(" ") + name + "=" + number(v); }

std::string list(const char* name, const std::map<std::string, int>& counts) {
    std::string out;
    for (const auto& [type, n] : counts)
        if (n > 0) out += (out.empty() ? "" : ",") + word(type) + ":" + std::to_string(n);
    return std::string(" ") + name + "=" + (out.empty() ? "-" : out);
}

int total(const std::map<std::string, int>& counts) {
    int n = 0;
    for (const auto& entry : counts) n += entry.second;
    return n;
}

std::string place(const sim::Unit& u) { return field("x", u.x.to_double()) + field("y", u.y.to_double()); }
bool building(const sim::Unit& u) { return (u.attributes & sim::kAttrStructure) != 0; }
bool armed(const sim::Unit& u) { return u.wpn_damage.raw() > 0 || u.wpn2_damage.raw() > 0; }

std::weak_ptr<RunReport>& running() {
    static std::weak_ptr<RunReport> last;
    return last;
}

}

std::shared_ptr<RunReport> RunReport::open(sim::World& world) {
    const char* path = std::getenv("OMC_RUN_REPORT");
    if (!path || !*path) return nullptr;
    static std::set<std::string> begun;
    if (begun.insert(path).second) std::ofstream(platform::u8path(path), std::ios::binary | std::ios::trunc);
    sim::ScriptAccess::set_shot_tap(world, true);
    std::shared_ptr<RunReport> made(new RunReport(world, path));
    running() = made;
    return made;
}

RunReport::~RunReport() { flush(); }

void RunReport::say(const std::string& rest) {
    if (const std::shared_ptr<RunReport> live = running().lock()) live->line("plan", " " + rest);
}

void RunReport::flush() {
    if (text_.empty()) return;
    std::ofstream out(platform::u8path(path_), std::ios::binary | std::ios::app);
    out << text_;
    text_.clear();
}

void RunReport::line(const std::string& fact, const std::string& rest) {
    text_ += "time=" + number(double(now_) / double(kSecond)) + " fact=" + fact + rest + "\n";
}

double RunReport::from_start(const sim::Unit& u) const { return std::hypot(u.x.to_double() - start_x_, u.y.to_double() - start_y_); }

std::uint32_t RunReport::holder_of(std::uint32_t passenger) const {
    const auto& units = world_.units();
    if (passenger >= units.size() || !units[passenger].loaded) return sim::kNoTarget;
    const std::uint32_t at = units[passenger].transport_id;
    return at < units.size() && units[at].attack_relay ? at : sim::kNoTarget;
}

RunReport::Counts RunReport::kinds(const std::vector<std::int64_t>& units) const {
    Counts out;
    for (const std::int64_t h : units)
        if (h >= 1 && std::size_t(h) <= world_.units().size() && world_.units()[std::size_t(h - 1)].alive) ++out[world_.units()[std::size_t(h - 1)].catalog_id];
    return out;
}

void RunReport::hit(const std::vector<sim::TapDamage>& damages) {
    for (const sim::TapDamage& d : damages) {
        if (d.amount.raw() <= 0) continue;
        fought_[d.attacker] = fought_[d.target] = now_;
        if (const std::uint32_t at = holder_of(d.attacker); at != sim::kNoTarget) {
            ++holders_[at].hits;
            holders_[at].damage += d.amount.to_double();
        }
        if (d.target < world_.units().size()) hurt_since_.try_emplace(d.target, -1);
    }
}

void RunReport::died(const std::vector<sim::TapDeath>& deaths) {
    for (const sim::TapDeath& d : deaths) {
        if (const std::uint32_t at = holder_of(d.killer); at != sim::kNoTarget) ++holders_[at].kills;
        killers_.push_back({d.victim, d.killer});
        killer_players_[d.victim] = d.player;
    }
}

void RunReport::made(const std::vector<sim::TapCreated>& creations) {
    for (const sim::TapCreated& t : creations) {
        if (t.unit >= world_.units().size() || t.creator >= world_.units().size()) continue;
        ++makers_[t.creator].made[world_.units()[t.unit].catalog_id];
        with_maker_.insert(t.unit);
    }
}

void RunReport::begin(MissionScript& script) {
    begun_ = true;
    mission_ = script.natives_.mission;
    has_start_ = script.start_location(kPlayer, start_x_, start_y_);
    known_ = world_.units().size();
    alive_.resize(known_, 0);
    for (std::size_t i = 0; i < known_; ++i) alive_[i] = world_.units()[i].alive;
    line("run", field("mission", mission_) + field("difficulty", std::int64_t(script.difficulty())) +
                    (has_start_ ? field("start_x", start_x_) + field("start_y", start_y_) : std::string(" start_x=- start_y=-")));
}

void RunReport::watch_upgrades(MissionScript& script) {
    for (int p = 0; p < kSides; ++p) {
        const std::int32_t side = script.world_player(p);
        if (side < 0) continue;
        const std::vector<std::string>& all = world_.researched(side);
        std::size_t& seen = upgrades_[p];
        if (all.size() < seen) seen = 0;
        for (; seen < all.size(); ++seen) line("upgrade", field("player", std::int64_t(p)) + field("name", all[seen]));
    }
}

void RunReport::watch_waves(MissionScript& script) {
    std::set<std::int64_t> live;
    for (const MissionScript::LiveWave& w : script.live_waves_) {
        live.insert(w.id);
        WaveSeen& seen = waves_[w.id];
        seen.player = w.player;
        if (!w.sent) {
            Counts planned = kinds(w.units);
            for (const auto& [type, n] : w.need) planned[type] += n;
            seen.planned = std::move(planned);
        } else if (!seen.sent) {
            const Counts now = kinds(w.units);
            if (seen.planned.empty()) seen.planned = now;
            seen.sent = true;
            seen.sent_at = now_;
            const bool goal = w.goal != std::uint8_t(MissionScript::WaveGoal::None);
            line("wave_sent", field("wave", w.id) + field("player", std::int64_t(w.player)) + field("units", std::int64_t(total(now))) +
                                  field("planned", std::int64_t(total(seen.planned))) + list("kinds", now) + list("planned_kinds", seen.planned) +
                                  (goal ? field("goal_x", w.tx.to_double()) + field("goal_y", w.ty.to_double()) : std::string(" goal_x=- goal_y=-")));
        }
        seen.units = w.units;
        if (!seen.sent || now_ % kSecond != 0) continue;
        watch_standing(script, w.id, w.units, w.goal == std::uint8_t(MissionScript::WaveGoal::Unit) ? w.goal_unit : 0,
                       w.goal != std::uint8_t(MissionScript::WaveGoal::None), w.tx.to_double(), w.ty.to_double());
        if (seen.arrived) continue;
        for (const std::int64_t h : w.units) {
            const sim::Unit& u = world_.units()[std::size_t(h - 1)];
            if (!u.alive) continue;
            const bool base = has_start_ && from_start(u) <= kBase;
            const bool goal = w.goal != std::uint8_t(MissionScript::WaveGoal::None) &&
                              std::hypot((u.x - w.tx).to_double(), (u.y - w.ty).to_double()) <= kGoal;
            if (!base && !goal) continue;
            const Counts now = kinds(w.units);
            seen.arrived = true;
            line("wave_arrived", field("wave", w.id) + field("player", std::int64_t(w.player)) + field("at", std::string(base ? "start" : "goal")) +
                                     field("after", double(now_ - seen.sent_at) / double(kSecond)) + field("units", std::int64_t(total(now))) +
                                     list("kinds", now));
            break;
        }
    }
    for (auto it = waves_.begin(); it != waves_.end();) {
        if (live.count(it->first)) {
            ++it;
            continue;
        }
        const Counts left = kinds(it->second.units);
        line("wave_end", field("wave", it->first) + field("player", std::int64_t(it->second.player)) + field("sent", std::int64_t(it->second.sent)) +
                             field("arrived", std::int64_t(it->second.arrived)) + field("left", std::int64_t(total(left))) + list("kinds", left));
        it = waves_.erase(it);
    }
}

std::string RunReport::beside(MissionScript& script, const sim::Unit& u) const {
    const sim::Unit* near = nullptr;
    double best = 3.0;
    for (const sim::Unit& o : world_.units()) {
        if (!o.alive || o.hidden || o.loaded || o.flying || o.id == u.id || (!building(o) && o.speed.raw() > 0)) continue;
        const double gap = std::hypot((o.x - u.x).to_double(), (o.y - u.y).to_double()) - o.radius.to_double() - u.radius.to_double();
        if (gap < best) best = gap, near = &o;
    }
    return near ? field("beside", near->catalog_id) + field("beside_player", std::int64_t(script.script_player(near->player))) : std::string(" beside=- beside_player=-");
}

std::string RunReport::why_still(MissionScript& script, const sim::Unit& u, double body, bool goal, double gx, double gy) const {
    if (u.hidden) return field("reason", std::string("hidden"));
    if (u.loaded) return field("reason", std::string("loaded"));
    if (u.script_paused) return field("reason", std::string("paused"));
    if (u.burrowed) return field("reason", std::string("burrowed"));
    if (u.speed.raw() <= 0) return field("reason", std::string("cannot_walk"));
    if (goal && !u.flying && world_.nav().configured()) {
        int sx = 0, sy = 0, tx = 0, ty = 0;
        world_.nav().to_cell(u.x, u.y, sx, sy);
        world_.nav().to_cell(sim::Fixed::from_double(gx), sim::Fixed::from_double(gy), tx, ty);
        std::vector<sim::NavCell> cells;
        sim::find_path(world_.nav(), sx, sy, tx, ty, cells, false, false, u.walks_cliffs, nullptr, nullptr, u.inner_radius.raw() > 0 ? u.inner_radius : u.radius, 1, true);
        sim::Fixed ex = u.x, ey = u.y;
        if (!cells.empty()) world_.nav().cell_center(cells.back().x, cells.back().y, ex, ey);
        if (const double left = std::hypot(ex.to_double() - gx, ey.to_double() - gy); left > body + kShort)
            return kCutOff + field("way_ends_x", ex.to_double()) + field("way_ends_y", ey.to_double()) + field("left", left);
    }
    if (u.target < world_.units().size() && world_.units()[u.target].alive) {
        const sim::Unit& o = world_.units()[u.target];
        return field("reason", std::string("aims")) + field("aims_at", o.catalog_id) + field("aims_player", std::int64_t(script.script_player(o.player))) +
               field("aims_x", o.x.to_double()) + field("aims_y", o.y.to_double());
    }
    if (!goal) return field("reason", std::string("no_goal"));
    return field("reason", std::string(u.orders.empty() ? "no_order" : "held_up"));
}

void RunReport::watch_standing(MissionScript& script, std::int64_t id, const std::vector<std::int64_t>& units, std::int64_t aim, bool goal, double gx, double gy) {
    WaveSeen& seen = waves_[id];
    double x = 0, y = 0;
    int n = 0;
    bool fights = false;
    for (const std::int64_t h : units) {
        const sim::Unit& u = world_.units()[std::size_t(h - 1)];
        if (!u.alive) continue;
        x += u.x.to_double(), y += u.y.to_double(), ++n;
        const auto last = fought_.find(u.id);
        fights = fights || (last != fought_.end() && now_ - last->second < kStill);
    }
    if (n == 0) return;
    x /= n, y /= n;
    if (fights || seen.still_since < 0 || std::hypot(x - seen.x, y - seen.y) > kStep) {
        if (seen.stuck) line("wave_goes_on", field("wave", id) + field("player", std::int64_t(seen.player)) + field("x", x) + field("y", y));
        seen.stuck = false;
        seen.x = x, seen.y = y, seen.still_since = now_;
        return;
    }
    if (seen.stuck || now_ - seen.still_since < kStill) return;
    seen.stuck = true;
    const sim::Unit* at = aim >= 1 && std::size_t(aim) <= world_.units().size() ? &world_.units()[std::size_t(aim - 1)] : nullptr;
    std::map<std::string, std::pair<int, const sim::Unit*>> reasons;
    for (const std::int64_t h : units) {
        const sim::Unit& u = world_.units()[std::size_t(h - 1)];
        if (!u.alive) continue;
        auto& [count, first] = reasons[why_still(script, u, at ? at->radius.to_double() : 0.0, goal, gx, gy)];
        if (count++ == 0) first = &u;
    }
    const std::string head = field("wave", id) + field("player", std::int64_t(seen.player)) + field("after", double(now_ - seen.sent_at) / double(kSecond));
    const std::string to = field("target", at ? at->catalog_id : std::string()) + (goal ? field("goal_x", gx) + field("goal_y", gy) : std::string(" goal_x=- goal_y=-"));
    for (const auto& [why, who] : reasons) {
        const bool cut = why.compare(0, kCutOff.size(), kCutOff) == 0;
        line(cut ? "wave_cut_off" : "wave_stuck", head + field("units", std::int64_t(who.first)) + field("type", who.second->catalog_id) + place(*who.second) + to +
                                                      (cut ? why.substr(kCutOff.size()) : why) + beside(script, *who.second));
    }
}

void RunReport::watch_births(MissionScript& script) {
    const auto& units = world_.units();
    if (alive_.size() < units.size()) alive_.resize(units.size(), 0);
    for (std::size_t i = known_; i < units.size(); ++i) {
        const sim::Unit& u = units[i];
        if (!u.alive || u.speed.raw() <= 0 || u.loaded || with_maker_.count(u.id)) continue;
        std::uint32_t best = sim::kNoTarget;
        double reach = kBeside;
        for (const sim::Unit& b : units) {
            if (!b.alive || b.player != u.player || !building(b) || b.id == u.id) continue;
            const double d = std::hypot((b.x - u.x).to_double(), (b.y - u.y).to_double());
            if (d < reach) reach = d, best = b.id;
        }
        if (best != sim::kNoTarget) ++makers_[best].beside[u.catalog_id];
    }
    known_ = units.size();
    with_maker_.clear();
    std::map<std::uint32_t, std::uint32_t> by(killers_.begin(), killers_.end());
    for (std::size_t i = 0; i < units.size(); ++i) {
        if (alive_[i] && !units[i].alive) {
            const auto k = by.find(std::uint32_t(i));
            const auto p = killer_players_.find(std::uint32_t(i));
            const bool known = k != by.end() && k->second < units.size() && !sim::DamageTap::by_player_alone(world_, std::uint32_t(i), k->second, p->second);
            const int from = known ? units[k->second].player : p != killer_players_.end() ? p->second : -1;
            ++losses_[Loss{script.script_player(units[i].player), units[i].catalog_id, known ? units[k->second].catalog_id : std::string(), from < 0 ? -1 : script.script_player(from)}].first;
        }
        alive_[i] = units[i].alive;
    }
    killers_.clear();
    killer_players_.clear();
}

void RunReport::watch_hurt(MissionScript& script) {
    const auto& units = world_.units();
    const std::int32_t side = script.world_player(kPlayer);
    for (auto it = hurt_since_.begin(); it != hurt_since_.end();) {
        const sim::Unit& u = units[it->first];
        if (u.player != side || !u.alive || u.loaded || u.constructing || !armed(u)) {
            it = hurt_since_.erase(it);
            continue;
        }
        if (it->second < 0) it->second = now_;
        if (now_ - it->second < 2 * kSecond) {
            ++it;
            continue;
        }
        Hurt& h = hurt_[u.catalog_id];
        const bool aims = u.target < units.size() && units[u.target].alive;
        ++h.samples;
        h.without += !aims;
        h.idle += !aims && u.orders.empty();
        it = hurt_since_.erase(it);
    }
}

void RunReport::watch_arrivals(MissionScript& script) {
    const std::int32_t side = script.world_player(kPlayer);
    if (!has_start_ || side < 0) return;
    for (const sim::Unit& u : world_.units()) {
        if (!u.alive || u.hidden || u.loaded || u.player < 0 || world_.are_allied(side, u.player) || from_start(u) > kBase) continue;
        const int p = script.script_player(u.player);
        if (arrived_.insert({p, u.catalog_id}).second)
            line("arrival", field("player", std::int64_t(p)) + field("type", u.catalog_id) + field("unit", std::int64_t(u.id) + 1) + place(u) + field("distance", from_start(u)));
    }
}

void RunReport::write_near(MissionScript& script) {
    const std::int32_t side = script.world_player(kPlayer);
    if (!has_start_ || side < 0) return;
    std::set<std::int64_t> waved;
    for (const MissionScript::LiveWave& w : script.live_waves_) waved.insert(w.units.begin(), w.units.end());
    for (const MissionScript::PendingWave& w : script.pending_waves_) waved.insert(w.w.units.begin(), w.w.units.end());
    std::map<std::tuple<int, std::string, bool>, std::pair<int, int>> near;
    for (const sim::Unit& u : world_.units()) {
        if (!u.alive || u.hidden || u.loaded || u.player < 0 || world_.are_allied(side, u.player) || from_start(u) > kBase) continue;
        auto& [free, with] = near[{script.script_player(u.player), u.catalog_id, u.speed.raw() > 0}];
        ++(waved.count(std::int64_t(u.id) + 1) ? with : free);
    }
    for (const auto& [key, n] : near)
        line("near", field("player", std::int64_t(std::get<0>(key))) + field("type", std::get<1>(key)) + field("moves", std::int64_t(std::get<2>(key))) +
                         field("no_wave", std::int64_t(n.first)) + field("in_wave", std::int64_t(n.second)));
}

void RunReport::write_all(MissionScript& script) {
    const auto& units = world_.units();
    std::map<std::uint32_t, int> crews;
    for (const sim::Unit& u : units)
        if (u.alive && holder_of(u.id) != sim::kNoTarget) ++crews[u.transport_id];
    for (const sim::Unit& u : units)
        if (u.alive && u.attack_relay && u.cargo_space > 0) holders_.try_emplace(u.id);
    for (auto& [id, h] : holders_) {
        if (h.gone) continue;
        const sim::Unit& u = units[id];
        h.gone = !u.alive;
        const auto crew = crews.find(id);
        line("holder", field("unit", std::int64_t(id) + 1) + field("player", std::int64_t(script.script_player(u.player))) + field("type", u.catalog_id) + place(u) +
                           field("alive", std::int64_t(u.alive)) + field("life", u.hp.to_double()) + field("space", std::int64_t(u.cargo_space)) +
                           field("crew", std::int64_t(crew == crews.end() ? 0 : crew->second)) + field("shots", std::int64_t(h.shots)) +
                           field("hits", std::int64_t(h.hits)) + field("damage", h.damage) + field("kills", std::int64_t(h.kills)));
    }
    for (auto& [id, m] : makers_) {
        const int all = total(m.made) + total(m.beside);
        if (m.gone || (all == m.written && units[id].alive)) continue;
        m.gone = !units[id].alive;
        m.written = all;
        line("maker", field("unit", std::int64_t(id) + 1) + field("player", std::int64_t(script.script_player(units[id].player))) + field("type", units[id].catalog_id) +
                          place(units[id]) + field("alive", std::int64_t(units[id].alive)) + list("made", m.made) + list("beside", m.beside));
    }
    for (auto& [type, h] : hurt_) {
        if (h.samples == h.written) continue;
        h.written = h.samples;
        line("hurt", field("type", type) + field("samples", std::int64_t(h.samples)) + field("without_target", std::int64_t(h.without)) + field("idle", std::int64_t(h.idle)) +
                         field("share", double(h.without) / double(h.samples)));
    }
    for (auto& [key, n] : losses_) {
        if (n.first == n.second) continue;
        n.second = n.first;
        line("died", field("player", std::int64_t(std::get<0>(key))) + field("type", std::get<1>(key)) + field("killer", std::get<2>(key)) +
                         field("killer_player", std::int64_t(std::get<3>(key))) + field("count", std::int64_t(n.first)));
    }
    write_near(script);
}

void RunReport::step(MissionScript& script) {
    now_ = script.runtime().vm().now();
    for (const sim::TapShot& s : sim::ScriptAccess::take_shots(world_)) ++holders_[s.holder].shots;
    const bool first = !begun_;
    if (first) begin(script);
    watch_waves(script);
    watch_births(script);
    watch_hurt(script);
    if (first || now_ % kSecond == 0) {
        watch_upgrades(script);
        watch_arrivals(script);
    }
    const int outcome = script.game_over_outcome();
    const bool ends = outcome != 0 && !ended_;
    if (first || ends || now_ % (10 * kSecond) == 0) write_all(script);
    if (ends) {
        ended_ = true;
        line("end", field("outcome", std::string(outcome == 1 ? "victory" : "defeat")));
    }
    if (first || ends || now_ % (10 * kSecond) == 0) flush();
}

}
