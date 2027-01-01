#pragma once

#include <string>
#include <vector>

namespace omc::data {

struct CommandCardSlot {
    int index = -1;
    std::string type;
    std::string ability;
    std::string command;
    std::string face;
    std::string submenu_id;
    std::string requirements;
    int row = -1;
    int col = -1;
    bool glossary = true;
};

struct CommandCardLayout {
    int index = -1;
    std::string card_id;
    std::vector<CommandCardSlot> slots;
};

struct AbilityCardButton {
    std::string ability;
    std::string command;
    std::string face;
    int row = -1;
    int col = -1;
    int card = 0;
    bool glossary = true;
};

struct AbilityAutocast {
    bool offered = false;
    bool on_by_default = false;
    double range = 0.0;
    bool targets_allies = false;
    bool acquire_attackers = false;
};

struct PhaseShiftInfo {
    bool found = false;
    std::string ability;
    std::string shade;
    double duration = 0;
};

struct PhaseShiftSpec {
    bool found = false;
    std::string shade;
    double duration = 0;
    std::string caster_behavior;
    double caster_duration = 0;
    std::string cancel_behavior;
};

struct MassRecallInfo {
    bool found = false;
    std::string ability;
    double radius = 0;
};

struct RecallSpec {
    std::string search_effect;
    double radius = 0;
    double delay = 0;
    std::string hold_behavior;
};

struct RevelationInfo {
    bool found = false;
    std::string ability;
    double search_radius = 0;
    double reveal_radius = 0;
    double duration = 0;
    bool detect = false;
};

struct GravitonBeamInfo {
    bool found = false;
    std::string ability;
    double duration = 0;
};

struct AbductInfo {
    bool found = false;
    std::string ability;
    double duration = 0;
    double range = 0;
};

struct InjectInfo {
    bool found = false;
    std::string ability;
    int count = 0;
    double delay = 0;
    double stun = 0;
};

struct InjectSpec {
    bool found = false;
    int count = 0;
    double delay = 0;
    double stun = 0;
    int stack_max = 0;
    double stack_delay = 0;
};

struct MuleCalldownSpec { bool found = false; std::string unit; double life = 0; };

struct CreepTumorInfo {
    bool found = false;
    std::string ability;
    std::string unit;
    double energy = 0;
};

struct AutoTurretInfo {
    bool found = false;
    std::string ability;
    std::string unit;
    double energy = 0;
    double life = 0;
};

struct InfestedTerranInfo {
    bool found = false;
    std::string ability;
    std::string egg;
    std::string unit;
    int count = 1;
    double energy = 0;
    double life = 0;
};

struct AbilInfoRow {
    std::string index;
    std::string unit;
    bool unit_written = false;
    std::string upgrade;
    bool upgrade_written = false;
    bool upgrade_named = false;
    double time = 0;
    int minerals = 0;
    int gas = 0;
    std::string requirement;
    bool requirement_written = false;
    int unit_count = 1;
    double warp_charge = 0;
    std::string effect;
    std::string location;
    bool is_gas = false;
    bool self_macro = false;
};

struct RangeRing {
    double radius = 0;
    std::string source;
    bool on_placement = false;
    bool on_selection = false;
};

struct SalvageSpec {
    bool found = false;
    double delay = 0;
    double mineral_frac = 0;
    double gas_frac = 0;
};

}
