#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/core/fixed.hpp"

namespace omc::sim {

inline constexpr const char* kDeathKindNames[] = {"Normal",     "Blast",      "Disintegrate", "Fire",    "Eviscerate",
                                                  "Silentkill", "Squish",     "Electrocute",  "Eat",     "Remove",
                                                  "Timeout",    "Salvage"};
inline std::uint8_t death_code_of(const std::string& name) {
    for (std::uint8_t i = 0; i < sizeof(kDeathKindNames) / sizeof(kDeathKindNames[0]); ++i)
        if (name == kDeathKindNames[i]) return i;
    return 0;
}
inline const char* death_name_of(std::uint8_t code) {
    return code < sizeof(kDeathKindNames) / sizeof(kDeathKindNames[0]) ? kDeathKindNames[code] : "Normal";
}

inline constexpr std::int32_t kAlways = 4096;

struct FreeShot {
    Fixed timer{}, total{}, damage{}, bonus{}, armor{}, speed{}, reach{}, backswing{};
    std::uint32_t target = 0xFFFFFFFFu, attr = 0;
    std::int32_t hits = 1;
    std::uint8_t slot = 0;
};

struct BehaviorSwitch {
    std::vector<std::uint32_t> class_off, link_off, link_on;
};

struct BehaviorSwitches {
    std::unordered_map<std::uint32_t, BehaviorSwitch> rules;
    std::unordered_map<std::uint32_t, std::uint32_t> classes;
};

using CargoBehaviorOf = std::function<std::int32_t(const std::string& transport_type)>;

}
