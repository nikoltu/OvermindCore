#pragma once

#include <array>
#include <cstdint>

#include "omc/session/replay.hpp"

namespace omc::sim {
class World;
}

namespace omc::app {

enum class PlayerRule : std::int32_t { None = 0, Leave = 1, ShareControl = 2 };

class PlayerRules {
    friend struct MatchBytes;
public:
    static constexpr std::int32_t kPlayers = 32;

    static ClientAction leave_action();
    static ClientAction share_control_action(std::int32_t with, bool on);
    static bool is_rule(const TimedOrder& t) { return t.is_action && t.action.kind == ActionKind::PlayerRule; }

    bool apply(sim::World& w, std::int32_t player, const ClientAction& a);
    bool left(std::int32_t player) const { return known(player) && ((left_ >> player) & 1u) != 0; }
    bool shares_control(std::int32_t owner, std::int32_t with) const {
        return known(owner) && known(with) && ((shared_[std::size_t(owner)] >> with) & 1u) != 0;
    }
    bool controls(const sim::World& w, std::int32_t player, std::int32_t owner) const;
    std::uint64_t mix_into(const sim::World& w, std::uint64_t h) const;

private:
    static bool known(std::int32_t p) { return p >= 0 && p < kPlayers; }

    std::uint32_t left_ = 0;
    std::array<std::uint32_t, std::size_t(kPlayers)> shared_{};
};

}
