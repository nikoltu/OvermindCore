#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/mission_overlay.hpp"
#include "omc/app/shell_widgets.hpp"
#include "omc/campaign/flow.hpp"

namespace omc::app::shell {

struct ShellCtx;

struct MissionArchiveArt {
    std::map<campaign::MissionId, std::string> icons;
    std::map<std::string, std::vector<std::string>> achievements;
};

struct MissionArchiveRow {
    campaign::MissionId id;
    bool done = false, playable = false;
};

MissionArchiveArt mission_archive_art(std::vector<std::string> scripts);
std::vector<MissionArchiveRow> mission_archive_rows(const campaign::CampaignFlow& flow, const campaign::CompletedSet& done,
                                                    const std::vector<CampaignRecord>& records);
std::pair<int, int> mission_archive_count(const campaign::CampaignFlow& flow, const campaign::CompletedSet& done);
std::string mission_time_text(int seconds);

bool mission_archive_old();
bool screen_mission_archive(Ui& ui, ShellCtx& ctx);

}
