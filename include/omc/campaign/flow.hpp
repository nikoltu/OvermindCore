#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace omc::casc {
class Storage;
}

namespace omc::data {
class StringTable;
}

namespace omc::campaign {

using MissionId = std::string;
using CompletedSet = std::set<MissionId>;

struct MissionNode {
    MissionId id;
    std::vector<MissionId> prereqs;
    bool prereqs_any = false;
    int32_t gate_count = 0;
    int32_t arc_gate = 0;
    bool always = false;
    std::vector<std::string> unmodelled;
};

struct LoadingText {
    std::string text;
    int x = 0, y = 0, w = 0, h = 0;
    int anchor = 0;
    bool placed() const { return !text.empty() && w > 0 && h > 0; }
};

struct MissionInfo {
    MissionId id;
    std::string map_name;
    std::string map_path;
    std::string title;
    std::string subtitle;
    std::string summary;
    std::string loading_image;
    std::string defeat_image;
    std::string report_image;
    LoadingText loading_text;
    int loading_scale = -1;
    int reward = 0;
    std::vector<std::string> words;
    bool mission = false;
};

struct CampaignFlow {
    std::string name;
    std::string root;
    std::vector<MissionInfo> missions;
    const MissionInfo* mission(const MissionId& id) const;
    std::string title_stem;
    // True when the install holds the campaign package, its story package and its mission maps (map folders shipped
    // in either package; a hidden or missing package drops them).
    bool installed = false;
    std::vector<MissionNode> nodes;
    std::map<MissionId, std::size_t> index;

    std::vector<MissionId> arc_terminals;

    std::vector<std::vector<MissionId>> branches;

    const MissionNode* find(const MissionId& id) const;

    std::size_t count_completed(const CompletedSet& completed) const;
    int32_t arcs_completed(const CompletedSet& completed) const;
    bool locked_by_branch_sibling(const MissionId& id,
                                  const CompletedSet& completed) const;

    bool available(const MissionId& id, const CompletedSet& completed) const;

    std::vector<MissionId> available_missions(const CompletedSet& completed) const;

    std::size_t edge_count() const { return nodes.size(); }
};

CampaignFlow derive_flow(const std::string& name, const std::vector<std::string>& scripts);

std::vector<MissionInfo> mission_records(const std::vector<std::string>& scripts);

bool mission_catalog_old();

std::vector<CampaignFlow> load_campaign_flow(const casc::Storage& store);

std::string campaign_title(const std::vector<CampaignFlow>& flows, std::size_t i, const data::StringTable& text);

}
