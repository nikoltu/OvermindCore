#pragma once

#include <string>
#include <vector>

#include "omc/campaign/hub_data.hpp"

namespace omc::campaign {

enum class HubPick { Ok, Unknown, Locked, Owned, Excluded, TooDear, NeedsOption, NotOpen };

struct HubSpotView {
    const HubSpot* spot = nullptr;
    const HubTarget* target = nullptr;
    bool unseen = false;
};

struct HubItemView {
    const HubItem* item = nullptr;
    HubPick state = HubPick::Ok;
    bool unseen = false;
};

class HubModel {
public:
    HubModel(const HubData& data, const CampaignFlow& flow, HubState& state) : d_(data), f_(flow), s_(state) {}

    bool open() const { return hub_true(d_.open, s_, f_); }
    const HubRoom* enter();
    const HubRoom* room() const;
    std::vector<const HubRoom*> rooms() const;
    HubPick move(const std::string& room);

    std::vector<HubSpotView> spots() const;
    bool room_unseen(const std::string& room) const;

    HubPick click(const std::string& spot, HubTarget& opened);

    std::vector<const HubLine*> lines(const std::string& content) const;
    std::vector<const HubOption*> options(const std::string& content) const;
    HubPick finish(const std::string& content, const std::string& option = std::string());
    bool seen(const std::string& content) const { return s_.seen.count("content/" + content) != 0; }

    std::vector<HubItemView> shop(const std::string& id) const;
    HubPick item_state(const std::string& id) const;
    HubPick buy(const std::string& id);
    std::vector<std::string> grants() const;

    void see_shop(const std::string& id);
    void see_missions();

private:
    const HubData& d_;
    const CampaignFlow& f_;
    HubState& s_;

    bool can(const HubCond& c) const { return hub_true(c, s_, f_); }
    bool target_usable(const HubTarget& t) const;
    bool target_unseen(const HubTarget& t) const;
    const HubTarget* pick(const HubSpot& s) const;
    std::vector<HubSpotView> spots_of(const HubRoom& r) const;
    bool grantable(const std::vector<const std::vector<HubEffect>*>& lists) const;
    void apply(const std::vector<HubEffect>& effects);
};

}
