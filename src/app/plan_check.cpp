#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "omc/app/melee_game.hpp"
#include "omc/app/plan_hand.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app {

namespace {

constexpr int kStall = 60 * sim::World::kTicksPerSecond, kAgain = 300 * sim::World::kTicksPerSecond;

bool kind_word(const std::string& type) { return type == "TechLab" || type == "Reactor"; }

bool stays(const plan::Line& line) {
    return line.verb == plan::Verb::Hold || line.verb == plan::Verb::Hunt || line.verb == plan::Verb::Escort || line.verb == plan::Verb::Wait;
}

}

std::vector<std::string> PlanHand::missing(const plan::Line& line) const {
    std::vector<std::string> out;
    const data::Catalog* cat = game_.catalog();
    const auto type = [&](const std::string& id) {
        if (!id.empty() && cat && !kind_word(id) && !cat->find("CUnit", id)) out.push_back("type:" + id);
    };
    const auto which = [&](const plan::Which& w) {
        type(w.type);
        if (w.unit > 0 && std::none_of(objects_.units.begin(), objects_.units.end(), [&](const formats::PlacedUnit& u) { return u.id == w.unit; })) out.push_back("unit:U" + std::to_string(w.unit));
    };
    const auto where = [&](const plan::Where& w) {
        if (w.kind == plan::Where::Kind::Point && !place(w)) out.push_back("point:P" + std::to_string(w.id));
        if (w.kind == plan::Where::Kind::Region && !place(w)) out.push_back("region:R" + std::to_string(w.id));
        if (w.kind == plan::Where::Kind::Units) which(w.units);
    };
    const auto goal = [&](const plan::Goal& g) {
        which(g.which);
        where(g.at);
    };
    goal(line.goal);
    goal(line.until.goal);
    where(line.at);
    for (const std::string& id : line.with) type(id);
    if (!line.ability.empty() && cat && !cat->find("CAbil", line.ability)) out.push_back("ability:" + line.ability);
    if (line.verb == plan::Verb::Press && line.side.find('/') != std::string::npos && !script_.runtime().external(line.side)) out.push_back("text:" + line.side);
    const std::string& made = line.goal.which.type;
    const bool makes = line.verb == plan::Verb::Train || line.verb == plan::Verb::Build || line.verb == plan::Verb::Supply;
    if (makes && cat && !kind_word(made) && cat->find("CUnit", made)) {
        const std::vector<data::ProductInfo>& ways = production_.producers_of(made);
        if (std::all_of(ways.begin(), ways.end(), [](const data::ProductInfo& how) { return how.from_morph; })) out.push_back("maker:" + made);
    }
    return out;
}

int PlanHand::check() const {
    int faults = 0, steps = 0;
    std::size_t last = plan_.lines.size();
    const auto fault = [&](const plan::Line& line, const std::string& what) {
        ++faults;
        say("check line=" + std::to_string(line.number) + " verb=" + line.text.substr(0, line.text.find(' ')) + " fault=" + what);
    };
    for (std::size_t k = 0; k < plan_.lines.size(); ++k)
        if (!plan_.lines[k].duty()) last = k;
    const plan::Line* wall = nullptr;
    for (std::size_t k = 0; k < plan_.lines.size(); ++k) {
        const plan::Line& line = plan_.lines[k];
        for (const std::string& what : missing(line)) fault(line, "missing_" + what);
        if (line.duty()) continue;
        ++steps;
        if (wall) fault(line, "behind_line_" + std::to_string(wall->number) + "_that_never_ends");
        const bool open = line.limit <= 0 && line.until.kind == plan::When::Kind::None;
        if (stays(line) && open && !wall) wall = &line;
        if (k != last && line.limit <= 0 && line.until.kind != plan::When::Kind::None && line.until.kind != plan::When::Kind::Time && stays(line)) fault(line, "may_wait_for_ever_without_max");
    }
    say("check mission=" + plan_.mission + " lines=" + std::to_string(plan_.lines.size()) + " steps=" + std::to_string(steps) + " faults=" + std::to_string(faults));
    return faults;
}

