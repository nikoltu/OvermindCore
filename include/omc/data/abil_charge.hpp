#pragma once
#include <string>
#include <vector>

namespace omc::data {

class Catalog;

struct ChargeSpec {
    bool found = false;
    double count_max = 0;
    double count_start = 0;
    double count_use = 0;
    double time_start = 0;
    double time_use = 0;
    std::string link;
    std::string location;
    bool time_queuing = false;
    bool from_attr = false;
    bool from_child = false;
    bool starts_empty = false;
    double cast_start() const { return count_start > 0 || starts_empty ? count_start : count_max; }
};

struct SlotCharge {
    std::string index;
    ChargeSpec charge;
};

ChargeSpec ability_cost_charge(const Catalog& cat, const std::string& abil_id);

ChargeSpec ability_charge(const Catalog& cat, const std::string& abil_id,
                                 const std::string& index);

struct CooldownSpec {
    bool found = false;
    double time_start = 0;
    double time_use = 0;
    std::string location;
    std::string link;
};
CooldownSpec ability_cooldown(const Catalog& cat, const std::string& abil_id, const std::string& index);

std::vector<SlotCharge> ability_charges(const Catalog& cat, const std::string& abil_id);

}
