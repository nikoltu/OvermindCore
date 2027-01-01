#pragma once

#include <string>
#include <vector>

namespace omc::campaign {

struct RewardNote {
    struct Bank {
        std::string file;
        bool had = false, has = false, keep = false;
        std::string before, after;
    };
    std::vector<Bank> banks;
    std::string next_map;
    std::string room;
};

enum class RewardPaid { No, Yes, Failed };

bool write_reward_note(const std::string& dir, const RewardNote& note);
bool read_reward_note(const std::string& dir, RewardNote& note);
RewardPaid pay_reward_note(const std::string& dir, const RewardNote& note);
void drop_reward_note(const std::string& dir);

}
