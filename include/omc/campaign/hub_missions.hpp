#pragma once

#include <string>
#include <vector>

#include "omc/campaign/hub_data.hpp"

namespace omc::campaign {

enum class HubMissionState { Open, Finished, Locked, BranchClosed, NotInstalled };

struct HubRewardView {
    const HubReward* reward = nullptr;
    bool paid = false;
    bool payable = false;
};

struct HubMissionCard {
    const MissionInfo* info = nullptr;
    const HubMission* extra = nullptr;
    HubMissionState state = HubMissionState::Locked;
    bool can_start = false;
    bool replay = false;
    bool uncertain = false;
    bool unseen = false;
    int best_difficulty = 0;
    std::vector<MissionId> waits_for;
    std::vector<HubRewardView> rewards;
};

class HubMissionBoard {
public:
    HubMissionBoard(const HubData& data, const CampaignFlow& flow, const HubState& state) : d_(data), f_(flow), s_(state) {}

    HubMissionCard card(const MissionId& id) const;
    std::vector<HubMissionCard> cards() const;
    MissionId suggested() const;
    bool can_start(const MissionId& id) const { return card(id).can_start; }
    bool all_finished() const;

private:
    const HubData& d_;
    const CampaignFlow& f_;
    const HubState& s_;
};

class HubStartWindow {
public:
    HubStartWindow(const HubData& data, const CampaignFlow& flow, HubState& state) : d_(data), f_(flow), s_(state) {}

    bool open(const MissionId& id);
    bool is_open() const { return !mission_.empty(); }
    const MissionId& mission() const { return mission_; }
    HubMissionCard card() const { return HubMissionBoard(d_, f_, s_).card(mission_); }
    int difficulty() const { return level_; }
    bool set_difficulty(int level);
    bool start(HubRun& run);
    void back() { mission_.clear(); }

private:
    const HubData& d_;
    const CampaignFlow& f_;
    HubState& s_;
    MissionId mission_;
    int level_ = 0;
};

}
