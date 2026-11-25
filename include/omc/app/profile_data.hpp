#pragma once

#include <string>
#include <vector>

namespace omc::casc {
class Storage;
}

namespace omc::app {

struct AchievementDef {
    std::string id, name, description, category, icon;
    int points = 10;
    bool cloaked = false;
};

struct AchievementCategory {
    std::string key, name;
    int points = 0, count = 0;
    std::vector<std::string> sub;
};

class AchievementCatalog {
public:
    void load(const casc::Storage& store);
    bool ready() const { return !defs_.empty(); }
    const std::vector<AchievementDef>& all() const { return defs_; }
    const std::vector<AchievementCategory>& top() const { return top_; }
    const AchievementCategory* category(const std::string& key) const;
    std::vector<const AchievementDef*> in_category(const std::string& key) const;
    std::string category_name(const std::string& key) const;

private:
    std::vector<AchievementDef> defs_;
    std::vector<AchievementCategory> top_, all_cats_;
};

struct MatchRecord {
    long long when = 0;
    std::string type, result, map, players;
};

std::string achievement_date(long long when);

}  // namespace omc::app
