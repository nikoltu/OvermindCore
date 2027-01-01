#include "omc/app/plan_hand.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <utility>

#include "omc/app/melee_game.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/run_report.hpp"
#include "omc/data/catalog.hpp"
#include "omc/platform/file.hpp"

namespace omc::app {

namespace {

constexpr int kSecond = sim::World::kTicksPerSecond, kLook = kSecond / 2;
constexpr int kQueued = 1 << 16;
constexpr double kSeen = 9.0;

bool over = false;

bool building(const sim::Unit& u) { return (u.attributes & sim::kAttrStructure) != 0; }
bool casting(const sim::Unit& u) { return !u.orders.empty() && u.orders.front().type == sim::OrderType::Cast; }
bool armed(const sim::Unit& u) { return u.wpn_damage.raw() > 0 || u.wpn2_damage.raw() > 0; }

sim::OrderType order_of(const std::string& what) {
    if (what == "!move") return sim::OrderType::Move;
    if (what == "!repair") return sim::OrderType::Repair;
    return what == "!attack" ? sim::OrderType::AttackMove : sim::OrderType::Attack;
}

}

bool plan_over() { return over; }

int plan_level() {
    const char* level = std::getenv("OMC_PLAN") ? std::getenv("OMC_PLAN_LEVEL") : nullptr;
    return level ? std::clamp(std::atoi(level), 0, 4) : 0;
}

bool take_hand_order(MeleeGame& game, const MissionInput& in) {
    const auto& units = game.world().units();
    const int human = game.human_player();
    if (in.text.rfind("!step ", 0) == 0 || in.text.rfind("!hand ", 0) == 0) return true;
    if (in.id >= units.size() || !units[in.id].alive || units[in.id].player != human) return false;
    std::istringstream text(in.text);
    std::string what;
    std::int64_t target = -1, x = 0, y = 0;
    int has_point = 0;
    if (!(text >> what >> target >> has_point >> x >> y)) return false;
    const std::uint32_t aim = target < 0 ? sim::kNoTarget : std::uint32_t(target);
    const sim::Fixed px = sim::Fixed::from_raw(x), py = sim::Fixed::from_raw(y);
    const bool queued = (in.value & kQueued) != 0;
    if (what[0] != '!') return game.script_ability_order(in.id, what, in.value & (kQueued - 1), aim, has_point != 0, px, py, queued);
    TimedOrder t;
    t.unit_id = in.id;
    t.queued = queued;
    if (what == "!smart") t.order = game.world().smart_order(in.id, aim, px, py);
    else t.order = sim::Order{order_of(what), px, py, what == "!at" || what == "!repair" ? aim : sim::kNoTarget};
    return game.match().command(human, t);
}

std::shared_ptr<PlanHand> PlanHand::open(MeleeGame& game, campaign::MissionScript& script, const formats::PlacedObjects& objects,
                                         const std::string& mission) {
    const char* path = std::getenv("OMC_PLAN");
    over = false;
    if (!path || !*path) return nullptr;
    std::ifstream in(platform::u8path(path), std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "[plan] cannot open %s\n", path);
        return nullptr;
    }
    const plan::Reading all = plan::read(in);
    for (const std::string& bad : all.errors) std::fprintf(stderr, "[plan] %s\n", bad.c_str());
    const plan::Plan* own = all.errors.empty() ? all.find(mission) : nullptr;
    if (!own) {
        std::fprintf(stderr, "[plan] nobody plays %s: %s\n", mission.c_str(), all.errors.empty() ? "the file has no plan for it" : "the file has mistakes");
        return nullptr;
    }
    return std::make_shared<PlanHand>(game, script, objects, *own);
}

void PlanHand::join(MeleeGame& game, campaign::MissionScript& script, const formats::PlacedObjects& objects, const std::string& map_path,
                    std::weak_ptr<void> match) {
    const std::size_t slash = map_path.find_last_of("/\\");
    std::string file = slash == std::string::npos ? map_path : map_path.substr(slash + 1);
    for (char& c : file) c = char(std::tolower(static_cast<unsigned char>(c)));
    const std::shared_ptr<PlanHand> hand = open(game, script, objects, file.substr(0, file.find('.')));
    if (!hand) return;
    game.mission_hooks().hand = [hand, match = std::move(match)] {
        if (match.lock()) hand->tick();
    };
    if (!campaign::native_switch("OMC_HAND_MEMORY_OLD")) game.mission_hooks().hand_state = [hand] { return hand->state(); };
}

PlanHand::PlanHand(MeleeGame& game, campaign::MissionScript& script, const formats::PlacedObjects& objects, plan::Plan plan)
    : game_(game), script_(script), objects_(objects), plan_(std::move(plan)) {
    if (game.catalog()) production_.build(*game.catalog());
}

