#pragma once

#include <cstdint>
#include <cstdlib>
#include <string>

#include "omc/data/catalog.hpp"
#include "omc/sim/world.hpp"

namespace omc::rules {

inline bool command_gate_old() {
    static const bool old = std::getenv("OMC_COMMAND_GATE_OLD") != nullptr;
    return old;
}

inline std::string gated_command(const std::string& ability, int index) { return ability + "," + std::to_string(index); }

inline void set_command_allowed(sim::World& world, std::int32_t player, const std::string& ability, int index, bool allowed) {
    if (!command_gate_old() && player >= 0 && !ability.empty()) world.set_unit_allowed(player, gated_command(ability, index), allowed);
}

inline int command_index(const std::string& command) {
    const std::size_t digits = command.find_last_not_of("0123456789") + 1;
    return digits < command.size() ? std::atoi(command.c_str() + digits) - 1 : 0;
}

inline bool command_allowed(const sim::World& world, std::int32_t player, const std::string& ability, const std::string& command) {
    if (command_gate_old() || command.rfind("Cancel", 0) == 0) return true;
    return world.unit_allowed(player, gated_command(ability, command_index(command)));
}

inline void hold_back_marked_morphs(sim::World& world, const data::Catalog& cat, std::int32_t player) {
    for (const std::string& id : cat.ids("CAbil")) {
        const data::Catalog::Entry* entry = cat.find("CAbil", id);
        if (!entry || entry->tag != "CAbilMorph") continue;
        for (const core::XmlNode& n : cat.resolved("CAbil", id))
            if (n.name == "CmdButtonArray" && n.attr_or("index", "") == "Execute")
                if (const std::string* state = n.attr("State")) set_command_allowed(world, player, id, 0, *state == "Available");
    }
}

inline void hold_back_marked_casts(sim::World& world, const data::Catalog& cat, std::int32_t player) {
    if (std::getenv("OMC_MARKED_CASTS_OLD")) return;
    for (const std::string& id : cat.ids("CAbil")) {
        const data::Catalog::Entry* entry = cat.find("CAbil", id);
        if (!entry || (entry->tag != "CAbilEffectTarget" && entry->tag != "CAbilEffectInstant" && entry->tag != "CAbilBehavior")) continue;
        const char* const first = entry->tag == "CAbilBehavior" ? "On" : "Execute";
        for (const core::XmlNode& n : cat.resolved("CAbil", id))
            if (n.name == "CmdButtonArray" && n.attr_or("index", "") == first)
                if (const std::string* state = n.attr("State")) set_command_allowed(world, player, id, 0, *state == "Available");
    }
}

inline void hold_back_marked_commands(sim::World& world, const data::Catalog& cat, std::int32_t player) {
    hold_back_marked_morphs(world, cat, player);
    hold_back_marked_casts(world, cat, player);
    if (std::getenv("OMC_MARKED_COMMANDS_OLD")) return;
    for (const std::string& id : cat.ids("CAbil")) {
        const data::Catalog::Entry* entry = cat.find("CAbil", id);
        if (!entry || (entry->tag != "CAbilTrain" && entry->tag != "CAbilResearch" && entry->tag != "CAbilBuild")) continue;
        for (const core::XmlNode& n : cat.resolved("CAbil", id)) {
            if (n.name != "InfoArray" || n.attr_or("index", "").empty()) continue;
            for (const core::XmlNode& b : n.children)
                if (const std::string* state = b.name == "Button" ? b.attr("State") : nullptr)
                    set_command_allowed(world, player, id, command_index(n.attr_or("index", "")), *state == "Available");
        }
    }
}

}
