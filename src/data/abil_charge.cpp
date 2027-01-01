#include "omc/data/abil_charge.hpp"

#include <cstdlib>
#include <string>
#include <vector>

#include "omc/core/xml.hpp"
#include "omc/data/catalog.hpp"

namespace omc::data {

namespace detail {

void merge_charge_node(const core::XmlNode& ch, ChargeSpec& out) {
    auto set = [&](const std::string& field, const std::string& value) {
        if (value.empty()) return;
        if (field == "CountMax") out.count_max = std::strtod(value.c_str(), nullptr);
        else if (field == "CountStart") {
            static const bool kOld = std::getenv("OMC_CHARGE_EMPTY_START_OLD") != nullptr;
            out.count_start = std::strtod(value.c_str(), nullptr);
            out.starts_empty = !kOld && out.count_start == 0.0;
        }
        else if (field == "CountUse") out.count_use = std::strtod(value.c_str(), nullptr);
        else if (field == "TimeStart") out.time_start = std::strtod(value.c_str(), nullptr);
        else if (field == "TimeUse") out.time_use = std::strtod(value.c_str(), nullptr);
        else if (field == "Link") out.link = value;
        else if (field == "Location") out.location = value;
    };
    out.found = true;
    for (const auto& kv : ch.attrs) {
        if (kv.first == "index") continue;
        out.from_attr = true;
        set(kv.first, kv.second);
    }
    for (const core::XmlNode& f : ch.children) {
        out.from_child = true;
        if (f.name == "Flags") {
            if (f.attr_or("index", "") == "EnableChargeTimeQueuing")
                out.time_queuing = f.attr_or("value", "") != "0";
            continue;
        }
        set(f.name, f.text.empty() ? f.attr_or("value", "") : f.text);
    }
    if (const std::string* fl = ch.attr("Flags"))
        if (fl->find("EnableChargeTimeQueuing") != std::string::npos) out.time_queuing = true;
}

}

ChargeSpec ability_cost_charge(const Catalog& cat, const std::string& abil_id) {
    ChargeSpec out;
    for (const core::XmlNode& n : cat.resolved("CAbil", abil_id)) {
        if (n.name != "Cost") continue;
        for (const core::XmlNode& ch : n.children)
            if (ch.name == "Charge") detail::merge_charge_node(ch, out);
    }
    return out;
}

ChargeSpec ability_charge(const Catalog& cat, const std::string& abil_id,
                          const std::string& index) {
    ChargeSpec out;
    for (const core::XmlNode& n : cat.resolved("CAbil", abil_id)) {
        if (n.name != "InfoArray") continue;
        if (n.attr_or("index", "") != index) continue;
        for (const core::XmlNode& ch : n.children)
            if (ch.name == "Charge") detail::merge_charge_node(ch, out);
    }
    return out;
}

CooldownSpec ability_cooldown(const Catalog& cat, const std::string& abil_id, const std::string& index) {
    CooldownSpec out;
    auto set = [&](const std::string& field, const std::string& value) {
        if (value.empty()) return;
        if (field == "TimeStart") out.time_start = std::strtod(value.c_str(), nullptr);
        else if (field == "TimeUse") out.time_use = std::strtod(value.c_str(), nullptr);
        else if (field == "Location") out.location = value;
        else if (field == "Link") out.link = value;
    };
    for (const core::XmlNode& n : cat.resolved("CAbil", abil_id)) {
        if (n.name != "InfoArray" || n.attr_or("index", "") != index) continue;
        for (const core::XmlNode& cd : n.children) {
            if (cd.name != "Cooldown") continue;
            out.found = true;
            for (const auto& kv : cd.attrs) set(kv.first, kv.second);
            for (const core::XmlNode& f : cd.children) set(f.name, f.text.empty() ? f.attr_or("value", "") : f.text);
        }
    }
    return out;
}

std::vector<SlotCharge> ability_charges(const Catalog& cat, const std::string& abil_id) {
    std::vector<std::string> order;
    for (const core::XmlNode& n : cat.resolved("CAbil", abil_id)) {
        if (n.name != "InfoArray") continue;
        const std::string idx = n.attr_or("index", "");
        if (idx.empty()) continue;
        bool has_charge = false;
        for (const core::XmlNode& ch : n.children)
            if (ch.name == "Charge") { has_charge = true; break; }
        if (!has_charge) continue;
        bool seen = false;
        for (const std::string& s : order)
            if (s == idx) { seen = true; break; }
        if (!seen) order.push_back(idx);
    }
    std::vector<SlotCharge> out;
    out.reserve(order.size());
    for (const std::string& idx : order) out.push_back({idx, ability_charge(cat, abil_id, idx)});
    return out;
}


}
