#pragma once

#include <cstdint>
#include <string>

namespace omc::data {

struct EnumAreaSpec {
    std::string child;
    double radius = 0;
    int max_count = 0;
    bool exclude_target = false;
};

struct VitalChange {
    double life = 0, life_frac = 0, shields = 0, shields_frac = 0, energy = 0, energy_frac = 0;
    bool any = false;
};

enum class SpawnOwner { Caster, Neutral, Target, Source };

struct CreateUnitSpec {
    std::string unit;
    int count = 1;
    std::string spawn_effect;
    double spawn_range = 0;
    SpawnOwner spawn_owner = SpawnOwner::Caster;
};

struct PersistentSpec {
    double amount = 0;
    double radius = 0;
    double period = 0;
    int count = 0;
    int line_count = 0;
    double line_first = 0;
    double line_last = 0;
    double line_step = 0;
    bool line_from_source = false;
    std::uint8_t affiliation = 0;
    bool excludes_structure = false;
    std::uint8_t rocks = 0;
};

struct AirLift {
    double height = 0, up = 0, down = 0;
};

}
