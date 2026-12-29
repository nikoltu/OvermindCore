#include "omc/campaign/hub_state.hpp"

#include <limits>
#include <tuple>

namespace omc::campaign {

namespace {

std::int64_t at_or_zero(const std::map<std::string, std::int64_t>& m, const std::string& key) {
    const auto it = m.find(key);
    return it == m.end() ? 0 : it->second;
}

}

CompletedSet HubState::completed() const {
    CompletedSet out;
    for (const auto& kv : missions) out.insert(kv.first);
    return out;
}

std::int64_t HubState::amount(const std::string& resource) const { return at_or_zero(balance, resource); }

std::int64_t HubState::total(const std::string& resource) const { return at_or_zero(earned, resource); }

bool HubState::grant(const std::string& resource, std::int64_t n) {
    constexpr std::int64_t kMost = std::numeric_limits<std::int64_t>::max();
    if (resource.empty() || n < 0 || amount(resource) > kMost - n || total(resource) > kMost - n) return false;
    balance[resource] += n;
    earned[resource] += n;
    return true;
}

bool HubState::spend(const std::string& resource, std::int64_t n) {
    if (n < 0 || amount(resource) < n) return false;
    if (n > 0) balance[resource] -= n;
    return true;
}

bool HubState::operator==(const HubState& o) const {
    const auto all = [](const HubState& s) {
        return std::tie(s.campaign, s.missions, s.balance, s.earned, s.owned, s.paid, s.seen, s.choices, s.values, s.room, s.difficulty,
                        s.next_run, s.run);
    };
    return all(*this) == all(o);
}

}
