#pragma once

#include <map>
#include <string>
#include <vector>

namespace omc::sim {
class World;
}

namespace omc::app {

enum class ScorePage { Ladder, Experience, Performance, Summary, Units, BuildOrder, Graphs, Count };

struct ScorePageInfo {
    const char* button;
    const char* own_text;
    bool ranked;
};

const ScorePageInfo& score_page_info(ScorePage p);

struct UnitTally {
    int made[2] = {0, 0};
    int lost[2] = {0, 0};
};

std::map<std::string, UnitTally> tally_units(const sim::World& w, int own = 0, int rival = 1);
std::string clean_file_name(const std::string& raw);
bool rename_recording(std::string& path, const std::string& name);

}
