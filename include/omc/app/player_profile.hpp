#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/match_result.hpp"
#include "omc/app/melee.hpp"
#include "omc/app/profile_data.hpp"

namespace omc::app {

class ShellSettings;

struct MatchEntry {
    long long when = 0;
    std::string type, result, map;
    char race = 0;
    std::string allies, foes;
    int tier = 0;
    long long ticks = 0;

    bool one_on_one() const { return allies.empty() && foes.size() == 1; }
    bool with_allies() const { return !allies.empty(); }
    bool campaign() const { return type == "Campaign"; }
};

std::string encode_match(const MatchEntry& e);
bool decode_match(const std::string& line, MatchEntry& out);
MatchEntry match_from_record(const MatchRecord& r);

bool match_entry_from_slots(const std::vector<MeleeSlot>& slots, int human, const std::function<int(int)>& alliance, MatchResult::Outcome outcome,
                            int default_tier, MatchEntry& out);

class MatchHistory {
public:
    void open(const std::string& path);
    void adopt(std::vector<MatchEntry> entries);
    bool import(std::vector<MatchEntry> entries);
    bool append(const MatchEntry& e);

    const std::vector<MatchEntry>& entries() const { return entries_; }
    bool file_present() const { return present_; }
    int damaged_lines() const { return damaged_; }
    std::size_t unsaved() const { return unsaved_.size(); }
    std::uint64_t revision() const { return revision_; }

private:
    void reload();

    std::string path_;
    std::vector<MatchEntry> entries_;
    std::vector<std::string> unsaved_;
    std::uintmax_t bytes_ = 0;
    std::uint64_t revision_ = 0;
    int damaged_ = 0;
    bool present_ = false;
};

struct MatchTally {
    int played = 0, wins = 0, losses = 0, draws = 0;
    long long ticks = 0;
    void add(const MatchEntry& e);
    std::string win_rate() const;
};

struct MatchFilter {
    enum class Mode { All, OneOnOne, Team };
    Mode mode = Mode::All;
    bool campaign = true;
    std::string type;
    bool accepts(const MatchEntry& e) const;
};

struct MatchStats {
    MatchTally total;
    MatchTally race[3];
    MatchTally versus[3][3];
    std::vector<std::pair<std::string, MatchTally>> maps;
    int best_streak = 0;
};

int race_index(char letter);
MatchStats match_stats(const std::vector<MatchEntry>& entries, const MatchFilter& filter);

void set_match_history_path(const std::string& path);
bool match_history_file_active();
const MatchHistory& match_history(ShellSettings& settings);
bool save_match(ShellSettings& settings, const MatchEntry& e);

}
