#pragma once

#include <cstdint>
#include <map>
#include <utility>

namespace omc::campaign {

inline constexpr int kPlayers = 16;
using PlayerMask = std::uint32_t;
inline constexpr PlayerMask kAllPlayers = (PlayerMask(1) << kPlayers) - 1;
inline constexpr PlayerMask player_bit(int player) { return player >= 0 && player < kPlayers ? PlayerMask(1) << player : 0; }

template <typename T>
class PerPlayer {
public:
    PerPlayer() = default;
    PerPlayer(T value) : base_(std::move(value)) {}
    const T& of(int player) const {
        const auto it = own_.find(player);
        return it == own_.end() ? base_ : it->second;
    }
    void set(PlayerMask players, const T& value) {
        players &= kAllPlayers;
        if (players == kAllPlayers) {
            base_ = value;
            own_.clear();
            return;
        }
        for (int p = 0; p < kPlayers; ++p)
            if (players & player_bit(p)) own_[p] = value;
    }
    T& base() { return base_; }
    const T& base() const { return base_; }
    std::map<int, T>& own() { return own_; }
    const std::map<int, T>& own() const { return own_; }

private:
    T base_{};
    std::map<int, T> own_;
};

}
