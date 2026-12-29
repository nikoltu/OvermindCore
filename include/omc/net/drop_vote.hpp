#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "omc/net/lobby.hpp"

namespace omc::net {

inline constexpr std::size_t kMaxVoters = kMaxLobbySlots;

struct VoteCast {
    uint8_t accused = kNoSlot;
    uint32_t round = 0;
    bool drop = false;
};

struct VoteCase {
    uint8_t accused = kNoSlot;
    uint32_t round = 0;
    uint32_t lag_ms = 0;
    bool open = false;
    uint8_t voters = 0;
    uint8_t drop = 0;
    uint8_t wait = 0;

    int32_t needed() const;
    int32_t in_favour() const;
    bool passes() const;
    bool may_vote(int32_t player) const;
    bool operator==(const VoteCase& o) const;
};

enum class CastResult : uint8_t { Counted, Unchanged, NoCase, NotAVoter };

struct DropVoteConfig {
    double open_ms = 30000.0;
    double clear_ms = 5000.0;
};

class DropVote {
public:
    DropVote(DropVoteConfig cfg, const std::vector<int32_t>& humans);

    void observe(int32_t player, double lag_ms, double now_ms);
    CastResult cast(int32_t voter, const VoteCast& v);
    void set_away(int32_t player, bool away);
    void remove(int32_t player);
    std::vector<int32_t> take_decided();
    std::vector<VoteCase> cases() const;

private:
    struct Entry {
        bool present = false;
        bool away = false;
        uint32_t round = 0;
        bool open = false;
        double lag_ms = 0.0;
        double late_at = 0.0;
        uint8_t drop = 0;
        uint8_t wait = 0;
    };

    bool present(int32_t player) const;
    VoteCase view(std::size_t player) const;

    DropVoteConfig cfg_;
    std::array<Entry, kMaxVoters> players_{};
    uint32_t next_round_ = 1;
};

std::vector<uint8_t> encode_vote_cast(const VoteCast& v);
bool decode_vote_cast(const std::vector<uint8_t>& body, VoteCast& out);
std::vector<uint8_t> encode_vote_cases(const std::vector<VoteCase>& cases);
bool decode_vote_cases(const std::vector<uint8_t>& body, std::vector<VoteCase>& out);

}
