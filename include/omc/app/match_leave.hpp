#pragma once

#include "omc/app/match_result.hpp"

namespace omc::app {

enum class LeaveRoad { Menu, Result, ScorePage };

bool leave_result_old();
bool leave_dialog_old();
bool undecided_result_old();
bool leave_watch_old();
LeaveRoad leave_road(bool replay, MatchResult::Outcome outcome);

}