std::string PlanHand::why_not(const plan::Line& line) const {
    const sim::World& world = game_.world();
    const int human = game_.human_player();
    const std::string& type = line.goal.which.type;
    if (!game_.catalog() || type.empty() || kind_word(type)) return {};
    if (!world.tech_requirements_met(human, type)) return "tech";
    const data::UnitCost cost = data::unit_cost(*game_.catalog(), type);
    const sim::Player& own = world.player(human);
    if (own.minerals < cost.minerals) return "minerals";
    if (own.gas < cost.gas) return "gas";
    if (line.verb != plan::Verb::Train) return workers_.empty() ? "no_worker" : "open";
    bool maker = false;
    for (const data::ProductInfo& how : production_.producers_of(type))
        for (const std::uint32_t id : buildings_) {
            const std::vector<std::string> all = game_.catalog()->array_links("CUnit", unit(id).catalog_id, "AbilArray");
            maker = maker || (!unit(id).constructing && !how.from_morph && std::find(all.begin(), all.end(), how.ability) != all.end());
        }
    if (!maker) return "no_maker";
    return crowded_ || world.supply_used(human) >= world.supply_max(human) ? "supply" : "open";
}

std::string PlanHand::waits_for(const plan::Line& line) const {
    const sim::Player& own = game_.world().player(game_.human_player());
    const auto of = [&](const char* what, double have) { return std::string(" until=") + what + ":" + std::to_string(int(std::lround(have))) + "/" + std::to_string(int(std::lround(line.until.amount))); };
    switch (line.until.kind) {
        case plan::When::Kind::None: return {};
        case plan::When::Kind::Time: return of("time", double(game_.world().tick()) / sim::World::kTicksPerSecond);
        case plan::When::Kind::Army: return of("army", double(army_.size()));
        case plan::When::Kind::Count: return of(("count_" + line.until.goal.text).c_str(), double(find(line.until.goal).size()));
        case plan::When::Kind::Gone: return " until=gone_" + line.until.goal.text + ":" + std::to_string(find(line.until.goal).size()) + "_left";
        case plan::When::Kind::Minerals: return of("minerals", own.minerals);
        case plan::When::Kind::Gas: return of("gas", own.gas);
    }
    return {};
}

void PlanHand::watch_stall(const plan::Line& line) {
    const int now = game_.world().tick();
    const bool sends = line.verb != plan::Verb::Wait && line.verb != plan::Verb::Press && line.verb != plan::Verb::Order;
    const bool counts = line.until.kind != plan::When::Kind::None && line.until.kind != plan::When::Kind::Time;
    std::string key;
    if (counts) key = waits_for(line);
    else if (sends && !stays(line) && army_for(line).empty()) key = "no_army";
    if (!key.empty()) key = std::to_string(line.number) + key;
    if (key != stall_key_) stall_key_ = key, stall_since_ = now;
    if (key.empty() || now - stall_since_ < kStall) return;
    stall_since_ = now + kAgain - kStall;
    stall(line);
}

void PlanHand::stall(const plan::Line& line) const {
    const Ids army = army_for(line);
    const bool sends = line.verb != plan::Verb::Wait && line.verb != plan::Verb::Press && line.verb != plan::Verb::Order;
    std::string text = line.text;
    std::replace(text.begin(), text.end(), ' ', '_');
    say("stall line=" + std::to_string(line.number) + " text=" + text + " for=" + std::to_string((game_.world().tick() - begun_) / sim::World::kTicksPerSecond) + waits_for(line) +
        (sends && army.empty() ? " reason=no_army" : "") + troubles(&line));
    for (const plan::Line& duty : duties_) {
        const bool pays = duty.verb == plan::Verb::Train || duty.verb == plan::Verb::Build || duty.verb == plan::Verb::Supply;
        if (!pays) continue;
        int have = 0;
        for (const sim::Unit& u : game_.world().units()) have += u.alive && u.player == game_.human_player() && u.catalog_id == duty.goal.which.type;
        const int want = duty.verb == plan::Verb::Supply ? 0 : duty.amount >= 0 ? int(duty.amount) : duty.verb == plan::Verb::Build ? 1 : 0;
        if (want > 0 && have >= want) continue;
        const std::string why = why_not(duty);
        if (why.empty() || why == "open") continue;
        say("stall duty=" + std::to_string(duty.number) + " makes=" + duty.goal.which.type + " have=" + std::to_string(have) + (want > 0 ? "/" + std::to_string(want) : "") + " lacks=" + why);
    }
}

}
