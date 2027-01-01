#include "omc/rules/repair_ability.hpp"

#include "omc/data/catalog.hpp"

namespace omc::app {

bool is_repair_ability(const data::Catalog& cat, const std::string& abil) {
    const data::Catalog::Entry* e = cat.find("CAbil", abil);
    if (!e || e->tag != "CAbilEffectTarget") return false;
    bool smart = false, autocast = false;
    for (const core::XmlNode& n : cat.resolved("CAbil", abil)) {
        if (n.name == "Effect" || n.name == "EffectArray") return false;
        if (n.name == "Flags" || n.name == "FlagArray") {
            const std::string idx = n.attr_or("index", "");
            if (idx == "Smart") smart = n.attr_or("value", "") == "1";
            if (idx == "AutoCast") autocast = n.attr_or("value", "") == "1";
        }
    }
    const std::string filters = cat.scalar("CAbil", abil, "TargetFilters").value_or("");
    return smart && autocast && filters.substr(0, filters.find(';')).find("Mechanical") != std::string::npos;
}

}
