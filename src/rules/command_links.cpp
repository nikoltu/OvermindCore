#include "omc/rules/command_links.hpp"

#include <algorithm>
#include <map>

#include "omc/data/requirements.hpp"
#include "omc/rules/command_gate.hpp"

namespace omc::rules {

namespace {

struct MarkedCommand {
    std::string key, ability, product, requirement;
    bool suppressed = false;
};

void add_needed_units(const data::Catalog& cat, const std::string& node, int depth, std::set<std::string>& out) {
    const data::Catalog::Entry* e = depth < 16 ? cat.find("CRequirement", node) : nullptr;
    if (!e || e->tag == "CRequirementNot") return;
    if (e->tag == "CRequirementCountUnit") {
        std::string unit;
        for (const core::XmlNode& n : cat.resolved("CRequirement", node))
            if (n.name == "Count") unit = n.attr_or("Unlock", n.attr_or("Link", unit));
        if (!unit.empty()) out.insert(unit);
        return;
    }
    for (const std::string& operand : cat.array_links("CRequirement", node, "OperandArray")) add_needed_units(cat, operand, depth + 1, out);
}

std::vector<MarkedCommand> marked_commands(const data::Catalog& cat) {
    std::vector<MarkedCommand> out;
    for (const std::string& id : cat.ids("CAbil")) {
        const data::Catalog::Entry* entry = cat.find("CAbil", id);
        if (!entry || (entry->tag != "CAbilTrain" && entry->tag != "CAbilResearch" && entry->tag != "CAbilBuild")) continue;
        std::map<std::string, std::string> states;
        for (const core::XmlNode& n : cat.resolved("CAbil", id)) {
            if (n.name != "InfoArray" || n.attr_or("index", "").empty()) continue;
            for (const core::XmlNode& b : n.children)
                if (const std::string* state = b.name == "Button" ? b.attr("State") : nullptr) states[n.attr_or("index", "")] = *state;
        }
        for (const data::AbilInfoRow& row : cat.ability_info_rows(id)) {
            const auto state = states.find(row.index);
            if (state == states.end() || state->second == "Available") continue;
            out.push_back({gated_command(id, command_index(row.index)), id, row.unit, row.requirement, state->second == "Suppressed"});
        }
    }
    return out;
}

}

bool suppressed_commands_old() {
    static const bool old = std::getenv("OMC_SUPPRESSED_COMMANDS_OLD") != nullptr;
    return old;
}

std::vector<SuppressedCommand> suppressed_commands(const data::Catalog& cat) {
    const std::vector<MarkedCommand> marked = marked_commands(cat);
    std::map<std::string, std::set<std::string>> needs;
    for (const MarkedCommand& c : marked) needs[c.ability];
    for (const std::string& unit : cat.ids("CUnit"))
        for (const std::string& ability : cat.array_links("CUnit", unit, "AbilArray"))
            if (const auto it = needs.find(ability); it != needs.end()) it->second.insert(unit);
    std::vector<SuppressedCommand> out;
    for (const MarkedCommand& c : marked)
        if (c.suppressed && !c.product.empty()) out.push_back({c.key, {}});
    for (const MarkedCommand& c : marked) {
        std::set<std::string> units = needs[c.ability];
        const data::RequirementNodeRef use = data::requirement_node(cat, c.requirement, "Use");
        if (use.exact) add_needed_units(cat, use.link, 0, units);
        for (const MarkedCommand& host : marked) {
            if (!host.suppressed || host.key == c.key || units.count(host.product) == 0) continue;
            for (SuppressedCommand& s : out)
                if (s.key == host.key) s.needed_by.push_back(c.key);
        }
    }
    return out;
}

void open_needed_commands(sim::World& world, const std::vector<SuppressedCommand>& commands, std::int32_t player,
                          const std::set<std::string>& set_by_script) {
    if (command_gate_old() || suppressed_commands_old() || player < 0) return;
    for (const SuppressedCommand& s : commands)
        if (set_by_script.count(s.key) == 0) world.set_unit_allowed(player, s.key, false);
    for (bool changed = true; changed;) {
        changed = false;
        for (const SuppressedCommand& s : commands) {
            if (set_by_script.count(s.key) != 0 || world.unit_allowed(player, s.key)) continue;
            if (std::none_of(s.needed_by.begin(), s.needed_by.end(), [&](const std::string& k) { return world.unit_allowed(player, k); })) continue;
            world.set_unit_allowed(player, s.key, true);
            changed = true;
        }
    }
}

}