const sim::Unit& PlanHand::unit(std::uint32_t id) const { return game_.world().units()[id]; }

double PlanHand::away(std::uint32_t id, Spot p) const { return std::hypot(spot(unit(id)).x - p.x, spot(unit(id)).y - p.y); }

bool PlanHand::enemy(const sim::Unit& u) const { return u.player >= 0 && game_.world().stance(game_.human_player(), u.player) == sim::World::Stance::Enemy; }

bool PlanHand::hittable(const sim::Unit& u) const { return !game_.world().is_invulnerable(u) && !game_.world().untargetable(u); }

bool PlanHand::armed_near(Spot p, double reach) const {
    for (const sim::Unit& u : game_.world().units())
        if (u.alive && !u.hidden && !u.loaded && !u.script_paused && enemy(u) && armed(u) && hittable(u) && away(u.id, p) < reach) return true;
    return false;
}

bool PlanHand::is(const sim::Unit& u, const plan::Which& w) const {
    if (w.unit) return script_.handle_for_placed(w.unit) == std::int64_t(u.id) + 1;
    return (w.player < 0 || script_.script_player(u.player) == w.player) && (w.type.empty() || u.catalog_id == w.type);
}

std::optional<PlanHand::Spot> PlanHand::place(const plan::Where& w) const {
    switch (w.kind) {
        case plan::Where::Kind::None: return std::nullopt;
        case plan::Where::Kind::Home: return home_;
        case plan::Where::Kind::Spot: return Spot{w.x, w.y};
        case plan::Where::Kind::Point:
            for (const formats::PlacedPoint& p : objects_.points)
                if (p.id == w.id) return Spot{double(p.x), double(p.y)};
            return std::nullopt;
        case plan::Where::Kind::Region: {
            float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            const formats::MapRegion* r = script_.map_region(w.id);
            if (!r || !r->bounds(x0, y0, x1, y1)) return std::nullopt;
            return Spot{double(x0 + x1) * 0.5, double(y0 + y1) * 0.5};
        }
        case plan::Where::Kind::Units: break;
    }
    const Spot from = army_.empty() ? home_.value_or(Spot{}) : middle(army_);
    std::optional<Spot> best;
    double nearest = 1e9;
    for (const sim::Unit& u : game_.world().units())
        if (u.alive && !u.hidden && !u.loaded && is(u, w.units) && away(u.id, from) < nearest) nearest = away(u.id, from), best = spot(u);
    return best;
}

PlanHand::Ids PlanHand::find(const plan::Goal& g) const {
    Ids out;
    const std::optional<Spot> centre = place(g.at);
    const formats::MapRegion* region = g.at.kind == plan::Where::Kind::Region && g.at.radius <= 0 ? script_.map_region(g.at.id) : nullptr;
    if (g.at.kind != plan::Where::Kind::None && !centre) return out;
    const double radius = g.at.radius > 0 ? g.at.radius : 8.0;
    for (const sim::Unit& u : game_.world().units()) {
        if (!u.alive || u.hidden || !is(u, g.which)) continue;
        if (region ? !region->contains(float(spot(u).x), float(spot(u).y)) : centre && away(u.id, *centre) > radius) continue;
        out.push_back(u.id);
    }
    return out;
}

bool PlanHand::holds(const plan::When& w) const {
    const sim::Player& own = game_.world().player(game_.human_player());
    switch (w.kind) {
        case plan::When::Kind::None: return false;
        case plan::When::Kind::Time: return double(game_.world().tick()) >= w.amount * kSecond;
        case plan::When::Kind::Army: return double(army_.size()) >= w.amount;
        case plan::When::Kind::Count: return double(find(w.goal).size()) >= w.amount;
        case plan::When::Kind::Gone: return find(w.goal).empty();
        case plan::When::Kind::Minerals: return double(own.minerals) >= w.amount;
        case plan::When::Kind::Gas: return double(own.gas) >= w.amount;
    }
    return false;
}

void PlanHand::look() {
    army_.clear();
    workers_.clear();
    buildings_.clear();
    taken_.clear();
    for (const sim::Unit& u : game_.world().units()) {
        if (!u.alive || u.player != game_.human_player() || u.hidden || u.loaded || u.script_paused) continue;
        if (building(u)) buildings_.push_back(u.id);
        else if (game_.world().uncommandable(u) || (u.speed.raw() <= 0 && u.speed_air.raw() <= 0)) continue;
        else (u.is_worker ? workers_ : army_).push_back(u.id);
    }
    find_home();
}

