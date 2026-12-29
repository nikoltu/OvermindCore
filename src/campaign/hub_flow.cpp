#include "omc/campaign/hub_flow.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

namespace omc::campaign {

namespace {

std::string plain(std::string s) {
    for (char& c : s) c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

std::string stem(const std::string& path) {
    const std::size_t slash = path.rfind('/');
    std::string s = slash == std::string::npos ? path : path.substr(slash + 1);
    const std::size_t dot = s.rfind('.');
    return dot == std::string::npos ? s : s.substr(0, dot);
}

}

const MissionInfo* mission_of_map(const CampaignFlow& flow, const std::string& map) {
    const std::string want = plain(map);
    if (want.empty()) return nullptr;
    for (const MissionInfo& m : flow.missions)
        if (!m.map_path.empty() && plain(m.map_path) == want) return &m;
    const MissionInfo* hit = nullptr;
    for (const MissionInfo& m : flow.missions) {
        if (m.map_name.empty() || stem(plain(m.map_name)) != stem(want)) continue;
        if (hit) return nullptr;
        hit = &m;
    }
    return hit;
}

HubFlow::HubFlow(const HubData& data, const CampaignFlow& flow, HubState& state, Save save)
    : d_(data), f_(flow), s_(state), save_(std::move(save)), hub_(data, flow, state), window_(data, flow, state) {}

bool HubFlow::save() {
    unsaved_ = !(save_ && save_(s_));
    return !unsaved_;
}

void HubFlow::home() {
    window_.back();
    step_ = hub_.enter() ? HubStep::Hub : HubStep::Menu;
}

void HubFlow::leave() {
    if (s_.run.active()) s_.run = {};
    window_.back();
    step_ = HubStep::Menu;
    save();
}

bool HubFlow::enter() {
    if (step_ != HubStep::Menu) return false;
    if (s_.run.active()) {
        s_.run = {};
        save();
    }
    home();
    return step_ == HubStep::Hub || choose(board().suggested());
}

bool HubFlow::choose(const MissionId& id) {
    if (step_ != HubStep::Menu && step_ != HubStep::Hub) return false;
    if (!window_.open(id)) return false;
    opened_from_ = step_;
    step_ = HubStep::StartWindow;
    return true;
}

bool HubFlow::back() {
    if (step_ != HubStep::StartWindow) return false;
    window_.back();
    step_ = opened_from_;
    return true;
}

bool HubFlow::start() {
    HubRun run;
    if (step_ != HubStep::StartWindow || !window_.start(run)) return false;
    step_ = HubStep::Loading;
    save();
    return true;
}

bool HubFlow::loaded(std::uint64_t run, bool ok) {
    if (step_ != HubStep::Loading || !run || run != s_.run.id) return false;
    if (ok) {
        step_ = HubStep::Mission;
        return true;
    }
    const MissionId id = s_.run.mission;
    s_.run = {};
    save();
    home();
    choose(id);
    return true;
}

void HubFlow::plan(const std::string& next_map) {
    HubResult& r = result_;
    const bool hub = hub_.open() && !hub_.rooms().empty();
    r.next.clear();
    r.after = hub ? HubStep::Hub : HubStep::Menu;
    if (!r.victory) {
        if (!hub) {
            r.next = r.run.mission;
            r.after = HubStep::StartWindow;
        }
        return;
    }
    if (r.run.replay) return;
    const HubMission* extra = d_.mission(r.run.mission);
    const HubMissionBoard b = board();
    const auto open = [&b](const MissionId& id) { return !id.empty() && b.card(id).state == HubMissionState::Open; };
    if (extra && extra->last) {
        r.after = HubStep::Ending;
        return;
    }
    const auto go = [&r](const MissionId& id) {
        r.next = id;
        r.after = HubStep::StartWindow;
    };
    if (extra && extra->skip_hub && open(extra->next)) return go(extra->next);
    if (const MissionInfo* m = mission_of_map(f_, next_map)) {
        if (m->mission && open(m->id)) return go(m->id);
    }
    if (hub) return;
    if (const MissionId id = b.suggested(); !id.empty()) return go(id);
    if (b.all_finished()) r.after = HubStep::Ending;
}

bool HubFlow::finish(std::uint64_t run, bool victory, const std::set<std::string>& claims, const std::string& next_map) {
    if (step_ != HubStep::Mission || !run || run != s_.run.id) return false;
    result_ = {};
    result_.run = s_.run;
    result_.victory = victory;
    const HubRun now = std::exchange(s_.run, HubRun{});
    const bool known = s_.finished(now.mission);
    if (victory && (known || !now.replay)) {
        result_.first_win = !known;
        if (const HubMission* m = d_.mission(now.mission))
            for (const HubReward& r : m->rewards) {
                if (s_.paid.count(r.id) || (known && !r.on_replay) || (r.claimed_only && !claims.count(r.id))) continue;
                if (!s_.grant(r.resource, r.amount)) continue;
                s_.paid.insert(r.id);
                result_.paid.push_back(r);
            }
        HubMissionRecord& rec = s_.missions[now.mission];
        rec.best_difficulty = std::max(rec.best_difficulty, now.difficulty);
        ++rec.wins;
    }
    step_ = victory ? HubStep::Victory : HubStep::Defeat;
    plan(next_map);
    result_.saved = save();
    return true;
}

bool HubFlow::abandon(std::uint64_t run) {
    if ((step_ != HubStep::Loading && step_ != HubStep::Mission) || !run || run != s_.run.id) return false;
    s_.run = {};
    home();
    save();
    return true;
}

void HubFlow::begin(const MissionId& id, int difficulty) {
    const bool closed = !s_.finished(id) && f_.locked_by_branch_sibling(id, s_.completed());
    window_.back();
    s_.run = HubRun{s_.next_run++, id, difficulty, s_.finished(id) || closed};
    step_ = HubStep::Loading;
    save();
}

bool HubFlow::restart() {
    if (step_ != HubStep::Defeat && step_ != HubStep::Mission) return false;
    const HubRun last = step_ == HubStep::Defeat ? result_.run : s_.run;
    begin(last.mission, last.difficulty);
    return true;
}

bool HubFlow::resume(const MissionId& id, int difficulty) {
    const MissionInfo* m = f_.mission(id);
    if (!m || !m->mission || m->map_path.empty() || difficulty < 0 || difficulty > d_.difficulties) return false;
    begin(id, difficulty);
    return true;
}

bool HubFlow::proceed() {
    if (step_ == HubStep::Ending) {
        home();
        save();
        return true;
    }
    if (step_ != HubStep::Victory && step_ != HubStep::Defeat) return false;
    if (result_.after == HubStep::Ending) {
        step_ = HubStep::Ending;
        return true;
    }
    home();
    if (result_.after == HubStep::StartWindow) choose(result_.next);
    save();
    return true;
}

}
