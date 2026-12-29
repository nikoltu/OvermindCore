#pragma once

#include <functional>
#include <set>
#include <string>
#include <vector>

#include "omc/campaign/hub_missions.hpp"
#include "omc/campaign/hub_model.hpp"

namespace omc::campaign {

enum class HubStep { Menu, Hub, StartWindow, Loading, Mission, Victory, Defeat, Ending };

struct HubResult {
    HubRun run;
    bool victory = false;
    bool first_win = false;
    bool saved = false;
    std::vector<HubReward> paid;
    MissionId next;
    HubStep after = HubStep::Menu;
};

const MissionInfo* mission_of_map(const CampaignFlow& flow, const std::string& map);

class HubFlow {
public:
    using Save = std::function<bool(const HubState&)>;

    HubFlow(const HubData& data, const CampaignFlow& flow, HubState& state, Save save);

    HubStep step() const { return step_; }
    HubModel& hub() { return hub_; }
    HubMissionBoard board() const { return HubMissionBoard(d_, f_, s_); }
    HubStartWindow& window() { return window_; }
    const HubResult& result() const { return result_; }
    const HubRun& run() const { return s_.run; }
    bool unsaved() const { return unsaved_; }

    bool enter();
    bool choose(const MissionId& id);
    bool back();
    bool start();
    bool loaded(std::uint64_t run, bool ok);
    bool finish(std::uint64_t run, bool victory, const std::set<std::string>& claims = {}, const std::string& next_map = std::string());
    bool abandon(std::uint64_t run);
    bool restart();
    bool resume(const MissionId& id, int difficulty);
    bool proceed();
    bool save();
    void leave();

private:
    const HubData& d_;
    const CampaignFlow& f_;
    HubState& s_;
    Save save_;
    HubModel hub_;
    HubStartWindow window_;
    HubStep step_ = HubStep::Menu;
    HubStep opened_from_ = HubStep::Menu;
    HubResult result_;
    bool unsaved_ = false;

    void home();
    void begin(const MissionId& id, int difficulty);
    void plan(const std::string& next_map);
};

}
