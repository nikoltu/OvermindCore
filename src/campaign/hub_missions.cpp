#include "omc/campaign/hub_missions.hpp"

namespace omc::campaign {

HubMissionCard HubMissionBoard::card(const MissionId& id) const {
    HubMissionCard c;
    c.info = f_.mission(id);
    c.extra = d_.mission(id);
    if (!c.info || !c.info->mission) return c;
    const CompletedSet done = s_.completed();
    const MissionNode* n = f_.find(id);
    const auto rec = s_.missions.find(id);
    c.replay = rec != s_.missions.end();
    c.best_difficulty = c.replay ? rec->second.best_difficulty : 0;
    if (n) {
        c.uncertain = !n->unmodelled.empty();
        bool any = false;
        for (const MissionId& p : n->prereqs) {
            if (done.count(p)) any = true;
            else c.waits_for.push_back(p);
        }
        if (c.replay || (n->prereqs_any && any)) c.waits_for.clear();
    }
    if (c.info->map_path.empty()) c.state = HubMissionState::NotInstalled;
    else if (c.replay) c.state = HubMissionState::Finished;
    else if (f_.locked_by_branch_sibling(id, done)) c.state = HubMissionState::BranchClosed;
    else if (f_.available(id, done)) c.state = HubMissionState::Open;
    c.can_start = c.state == HubMissionState::Open || (c.state == HubMissionState::Finished && (!c.extra || c.extra->replay));
    c.unseen = c.state == HubMissionState::Open && !s_.seen.count("mission/" + id);
    if (c.extra)
        for (const HubReward& r : c.extra->rewards) {
            const bool paid = s_.paid.count(r.id) != 0;
            c.rewards.push_back({&r, paid, !paid && (!c.replay || r.on_replay)});
        }
    return c;
}

std::vector<HubMissionCard> HubMissionBoard::cards() const {
    std::vector<HubMissionCard> out;
    for (const MissionInfo& m : f_.missions)
        if (m.mission) out.push_back(card(m.id));
    return out;
}

MissionId HubMissionBoard::suggested() const {
    for (const MissionInfo& m : f_.missions)
        if (m.mission && card(m.id).state == HubMissionState::Open) return m.id;
    return {};
}

bool HubMissionBoard::all_finished() const {
    bool any = false;
    for (const HubMissionCard& c : cards()) {
        if (c.state == HubMissionState::Open || c.state == HubMissionState::Locked) return false;
        any = any || c.state == HubMissionState::Finished;
    }
    return any;
}

bool HubStartWindow::open(const MissionId& id) {
    if (!HubMissionBoard(d_, f_, s_).can_start(id)) return false;
    mission_ = id;
    level_ = s_.difficulty >= 1 && s_.difficulty <= d_.difficulties ? s_.difficulty : d_.default_difficulty;
    s_.seen.insert("mission/" + id);
    return true;
}

bool HubStartWindow::set_difficulty(int level) {
    if (!is_open() || level < 1 || level > d_.difficulties) return false;
    level_ = level;
    return true;
}

bool HubStartWindow::start(HubRun& run) {
    if (!is_open() || s_.run.active() || level_ < 1) return false;
    const HubMissionCard c = card();
    if (!c.can_start) return false;
    s_.difficulty = level_;
    s_.run.id = s_.next_run++;
    s_.run.mission = mission_;
    s_.run.difficulty = level_;
    s_.run.replay = c.replay;
    run = s_.run;
    mission_.clear();
    return true;
}

}
