#include "omc/net/seats.hpp"

#include <algorithm>

#include "omc/ai/difficulty.hpp"

namespace omc::net {

namespace {

bool seated(const LobbySlot& s) {
    return s.controller == SlotController::Human || s.controller == SlotController::Ai;
}

SeatFault check_slots(const LobbyState& s, const SeatRules& rules) {
    if (s.slots.empty() || s.slots.size() > kMaxLobbySlots) return SeatFault::BadSlotCount;
    if (s.observers != 0) return SeatFault::ObserversReserved;
    std::size_t used = 0;
    for (const LobbySlot& x : s.slots) {
        if (!seated(x)) continue;
        ++used;
        if (x.team < -1 || x.team >= int8_t(kMaxLobbySlots)) return SeatFault::BadTeam;
        if (x.controller == SlotController::Ai && (x.difficulty == 0 || x.difficulty > uint8_t(ai::Difficulty::Elite)))
            return SeatFault::BadDifficulty;
    }
    if (used == 0) return SeatFault::NobodySeated;
    return used > rules.map_starts ? SeatFault::MapTooSmall : SeatFault::None;
}

void settle_colours(std::vector<Seat>& seats, uint8_t colours) {
    const std::size_t limit = std::max<std::size_t>(colours, kMaxLobbySlots);
    std::array<bool, 256> used{};
    for (Seat& s : seats) {
        if (s.colour >= limit || used[s.colour]) s.colour = kNoColour;
        else used[s.colour] = true;
    }
    std::size_t next = 0;
    for (Seat& s : seats) {
        if (s.colour != kNoColour) continue;
        while (used[next]) ++next;
        s.colour = uint8_t(next);
        used[next] = true;
    }
}

std::size_t settle_teams(std::vector<Seat>& seats) {
    std::array<std::size_t, kMaxLobbySlots> members{};
    for (const Seat& s : seats)
        if (s.team >= 0) ++members[std::size_t(s.team)];
    std::size_t sides = 0;
    for (Seat& s : seats) {
        if (s.team >= 0 && members[std::size_t(s.team)] < 2) s.team = -1;
        if (s.team < 0) ++sides;
    }
    for (const std::size_t n : members) sides += n > 1 ? 1 : 0;
    return sides;
}

}

bool Seat::operator==(const Seat& o) const {
    return slot == o.slot && computer == o.computer && name == o.name && race == o.race && team == o.team &&
           colour == o.colour && difficulty == o.difficulty;
}

int32_t SeatPlan::player_of(std::size_t slot) const {
    for (std::size_t p = 0; p < seats.size(); ++p)
        if (seats[p].slot == slot) return int32_t(p);
    return -1;
}

std::vector<int32_t> SeatPlan::humans() const {
    std::vector<int32_t> out;
    for (std::size_t p = 0; p < seats.size(); ++p)
        if (!seats[p].computer) out.push_back(int32_t(p));
    return out;
}

bool SeatPlan::allied(std::size_t a, std::size_t b) const {
    if (a >= seats.size() || b >= seats.size()) return false;
    return a == b || (seats[a].team >= 0 && seats[a].team == seats[b].team);
}

std::array<int, 16> SeatPlan::team_slots() const {
    std::array<int, 16> out;
    out.fill(-1);
    for (std::size_t p = 0; p < seats.size() && p < out.size(); ++p) out[p] = int(seats[p].colour) + 1;
    return out;
}

SeatPlan plan_seats(const LobbyState& s, const SeatRules& rules) {
    SeatPlan plan;
    plan.fault = check_slots(s, rules);
    if (plan.fault != SeatFault::None) return plan;
    for (std::size_t i = 0; i < s.slots.size(); ++i) {
        const LobbySlot& x = s.slots[i];
        if (!seated(x)) continue;
        Seat seat;
        seat.slot = uint8_t(i);
        seat.computer = x.controller == SlotController::Ai;
        seat.name = x.name;
        seat.race = x.race;
        seat.team = x.team;
        seat.colour = x.colour;
        seat.difficulty = seat.computer ? x.difficulty : uint8_t(0);
        plan.seats.push_back(std::move(seat));
    }
    settle_colours(plan.seats, rules.colours);
    plan.sides = settle_teams(plan.seats);
    if (plan.sides < rules.min_sides) {
        plan.fault = SeatFault::TooFewSides;
        plan.seats.clear();
    }
    return plan;
}

}
