#include "omc/net/drop_vote.hpp"

#include <algorithm>
#include <utility>

#include "byte_codec.hpp"

namespace omc::net {

namespace {

constexpr double kLongestLagMs = 4.0e9;

uint8_t bit(std::size_t player) { return uint8_t(1u << player); }

int32_t count_bits(uint8_t v) {
    int32_t n = 0;
    for (; v; v = uint8_t(v & (v - 1))) ++n;
    return n;
}

}

int32_t VoteCase::needed() const { return count_bits(voters) / 2 + 1; }

int32_t VoteCase::in_favour() const { return count_bits(uint8_t(drop & voters)); }

bool VoteCase::passes() const { return open && in_favour() >= needed(); }

bool VoteCase::may_vote(int32_t player) const {
    return player >= 0 && std::size_t(player) < kMaxVoters && (voters & bit(std::size_t(player))) != 0;
}

bool VoteCase::operator==(const VoteCase& o) const {
    return accused == o.accused && round == o.round && lag_ms == o.lag_ms && open == o.open && voters == o.voters &&
           drop == o.drop && wait == o.wait;
}

DropVote::DropVote(DropVoteConfig cfg, const std::vector<int32_t>& humans) : cfg_(cfg) {
    for (const int32_t p : humans)
        if (p >= 0 && std::size_t(p) < kMaxVoters) players_[std::size_t(p)].present = true;
}

bool DropVote::present(int32_t player) const {
    return player >= 0 && std::size_t(player) < kMaxVoters && players_[std::size_t(player)].present;
}

void DropVote::observe(int32_t player, double lag_ms, double now_ms) {
    if (!present(player)) return;
    Entry& e = players_[std::size_t(player)];
    e.lag_ms = std::max(0.0, std::min(lag_ms, kLongestLagMs));
    e.open = lag_ms >= cfg_.open_ms;
    if (e.open) {
        if (e.round == 0) e.round = next_round_++;
        e.late_at = now_ms;
    } else if (e.round != 0 && now_ms - e.late_at >= cfg_.clear_ms) {
        e.round = 0;
        e.drop = e.wait = 0;
    }
}

VoteCase DropVote::view(std::size_t player) const {
    const Entry& e = players_[player];
    VoteCase c;
    c.accused = uint8_t(player);
    c.round = e.round;
    c.lag_ms = uint32_t(e.lag_ms);
    c.open = e.open;
    for (std::size_t p = 0; p < kMaxVoters; ++p)
        if (p != player && players_[p].present && !players_[p].away && !players_[p].open) c.voters = uint8_t(c.voters | bit(p));
    c.drop = uint8_t(e.drop & c.voters);
    c.wait = uint8_t(e.wait & c.voters);
    return c;
}

std::vector<VoteCase> DropVote::cases() const {
    std::vector<VoteCase> out;
    for (std::size_t p = 0; p < kMaxVoters; ++p)
        if (players_[p].present && players_[p].round != 0) out.push_back(view(p));
    return out;
}

CastResult DropVote::cast(int32_t voter, const VoteCast& v) {
    if (!present(int32_t(v.accused)) || v.round == 0 || players_[v.accused].round != v.round) return CastResult::NoCase;
    if (!view(v.accused).may_vote(voter)) return CastResult::NotAVoter;
    Entry& e = players_[v.accused];
    const uint8_t mine = bit(std::size_t(voter));
    uint8_t& side = v.drop ? e.drop : e.wait;
    uint8_t& other = v.drop ? e.wait : e.drop;
    if (side & mine) return CastResult::Unchanged;
    side = uint8_t(side | mine);
    other = uint8_t(other & ~mine);
    return CastResult::Counted;
}

void DropVote::set_away(int32_t player, bool away) {
    if (present(player)) players_[std::size_t(player)].away = away;
}

void DropVote::remove(int32_t player) {
    if (present(player)) players_[std::size_t(player)] = Entry{};
}

std::vector<int32_t> DropVote::take_decided() {
    std::vector<int32_t> out;
    for (const VoteCase& c : cases())
        if (c.passes()) out.push_back(int32_t(c.accused));
    for (const int32_t p : out) remove(p);
    return out;
}

std::vector<uint8_t> encode_vote_cast(const VoteCast& v) {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u8(v.accused);
    w.u32(v.round);
    w.u8(v.drop ? 1 : 0);
    return o;
}

bool decode_vote_cast(const std::vector<uint8_t>& body, VoteCast& out) {
    ByteReader r = reader_over(body);
    VoteCast v;
    v.accused = r.u8();
    v.round = r.u32();
    v.drop = r.flag();
    if (!r.ok || r.p != r.end || v.accused >= kMaxVoters || v.round == 0) return false;
    out = v;
    return true;
}

std::vector<uint8_t> encode_vote_cases(const std::vector<VoteCase>& cases) {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    const std::size_t n = std::min(cases.size(), kMaxVoters);
    w.u8(uint8_t(n));
    for (std::size_t i = 0; i < n; ++i) {
        const VoteCase& c = cases[i];
        w.u8(c.accused);
        w.u32(c.round);
        w.u32(c.lag_ms);
        w.u8(c.open ? 1 : 0);
        w.u8(c.voters);
        w.u8(c.drop);
        w.u8(c.wait);
    }
    return o;
}

bool decode_vote_cases(const std::vector<uint8_t>& body, std::vector<VoteCase>& out) {
    ByteReader r = reader_over(body);
    const std::size_t n = r.u8();
    if (n > kMaxVoters) return false;
    std::vector<VoteCase> cases;
    for (std::size_t i = 0; i < n && r.ok; ++i) {
        VoteCase c;
        c.accused = r.u8();
        c.round = r.u32();
        c.lag_ms = r.u32();
        c.open = r.flag();
        c.voters = r.u8();
        c.drop = r.u8();
        c.wait = r.u8();
        if (c.accused >= kMaxVoters || c.round == 0) return false;
        if (c.may_vote(int32_t(c.accused)) || (c.drop & c.wait) != 0 || ((c.drop | c.wait) & ~c.voters) != 0) return false;
        if (!cases.empty() && c.accused <= cases.back().accused) return false;
        cases.push_back(c);
    }
    if (!r.ok || r.p != r.end) return false;
    out = std::move(cases);
    return true;
}

}
