#pragma once

#include <functional>
#include <vector>

#include "omc/app/match_result.hpp"

namespace omc::app {

enum class LeaveRoad { Menu, Result, ScorePage };

bool leave_result_old();
bool leave_dialog_old();
bool undecided_result_old();
bool leave_watch_old();
bool menu_under_old();
bool menu_close_old();
bool menu_time_old();
LeaveRoad leave_road(bool replay, MatchResult::Outcome outcome);

enum class EndGameChoice { None, Abort, Restart, QuitCampaign };
struct EndGamePage {
    std::function<void(EndGameChoice)> choose;
    bool open = false, turned = false, listing = false;
    int level = 0;
    void turn(bool on) {
        open = on;
        listing = false;
        turned = true;
    }
};
enum class LostRow { Options, Load, Restart, Abort, QuitCampaign };

bool defeat_retry_old();
bool result_bar_old();
bool side_map_leads_back(bool campaign_active, bool campaign_mission, bool replay, bool room);
bool offers_end_game(bool campaign_mission, bool replay, bool room);
std::vector<LostRow> lost_mission_rows(MatchResult::Outcome outcome, bool campaign_mission);

}
