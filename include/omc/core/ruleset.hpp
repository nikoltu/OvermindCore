#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace omc::core {

enum class RulesetClass : std::uint8_t { Unknown, Rule, Unsure, Diagnostic };

struct RulesetName {
    const char* name;
    RulesetClass kind;
};

const std::vector<RulesetName>& ruleset_names();
RulesetClass ruleset_class(const std::string& name);

class Ruleset {
public:
    using Entry = std::pair<std::string, std::string>;

    static Ruleset from_environment();
    static Ruleset from_pairs(const std::vector<Entry>& variables);
    static std::optional<Ruleset> from_text(const std::string& text);
    static bool is_gameplay_name(const std::string& name);

    const std::vector<Entry>& entries() const { return entries_; }
    bool empty() const { return entries_.empty(); }
    const std::string* value(const std::string& name) const;
    std::string text() const;
    std::string dump() const;
    std::uint64_t hash() const;

    bool operator==(const Ruleset& o) const { return entries_ == o.entries_; }
    bool operator!=(const Ruleset& o) const { return entries_ != o.entries_; }

private:
    void sort_entries();

    std::vector<Entry> entries_;
};

const Ruleset& simulation_ruleset();

std::string explain_ruleset_difference(const Ruleset& mine, const Ruleset& theirs);

}
