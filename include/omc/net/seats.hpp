#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "omc/net/lobby.hpp"

namespace omc::net {

enum class SeatFault : uint8_t {
    None = 0,
    BadSlotCount = 1,
    ObserversReserved = 2,
    NobodySeated = 3,
    MapTooSmall = 4,
    BadTeam = 5,
    BadDifficulty = 6,
    TooFewSides = 7,
};

struct SeatRules {
    std::size_t map_starts = kMaxLobbySlots;
    std::size_t min_sides = 2;
    uint8_t colours = uint8_t(kMaxLobbySlots);
};

struct Seat {
    uint8_t slot = kNoSlot;
    bool computer = false;
    std::string name;
    app::LobbyRace race = app::LobbyRace::Random;
    int8_t team = -1;
    uint8_t colour = kNoColour;
    uint8_t difficulty = 0;

    bool operator==(const Seat& o) const;
};

struct SeatPlan {
    SeatFault fault = SeatFault::None;
    std::size_t sides = 0;
    std::vector<Seat> seats;

    int32_t player_of(std::size_t slot) const;
    std::vector<int32_t> humans() const;
    bool allied(std::size_t a, std::size_t b) const;
    std::array<int, 16> team_slots() const;
};

SeatPlan plan_seats(const LobbyState& s, const SeatRules& rules = {});

}