void PlanHand::find_home() {
    Ids towns;
    for (const std::uint32_t id : buildings_)
        if (unit(id).drop_off_ground && !unit(id).constructing) towns.push_back(id);
    const Ids& units = army_.empty() ? workers_ : army_;
    const int known = !towns.empty() ? 3 : !buildings_.empty() ? 2 : !units.empty() ? 1 : 0;
    if (known <= home_known_) return;
    home_known_ = known;
    home_ = known == 3 ? spot(unit(towns.front())) : middle(known == 2 ? buildings_ : units);
}

PlanHand::Spot PlanHand::middle(const Ids& ids) const {
    Spot sum;
    for (const std::uint32_t id : ids) sum.x += spot(unit(id)).x, sum.y += spot(unit(id)).y;
    const double n = std::max<double>(1.0, double(ids.size()));
    return {sum.x / n, sum.y / n};
}

PlanHand::Ids PlanHand::army_for(const plan::Line& line) const {
    Ids out;
    const auto add = [&](const Ids& from) {
        for (const std::uint32_t id : from)
            if (!taken_.count(id) && (line.with.empty() || line.with.count(unit(id).catalog_id))) out.push_back(id);
    };
    add(army_);
    if (!line.with.empty() || (out.empty() && line.verb == plan::Verb::Collect)) add(workers_);
    return out;
}

void PlanHand::send(std::uint32_t id, const std::string& what, int command, std::uint32_t target, std::optional<Spot> at) {
    order(id, what, command, target, at);
}

bool PlanHand::order(std::uint32_t id, const std::string& what, int command, std::uint32_t target, std::optional<Spot> at) {
    const sim::Fixed x = sim::Fixed::from_double(at ? at->x : 0.0), y = sim::Fixed::from_double(at ? at->y : 0.0);
    MissionInput in;
    in.kind = MissionInputKind::HandOrder;
    in.id = id;
    in.value = command;
    in.text = what + " " + std::to_string(target == sim::kNoTarget ? std::int64_t(-1) : std::int64_t(target)) + (at ? " 1 " : " 0 ") +
              std::to_string(std::int64_t(x.raw())) + " " + std::to_string(std::int64_t(y.raw()));
    const bool taken = game_.mission_input(in);
    game_.world().clear_last_error();
    return taken;
}

void PlanHand::move(std::uint32_t id, Spot p, bool fight, double slack) {
    const sim::Unit& u = unit(id);
    if (casting(u)) return;
    const sim::OrderType type = fight && armed(u) ? sim::OrderType::AttackMove : sim::OrderType::Move;
    if (!u.orders.empty() && u.orders.front().type == type && std::hypot(u.orders.front().tx.to_double() - p.x, u.orders.front().ty.to_double() - p.y) < slack) return;
    send(id, type == sim::OrderType::Move ? "!move" : "!attack", 0, sim::kNoTarget, p);
}

void PlanHand::attack(std::uint32_t id, std::uint32_t target, bool only) {
    const sim::Unit& u = unit(id);
    const Spot at = spot(unit(target));
    const bool sure = game_.world().visible_to(game_.human_player(), unit(target)) && (only || (away(id, at) < kSeen + unit(target).radius.to_double() && !armed_near(spot(u), kSeen)));
    if (casting(u)) return;
    if (!armed(u) || !sure) return move(id, at, true, 2.0);
    if (u.orders.empty() || u.orders.front().type != sim::OrderType::Attack || u.orders.front().target != target) send(id, "!at", 0, target, at);
}

void PlanHand::say(const std::string& what) const {
    std::fprintf(stderr, "[plan] %d s %s\n", game_.world().tick() / kSecond, what.c_str());
    campaign::RunReport::say(what);
}

void PlanHand::mark() {
    MissionInput in;
    in.kind = MissionInputKind::HandOrder;
    std::ostringstream text;
    text << "!step " << at_ << ' ' << begun_ << ' ' << home_known_ << ' ' << sim::Fixed::from_double(home_ ? home_->x : 0.0).raw() << ' ' << sim::Fixed::from_double(home_ ? home_->y : 0.0).raw() << ' '
         << (done() ? "" : plan_.lines[at_].text);
    in.text = text.str();
    game_.mission_input(in);
}

