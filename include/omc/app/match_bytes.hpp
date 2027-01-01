#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace omc::app {

class MeleeGame;
class MissionMatch;

struct MatchBytes {
    struct Held;
    struct Fields;

    static bool on();
    static std::uint64_t start_of(const MeleeGame& game, const MissionMatch& mission);
    static std::vector<std::uint8_t> write(const MeleeGame& game, const MissionMatch& mission, std::string& why);
    static bool read(MeleeGame& game, MissionMatch& mission, const std::vector<std::uint8_t>& bytes);

  private:
    static void see_as_shown(const MeleeGame& game, Held& to);
    static void hold(const MeleeGame& game, const MissionMatch& mission, Held& to);
    static void give(const Held& from, MeleeGame& game, MissionMatch& mission);
};

}
