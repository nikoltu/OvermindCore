#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace omc::sim {

class SimulationRuleset {
public:
    using Entry = std::pair<std::string, std::string>;

    static SimulationRuleset from_pairs(const std::vector<Entry>& variables);
    static SimulationRuleset from_environment();
    static bool is_gameplay_name(const std::string& name);

    const std::vector<Entry>& entries() const { return entries_; }
    bool empty() const { return entries_.empty(); }
    uint64_t hash() const;
    std::string dump() const;

private:
    std::vector<Entry> entries_;
};

}
