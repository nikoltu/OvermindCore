#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "omc/campaign/flow.hpp"

namespace omc::campaign {

struct HubMissionRecord {
    int best_difficulty = 0;
    std::int64_t wins = 0;
    bool operator==(const HubMissionRecord& o) const { return best_difficulty == o.best_difficulty && wins == o.wins; }
};

struct HubRun {
    std::uint64_t id = 0;
    MissionId mission;
    int difficulty = 0;
    bool replay = false;
    bool active() const { return id != 0; }
    bool operator==(const HubRun& o) const {
        return id == o.id && mission == o.mission && difficulty == o.difficulty && replay == o.replay;
    }
};

struct HubState {
    std::string campaign;
    std::map<MissionId, HubMissionRecord> missions;
    std::map<std::string, std::int64_t> balance;
    std::map<std::string, std::int64_t> earned;
    std::set<std::string> owned;
    std::set<std::string> paid;
    std::set<std::string> seen;
    std::map<std::string, std::string> choices;
    std::map<std::string, std::int64_t> values;
    std::string room;
    int difficulty = 0;
    std::uint64_t next_run = 1;
    HubRun run;

    bool finished(const MissionId& id) const { return missions.count(id) != 0; }
    CompletedSet completed() const;
    std::int64_t amount(const std::string& resource) const;
    std::int64_t total(const std::string& resource) const;
    bool grant(const std::string& resource, std::int64_t n);
    bool spend(const std::string& resource, std::int64_t n);
    bool operator==(const HubState& o) const;
    bool operator!=(const HubState& o) const { return !(*this == o); }
};

}
