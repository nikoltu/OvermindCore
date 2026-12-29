#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace omc::casc {
class Storage;
}

namespace omc::campaign {

double ogg_seconds(const std::vector<std::uint8_t>& ogg);

class SoundLengths {
  public:
    SoundLengths(const casc::Storage& store, std::vector<std::string> asset_roots);

    void add_catalog_xml(const std::vector<std::uint8_t>& xml);

    std::vector<std::string> files(const std::string& sound) const;
    double seconds(const std::string& sound, int index);
    std::vector<std::uint8_t> bytes(const std::string& sound, int index) const;

    std::string attr(const std::string& sound, const std::string& name) const {
        const std::string* v = token(sound, name, 0);
        return v ? *v : std::string();
    }

    std::size_t sounds() const { return defs_.size(); }
    std::size_t lookups() const { return lookups_; }
    std::size_t found() const { return found_; }

  private:
    struct Def {
        std::string parent;
        std::vector<std::pair<std::string, std::string>> attrs;
        std::vector<std::pair<std::string, std::string>> tokens;
        std::vector<std::string> files;
        bool has_files = false;
    };
    const casc::Storage& store_;
    std::vector<std::string> roots_;
    std::unordered_map<std::string, Def> defs_;
    std::map<std::string, double> cache_;
    std::size_t lookups_ = 0;
    std::size_t found_ = 0;
    const std::string* token(const std::string& id, const std::string& name, int depth) const;
};

}
