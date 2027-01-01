#include "omc/app/plan_hand.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

#include "omc/app/melee_game.hpp"
#include "omc/campaign/mission_script.hpp"

namespace omc::app {

namespace {

constexpr int kSecond = sim::World::kTicksPerSecond;
constexpr int kPatience = 60 * kSecond, kLongRest = 90 * kSecond, kGiving = 30 * kSecond, kStill = 300 * kSecond;
constexpr double kArrived = 3.0, kGuard = 30.0, kAhead = 6.0;

}

void PlanHand::next(const char* why) {
    std::string state;
    if (plan_.lines[at_].verb == plan::Verb::Press) button(plan_.lines[at_].side, state);
    say(std::string("step line=") + std::to_string(plan_.lines[at_].number) + " verb=" + plan_.lines[at_].text.substr(0, plan_.lines[at_].text.find(' ')) + " end=" + why +
        (plan_.lines[at_].verb == plan::Verb::Press && std::string(why) != "done" ? " button=" + plan_.lines[at_].side + " state=" + state : "") +
        (std::string(why) == "stuck" || std::string(why) == "time" ? troubles(&plan_.lines[at_]) : ""));
    ++at_;
    started_ = false;
    begun_ = game_.world().tick();
    mark();
}

void PlanHand::skip_duty(const plan::Line& line) {
    if (line.verb == plan::Verb::Rest) rest_ = line.amount;
    else if (line.verb == plan::Verb::Scenes) scenes_ = line.side == "skip";
    else if (line.verb == plan::Verb::Answer) answer_ = line.side;
    else duties_.push_back(line);
}

std::string PlanHand::troubles(const plan::Line* line) const {
    const auto at = [](Spot p) { return std::to_string(int(std::lround(p.x))) + "," + std::to_string(int(std::lround(p.y))); };
    const auto name = [this](const sim::Unit& u) { return u.catalog_id + ":p" + std::to_string(script_.script_player(u.player)); };
    const sim::World& world = game_.world();
    const int human = game_.human_player();
    const Ids army = line ? army_for(*line) : army_;
    const std::optional<Spot> own = army.empty() ? home_ : std::optional<Spot>(middle(army));
    std::string out = " army=" + std::to_string(army.size()) + " army_at=" + (own ? at(*own) : "-");
    if (line) {
        const auto wanted = line->goal.text.empty() ? Ids{} : find(line->goal);
        std::uint32_t best = sim::kNoTarget;
        for (const std::uint32_t id : wanted)
            if (own && (best == sim::kNoTarget || away(id, *own) < away(best, *own))) best = id;
        const std::optional<Spot> to = place(line->at);
        std::string wants = line->goal.text.empty() ? line->text : line->goal.text;
        std::replace(wants.begin(), wants.end(), ' ', '_');
        out += " wants=" + wants;
        if (!line->goal.text.empty()) out += " left=" + std::to_string(wanted.size());
        if (best != sim::kNoTarget) out += " next=" + name(unit(best)) + " next_at=" + at(spot(unit(best))) + " next_open=" + (hittable(unit(best)) ? "1" : "0") + " next_away=" + std::to_string(int(std::lround(away(best, *own))));
        if (to) out += " place=" + at(*to) + " place_away=" + (own ? std::to_string(int(std::lround(std::hypot(to->x - own->x, to->y - own->y)))) : "-");
    }
    std::uint32_t foe = sim::kNoTarget;
    for (const sim::Unit& u : world.units())
        if (own && u.alive && !u.hidden && !u.loaded && enemy(u) && (foe == sim::kNoTarget || away(u.id, *own) < away(foe, *own))) foe = u.id;
    out += foe == sim::kNoTarget ? " enemy=-" : " enemy=" + name(unit(foe)) + " enemy_at=" + at(spot(unit(foe))) + " enemy_away=" + std::to_string(int(std::lround(away(foe, *own))));
    const sim::Player& money = world.player(human);
    return out + " minerals=" + std::to_string(money.minerals) + " gas=" + std::to_string(money.gas) + " supply=" + std::to_string(int(std::lround(world.supply_used(human).to_double()))) + "/" +
           std::to_string(int(std::lround(world.supply_max(human).to_double()))) + " workers=" + std::to_string(workers_.size());
}

void PlanHand::step() {
    const plan::Line& line = plan_.lines[at_];
    const int now = game_.world().tick();
    if (line.duty()) {
        skip_duty(line);
        ++at_;
        return;
    }
    if (!started_) {
        started_ = true;
        begun_ = moved_ = told_ = now;
        best_ = 1e9;
        given_up_.clear();
        say("step line=" + std::to_string(line.number) + " verb=" + line.text.substr(0, line.text.find(' ')) + " begin");
        mark();
    }
    if (holds(line.until)) return next("until");
    if (line.limit > 0 && now - begun_ >= int(line.limit * kSecond)) return next("time");
    if (act(line)) return next("done");
    watch_stall(line);
    if (now - moved_ >= kPatience) return next("stuck");
    if (now - told_ < kStill) return;
    told_ = now;
    say("still line=" + std::to_string(line.number) + " verb=" + line.text.substr(0, line.text.find(' ')) + troubles(&line));
}

bool PlanHand::act(const plan::Line& line) {
    const Ids army = army_for(line);
    const int now = game_.world().tick();
    switch (line.verb) {
        case plan::Verb::Wait: moved_ = now; return false;
        case plan::Verb::Press: {
            if (line.limit > 0) moved_ = now;
            std::string why;
            const std::int32_t item = button(line.side, why);
            const std::size_t shown = buttons().size();
            if (item == 0 || !press(item)) return false;
            say("pressed line=" + std::to_string(line.number) + " button=D" + std::to_string(item) + " shown=" + std::to_string(shown));
            return true;
        }
        case plan::Verb::Order: moved_ = std::max(moved_, now - kGiving); return give(line);
        case plan::Verb::Hold:
        case plan::Verb::Escort: moved_ = now; break;
        default: break;
    }
    if (army.empty()) {
        moved_ = now;
        return false;
    }
    if (line.verb != plan::Verb::Hold && line.verb != plan::Verb::Escort && line.verb != plan::Verb::Hunt && rests(army)) return false;
    switch (line.verb) {
        case plan::Verb::Go:
        case plan::Verb::Walk: return go(line, army);
        case plan::Verb::Hold:
            if (const auto p = place(line.at)) hold(*p, army, kGuard, line.at.radius);
            return false;
        case plan::Verb::Destroy: return destroy(line, army, false);
        case plan::Verb::Hunt:
            moved_ = now;
            if (destroy(line, army, true))
                if (const auto p = place(line.at)) hold(*p, army, kGuard);
            return false;
        case plan::Verb::Collect: return collect(line, army);
        case plan::Verb::Escort: escort(line, army); return false;
        default: return true;
    }
}

bool PlanHand::stuck(double left, bool busy) {
    if (busy || left < best_ - 1.0) {
        moved_ = game_.world().tick();
        best_ = std::min(best_, left);
    }
    return false;
}

bool PlanHand::rests(const Ids& army) {
    if (rest_ <= 0) return false;
    double sum = 0;
    for (const std::uint32_t id : army) sum += unit(id).hp.to_double() / std::max(1.0, unit(id).hp_max.to_double());
    const double share = 100.0 * sum / double(army.size());
    const int now = game_.world().tick();
    if (armed_near(middle(army), 14.0) || share >= std::min(95.0, rest_ + 30.0)) {
        rest_since_ = -1;
        return false;
    }
    if (rest_since_ < 0 && share >= rest_) return false;
    if (rest_since_ < 0) rest_since_ = now;
    if (now - rest_since_ > kLongRest) return false;
    moved_ = now;
    return true;
}

bool PlanHand::go(const plan::Line& line, const Ids& army) {
    const std::optional<Spot> p = place(line.at);
    if (!p) {
        say("missing line=" + std::to_string(line.number));
        return true;
    }
    const formats::MapRegion* region = line.at.kind == plan::Where::Kind::Region ? script_.map_region(line.at.id) : nullptr;
    const bool first = line.at.radius > 0;
    const double ring = first ? line.at.radius : kArrived + 0.6 * std::sqrt(double(army.size()));
    std::size_t there = 0;
    double left = 0;
    bool entered = !region, busy = false;
    for (const std::uint32_t id : army) {
        const double d = away(id, *p);
        left += d / double(army.size());
        there += d <= ring;
        busy = busy || unit(id).target != sim::kNoTarget;
        entered = entered || region->contains(float(spot(unit(id)).x), float(spot(unit(id)).y));
    }
    if (entered && (first ? there > 0 : there * 3 >= army.size() * 2)) return true;
    for (const std::uint32_t id : army)
        if (away(id, *p) > ring * 0.5) move(id, *p, line.verb == plan::Verb::Go);
    return stuck(left, busy);
}

void PlanHand::hold(Spot p, const Ids& army, double reach, double ring) {
    std::uint32_t threat = sim::kNoTarget;
    double nearest = reach;
    for (const sim::Unit& u : game_.world().units()) {
        if (!u.alive || u.hidden || u.loaded || u.script_paused || !enemy(u) || !hittable(u)) continue;
        if (!game_.world().visible_to(game_.human_player(), u) || away(u.id, p) >= nearest) continue;
        nearest = away(u.id, p);
        threat = u.id;
    }
    if (ring <= 0) ring = kArrived + 0.6 * std::sqrt(double(army.size()));
    for (const std::uint32_t id : army) {
        if (unit(id).target != sim::kNoTarget) continue;
        if (threat != sim::kNoTarget) move(id, spot(unit(threat)), true, 4.0);
        else if (away(id, p) > ring) move(id, p, true);
    }
}

bool PlanHand::destroy(const plan::Line& line, const Ids& army, bool only) {
    const Spot from = middle(army);
    std::uint32_t best = sim::kNoTarget;
    double nearest = 1e9;
    bool closed = false;
    for (const std::uint32_t id : find(line.goal)) {
        const sim::Unit& u = unit(id);
        if (u.player == game_.human_player() || (line.goal.which.unit == 0 && line.goal.which.player < 0 && !enemy(u))) continue;
        if (!hittable(u)) {
            closed = true;
        } else if (away(id, from) < nearest) {
            nearest = away(id, from);
            best = id;
        }
    }
    if (best == sim::kNoTarget) return !closed;
    bool busy = false;
    for (const std::uint32_t id : army) {
        busy = busy || unit(id).target != sim::kNoTarget;
        attack(id, best, only);
    }
    return stuck(nearest, busy);
}

bool PlanHand::collect(const plan::Line& line, const Ids& army) {
    Ids items;
    for (const std::uint32_t id : find(line.goal))
        if (unit(id).player != game_.human_player() && !given_up_.count(id)) items.push_back(id);
    if (items.empty()) return true;
    std::set<std::uint32_t> sent;
    double left = 0;
    for (const std::uint32_t item : items) {
        const Spot at = spot(unit(item));
        std::uint32_t taker = sim::kNoTarget;
        for (const std::uint32_t id : army)
            if (!sent.count(id) && (taker == sim::kNoTarget || away(id, at) < away(taker, at))) taker = id;
        if (taker == sim::kNoTarget) break;
        sent.insert(taker);
        left += away(taker, at);
        move(taker, at, true);
    }
    stuck(left + 200.0 * double(items.size()), false);
    if (game_.world().tick() - moved_ < kPatience / 2) return false;
    given_up_.insert(items.front());
    moved_ = game_.world().tick();
    best_ = 1e9;
    return false;
}

void PlanHand::escort(const plan::Line& line, const Ids& army) {
    Ids wards;
    for (const std::uint32_t id : find(line.goal))
        if (!enemy(unit(id)) && !unit(id).loaded) wards.push_back(id);
    if (!wards.empty()) {
        Spot p = middle(wards);
        double nearest = 1e9;
        for (const std::uint32_t id : wards) {
            if (unit(id).orders.empty() || away(id, middle(army)) >= nearest) continue;
            nearest = away(id, middle(army));
            const double dx = unit(id).orders.front().tx.to_double() - spot(unit(id)).x, dy = unit(id).orders.front().ty.to_double() - spot(unit(id)).y;
            const double way = std::hypot(dx, dy), ahead = std::min(way, kAhead);
            if (way > 0.0) p = {spot(unit(id)).x + dx / way * ahead, spot(unit(id)).y + dy / way * ahead};
        }
        return hold(p, army, 14.0);
    }
    if (const auto p = place(line.at)) hold(*p, army, 20.0);
}

std::vector<std::int32_t> PlanHand::buttons() const {
    std::vector<std::int32_t> out;
    const campaign::DialogSystem& all = script_.dialogs();
    const int side = script_.script_player(game_.human_player());
    for (const auto& [id, item] : all.items())
        if (item.type == campaign::DialogItemType::Button && all.shown(id, side) && item.enabled.of(side)) out.push_back(id);
    return out;
}

std::int32_t PlanHand::button(const std::string& name, std::string& why) const {
    const campaign::DialogSystem& all = script_.dialogs();
    const int side = script_.script_player(game_.human_player());
    if (std::isdigit(static_cast<unsigned char>(name[0]))) {
        const std::vector<std::int32_t> shown = buttons();
        const std::size_t n = std::size_t(std::atoi(name.c_str()));
        why = "shown_" + std::to_string(shown.size());
        return n >= 1 && n <= shown.size() ? shown[n - 1] : 0;
    }
    const bool by_key = name.find('/') != std::string::npos;
    const std::string* text = by_key ? script_.runtime().external(name) : nullptr;
    why = by_key && !text ? "no_such_text" : "never_made";
    for (const auto& [id, item] : all.items()) {
        if (item.type != campaign::DialogItemType::Button || (by_key ? !text || text->empty() || item.text.of(side) != *text : "D" + std::to_string(id) != name)) continue;
        why = !all.shown(id, side) ? "hidden" : !item.enabled.of(side) ? "disabled" : "open";
        if (why == "open") return id;
    }
    return 0;
}

bool PlanHand::press(std::int32_t item) {
    campaign::DialogInput in;
    in.player = script_.script_player(game_.human_player());
    in.item = item;
    return game_.mission_input({MissionInputKind::DialogControl, std::uint32_t(item), in.value, campaign::encode_dialog_input(in)});
}

void PlanHand::answer() {
    const campaign::CustomDialog& d = script_.hub_view().custom_dialog;
    if (!script_.question_open()) answered_ = 0;
    if (!script_.question_open() || answered_ == d.dialog) return;
    std::int32_t item = answer_ == "no" && d.no ? d.no : d.yes;
    if (answer_ != "yes" && answer_ != "no") {
        const std::size_t n = std::size_t(std::atoi(answer_.c_str()));
        std::vector<std::int32_t> own;
        for (const std::int32_t id : buttons())
            if (script_.dialogs().item(id)->dialog == d.dialog) own.push_back(id);
        if (n <= own.size()) item = own[n - 1];
    }
    if (!script_.dialogs().shown(item, script_.script_player(game_.human_player()))) return;
    answered_ = d.dialog;
    say("question answer=" + answer_ + " taken=" + (press(item) ? "1" : "0"));
}

bool PlanHand::give(const plan::Line& line) {
    int taken = 0;
    Ids who = find(line.goal);
    if (const std::optional<Spot> to = place(line.at); to && line.amount > 0)
        std::stable_sort(who.begin(), who.end(), [&](std::uint32_t a, std::uint32_t b) { return away(a, *to) < away(b, *to); });
    for (const std::uint32_t id : who)
        if ((line.amount < 0 || double(taken) < line.amount) && unit(id).player == game_.human_player() && (line.with.empty() || line.with.count(unit(id).catalog_id)))
            taken += order(id, line.ability, line.command, line.at.kind == plan::Where::Kind::Units ? [&] {
                const plan::Goal aim{line.at.units, {}, {}};
                const Ids ids = find(aim);
                return ids.empty() ? sim::kNoTarget : ids.front();
            }() : sim::kNoTarget, place(line.at));
    return taken > 0;
}

}
