#pragma once

#include <string>

#include "omc/campaign/hub_state.hpp"

namespace omc::campaign {

inline constexpr int kHubProgressVersion = 2;

enum class HubLoadStatus { Fresh, Ok, Migrated, Recovered, Damaged, Newer };

struct HubLoaded {
    HubState state;
    HubLoadStatus status = HubLoadStatus::Fresh;
    bool writable() const { return status != HubLoadStatus::Newer; }
};

std::string hub_progress_text(const HubState& state);
HubLoadStatus parse_hub_progress(const std::string& text, HubState& out);
bool import_mission_list(const std::string& text, const CampaignFlow& flow, HubState& out);

std::string hub_progress_file(const std::string& dir, const std::string& campaign);
HubLoaded load_hub_progress(const std::string& dir, const CampaignFlow& flow, const std::string& old_list = std::string());
bool save_hub_progress(const std::string& dir, const HubState& state);

}
