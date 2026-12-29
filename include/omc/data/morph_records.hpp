#pragma once

#include <string>
#include <vector>

namespace omc::data {

struct MorphSpec {
    std::string target;
    double morph_time = 0;
    std::vector<std::string> chain;
    std::string finish_effect;
    double order_time = 0;
    double stats_delay = 0;
    double collide_delay = 0;
    bool transient = false;
    struct Stage {
        std::string unit;
        double type_at = 0;
        double vitals_at = 0;
    };
    std::vector<Stage> stages;
    double random_delay_min = 0;
    double random_delay_max = 0;
    std::vector<std::string> behavior_on;
    std::vector<std::string> behavior_off;
};

struct MergeSpec {
    std::string target;
    double time = 0;
};

struct MorphTransition {
    std::string actor;
    std::string model;
    std::string slot;
    std::vector<std::string> props;
    bool play_forever = false;
};

struct LiftSpec {
    double lock = 0, rise_delay = 0, rise = 0, actor = 0;
};

struct MorphAbilityCost {
    bool found = false;
    int minerals = 0;
    int gas = 0;
};

}
