#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace omc::casc {
class Storage;
}
namespace omc::core {
struct XmlNode;
}
namespace omc::data {
class StringTable;
}

namespace omc::app {

struct AchievementTerm {
    std::string id, compare = "GE", achievement;
    long long quantity = 1;
    bool persist = false;
    bool combined = false;
    bool sum = false;
    std::vector<AchievementTerm> parts;
};

struct AchievementDef {
    std::string id, name, description, category, icon;
    int points = 10;
    bool cloaked = false;
    bool progress = false;
    bool unknown_terms = false;
    int enough = 0;
    std::vector<AchievementTerm> terms;
};

struct AchievementCategory {
    std::string key, name;
    int points = 0, count = 0;
    std::vector<std::string> sub;
};

struct AchievementCount {
    long long have = 0, need = 0;
    bool done = false;
};
AchievementCount achievement_count(const AchievementDef& d, const std::map<std::string, std::int64_t>& counts,
                                   const std::function<bool(const std::string&)>& earned);

class AchievementCatalog {
public:
    void load(const casc::Storage& store);
    void read(const std::vector<core::XmlNode>& achievements, const std::vector<core::XmlNode>& terms, const data::StringTable& strings);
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