void PlanHand::resume() {
    const OrderLog log = game_.current_replay_log();
    for (auto t = log.orders.rbegin(); t != log.orders.rend(); ++t) {
        if (t->note.kind != NoteKind::MissionInput || t->note.minerals != std::int32_t(MissionInputKind::HandOrder) || t->note.abil.rfind("!step ", 0) != 0) continue;
        std::istringstream in(t->note.abil);
        std::string word, text;
        std::size_t at = 0;
        int begun = 0, known = 0;
        std::int32_t x = 0, y = 0;
        if (!(in >> word >> at >> begun >> known >> x >> y)) return;
        std::getline(in >> std::ws, text);
        const auto same = [&](std::size_t k) { return k == plan_.lines.size() ? text.empty() : plan_.lines[k].text == text; };
        if (at > plan_.lines.size() || !same(at))
            for (at = 0; at < plan_.lines.size() && !same(at);) ++at;
        if (!same(at)) return say("resume line=0 lost=" + text.substr(0, text.find(' ')));
        for (at_ = 0; at_ < at; ++at_)
            if (plan_.lines[at_].duty()) skip_duty(plan_.lines[at_]);
        home_known_ = known;
        if (known > 0) home_ = Spot{sim::Fixed::from_raw(x).to_double(), sim::Fixed::from_raw(y).to_double()};
        started_ = !done();
        begun_ = begun;
        moved_ = told_ = game_.world().tick();
        best_ = 1e9;
        return say("resume line=" + std::to_string(done() ? 0 : plan_.lines[at_].number));
    }
}

std::string PlanHand::state() const {
    if (!joined_) return {};
    std::ostringstream out;
    out.precision(17);
    out << "!hand " << at_ << ' ' << started_ << ' ' << begun_ << ' ' << next_look_ << ' ' << looks_ << ' ' << moved_ << ' ' << told_ << ' ' << rest_since_ << ' ' << crowded_ << ' ' << answered_ << ' ' << best_ << ' '
        << home_known_ << ' ' << (home_ ? home_->x : 0.0) << ' ' << (home_ ? home_->y : 0.0) << ' ' << given_up_.size();
    for (const std::uint32_t id : given_up_) out << ' ' << id;
    out << ' ' << building_.size();
    for (const auto& [type, way] : building_) out << ' ' << type << ' ' << way.first << ' ' << way.second;
    out << ' ' << (done() ? "" : plan_.lines[at_].text);
    return out.str();
}

void PlanHand::recall(const std::string& kept) {
    std::istringstream in(kept);
    std::string word;
    std::size_t at = 0, n = 0;
    bool started = false, crowded = false;
    int begun = 0, next_look = 0, looks = 0, moved = 0, told = 0, rest_since = 0, known = 0;
    std::int32_t answered = 0;
    double best = 0;
    Spot home;
    if (!(in >> word >> at >> started >> begun >> next_look >> looks >> moved >> told >> rest_since >> crowded >> answered >> best >> known >> home.x >> home.y >> n)) return;
    std::set<std::uint32_t> given_up;
    for (std::uint32_t id = 0; n > 0 && in >> id; --n) given_up.insert(id);
    std::map<std::string, std::pair<std::uint32_t, int>> building;
    std::pair<std::uint32_t, int> way;
    for (in >> n; n > 0 && in >> word >> way.first >> way.second; --n) building[word] = way;
    std::string text;
    if (!in || at < at_ || at > plan_.lines.size()) return;
    std::getline(in >> std::ws, text);
    if (text != (at == plan_.lines.size() ? "" : plan_.lines[at].text)) return;
    for (std::size_t k = at_; k < at; ++k)
        if (!plan_.lines[k].duty()) return;
    for (; at_ < at; ++at_) skip_duty(plan_.lines[at_]);
    started_ = started, begun_ = begun, next_look_ = next_look, looks_ = looks, moved_ = moved, told_ = told;
    rest_since_ = rest_since, crowded_ = crowded, answered_ = answered, best_ = best;
    home_known_ = known;
    if (known > 0) home_ = home;
    given_up_ = std::move(given_up);
    building_ = std::move(building);
}

void PlanHand::tick() {
    const int now = game_.world().tick();
    if (over_) return;
    if (!joined_) {
        joined_ = true;
        check();
        if (std::getenv("OMC_PLAN_CHECK")) {
            over_ = over = true;
            return;
        }
        resume();
        recall(std::exchange(game_.mission_hooks().hand_kept, {}));
    }
    if (script_.game_over_outcome() != 0) {
        over_ = over = true;
        return say("over outcome=" + std::string(script_.game_over_outcome() == 1 ? "victory" : "defeat") + " line=" + std::to_string(done() ? 0 : plan_.lines[at_].number) + troubles(done() ? nullptr : &plan_.lines[at_]));
    }
    while (!done() && plan_.lines[at_].verb == plan::Verb::Answer) skip_duty(plan_.lines[at_++]);
    answer();
    if (script_.question_holds_time(script_.script_player(game_.human_player())) || now < next_look_) return;
    next_look_ = now + kLook;
    ++looks_;
    if (scenes_ && script_.skippable()) game_.mission_input({MissionInputKind::CinematicSkip});
    if (script_.presentation().cinematic) {
        if (!done() && plan_.lines[at_].verb == plan::Verb::Press) step();
        return;
    }
    look();
    duties();
    for (int k = 0; k < 8 && !done(); ++k) {
        const std::size_t before = at_;
        step();
        if (at_ == before) return;
    }
}

}
