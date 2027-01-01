#include <algorithm>
#include <cstdlib>
#include <set>
#include <utility>

#include "omc/app/water_heights.hpp"
#include "omc/core/xml.hpp"

namespace omc::app {

namespace {

using Layers = std::map<std::string, std::vector<core::XmlNode>>;

constexpr long kMostStates = 256;

void read_state(const core::XmlNode& node, WaterState& s) {
    for (const core::XmlNode& c : node.children) {
        const std::string& v = c.attr_or("value", "");
        if (c.name == "Name") {
            s.name = v;
        } else if (c.name == "Height") {
            s.height = std::strtof(v.c_str(), nullptr);
            s.has_height = true;
        } else if (c.name == "Color") {
            const char* at = v.c_str();
            for (float& part : s.color) {
                char* end = nullptr;
                part = std::strtof(at, &end);
                if (end == at) break;
                s.has_color = true;
                at = *end == ',' ? end + 1 : end;
            }
        }
    }
}

std::vector<WaterState> resolve(const Layers& all, const std::string& id, std::set<std::string>& open) {
    std::vector<WaterState> states;
    const auto it = all.find(id);
    if (it == all.end() || !open.insert(id).second) return states;
    std::string parent;
    for (const core::XmlNode& node : it->second)
        if (const std::string* p = node.attr("parent")) parent = *p;
    if (!parent.empty()) states = resolve(all, parent, open);
    for (const core::XmlNode& node : it->second) {
        bool first = true;
        for (const core::XmlNode* s : node.elements("State")) {
            const std::string* index = s->attr("index");
            if (first && !index) states.clear();
            first = false;
            const long at = index ? std::strtol(index->c_str(), nullptr, 10) : long(states.size());
            if (at < 0 || at >= kMostStates) continue;
            if (std::size_t(at) >= states.size()) states.resize(std::size_t(at) + 1);
            read_state(*s, states[std::size_t(at)]);
        }
    }
    open.erase(id);
    return states;
}

}

WaterStates read_water_states(const std::vector<std::string>& layers) {
    Layers all;
    for (const std::string& xml : layers) {
        core::XmlNode root;
        try {
            root = core::xml_parse(xml);
        } catch (const std::exception&) {
            continue;
        }
        for (core::XmlNode& node : root.children)
            if (node.name == "CWater")
                if (const std::string* id = node.attr("id")) {
                    std::vector<core::XmlNode>& list = all[*id];
                    list.push_back(std::move(node));
                }
    }
    WaterStates out;
    for (const auto& [id, nodes] : all) {
        std::set<std::string> open;
        out[id] = resolve(all, id, open);
    }
    return out;
}

WaterStates water_type_states(casc::Storage& store, const std::vector<std::uint8_t>* map_xml) {
    std::vector<std::string> layers;
    for (const char* m : {"core", "liberty", "swarm", "void"}) {
        try {
            const auto b = store.read_by_name(std::string("mods/") + m + ".sc2mod/base.sc2data/GameData/WaterData.xml");
            layers.emplace_back(b.begin(), b.end());
        } catch (const std::exception&) {
        }
    }
    if (map_xml) layers.emplace_back(map_xml->begin(), map_xml->end());
    return read_water_states(layers);
}

WaterLevel water_level_at(const std::vector<WaterState>& states, WaterLevel start, const std::vector<campaign::WaterMorph>& run, double tick) {
    const auto find = [&](const std::string& name) -> const WaterState* {
        for (const WaterState& s : states)
            if (s.name == name) return &s;
        return name == "[Default]" && !states.empty() ? &states.front() : nullptr;
    };
    WaterLevel now = start;
    for (std::size_t i = 0; i < run.size(); ++i) {
        const campaign::WaterMorph& m = run[i];
        const WaterState* to = find(m.state);
        if (!to) continue;
        const double at = i + 1 < run.size() ? std::min(tick, double(run[i + 1].start)) : tick;
        const float k = m.ticks > 0 ? float(std::clamp((at - double(m.start)) / double(m.ticks), 0.0, 1.0)) : 1.0f;
        if (to->has_height) now.height += (to->height - now.height) * k;
        if (to->has_color)
            for (std::size_t c = 0; c < now.color.size(); ++c) now.color[c] += (to->color[c] - now.color[c]) * k;
    }
    return now;
}

std::vector<std::string> water_region_types(const formats::WaterMap& water) {
    std::vector<std::string> out;
    for (const formats::WaterPlane& p : water.planes)
        if (p.min_x != p.max_x && p.min_y != p.max_y) out.push_back(p.type);
    return out;
}

}
