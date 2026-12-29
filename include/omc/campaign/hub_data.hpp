#pragma once

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "omc/campaign/hub_state.hpp"

namespace omc::campaign {

inline constexpr int kHubDataVersion = 1;

struct HubCond {
    enum class Kind { All, Any, Not, Mission, Missions, Arcs, Owned, Choice, Seen, Value, Balance, Earned };
    Kind kind = Kind::All;
    std::string id;
    std::string is;
    std::int64_t min = std::numeric_limits<std::int64_t>::min();
    std::int64_t max = std::numeric_limits<std::int64_t>::max();
    std::vector<HubCond> kids;
};

struct HubEffect {
    enum class Kind { Set, Grant };
    Kind kind = Kind::Set;
    std::string id;
    std::int64_t amount = 0;
};

struct HubLine {
    std::string speaker, text, sound;
    std::int64_t length_ms = 0;
    HubCond when;
};

struct HubOption {
    std::string id, text;
    HubCond when;
    std::vector<HubEffect> effects;
};

struct HubContent {
    enum class Kind { Conversation, News, Picture };
    Kind kind = Kind::Conversation;
    std::string id, title, image, movie;
    bool repeat = true;
    HubCond when;
    std::vector<HubLine> lines;
    std::vector<HubOption> options;
    std::vector<HubEffect> effects;
};

struct HubItem {
    std::string id, shop, title, text, image, grants, resource, exclusive;
    std::int64_t cost = 0;
    HubCond when;
};

struct HubTarget {
    enum class Kind { Content, Missions, Shop, Room };
    Kind kind = Kind::Content;
    std::string id;
    HubCond when;
};

struct HubSpot {
    std::string id, title, model, anchor;
    bool character = false;
    bool newest_first = false;
    HubCond when;
    std::vector<HubTarget> targets;
};

struct HubRoom {
    std::string id, title, scene;
    HubCond when;
    std::vector<HubSpot> spots;
};

struct HubObjective {
    std::string id, text;
    bool primary = true;
};

struct HubReward {
    std::string id, resource, text;
    std::int64_t amount = 0;
    bool claimed_only = false;
    bool on_replay = false;
};

struct HubMission {
    MissionId id;
    std::string contact, briefing, tech_title, tech_text;
    MissionId next;
    bool skip_hub = false;
    bool last = false;
    bool replay = true;
    std::vector<HubObjective> objectives;
    std::vector<HubReward> rewards;
};

struct HubData {
    std::string campaign;
    std::string start;
    int difficulties = 0;
    int default_difficulty = 0;
    HubCond open;
    std::vector<HubRoom> rooms;
    std::vector<HubContent> contents;
    std::vector<HubItem> items;
    std::vector<HubMission> missions;

    const HubRoom* room(const std::string& id) const;
    const HubContent* content(const std::string& id) const;
    const HubItem* item(const std::string& id) const;
    const HubMission* mission(const MissionId& id) const;
};

struct HubLoad {
    HubData data;
    std::vector<std::string> errors;
    bool ok() const { return errors.empty(); }
};

HubLoad load_hub_xml(const std::string& xml);
std::vector<std::string> check_hub_missions(const HubData& data, const CampaignFlow& flow);
bool hub_true(const HubCond& c, const HubState& state, const CampaignFlow& flow);

}
