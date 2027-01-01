#pragma once

#include <array>
#include <cstdlib>
#include <map>
#include <string>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "omc/campaign/ground_state.hpp"
#include "omc/casc/storage.hpp"
#include "omc/formats/terrain.hpp"

namespace omc::app {

struct WaterState {
    std::string name;
    float height = 0.0f;
    std::array<float, 4> color{};
    bool has_height = false, has_color = false;
};

struct WaterLevel {
    float height = 0.0f;
    std::array<float, 4> color{};
};

using WaterStates = std::map<std::string, std::vector<WaterState>>;

WaterStates read_water_states(const std::vector<std::string>& layers);
WaterStates water_type_states(casc::Storage& store, const std::vector<std::uint8_t>* map_xml = nullptr);
WaterLevel water_level_at(const std::vector<WaterState>& states, WaterLevel start, const std::vector<campaign::WaterMorph>& run, double tick);
std::vector<std::string> water_region_types(const formats::WaterMap& water);

inline std::unordered_map<std::string, float> water_type_heights(casc::Storage& store,
                                                                 const std::vector<std::uint8_t>* map_xml = nullptr) {
    std::unordered_map<std::string, float> out;
    static const char* kMods[] = {nullptr, "void", "swarm", "liberty", "core"};
    for (const char* m : kMods) {
        std::string xml;
        if (!m) {
            if (!map_xml) continue;
            xml.assign(map_xml->begin(), map_xml->end());
        } else {
            try {
                auto b = store.read_by_name(std::string("mods/") + m +
                                            ".sc2mod/base.sc2data/GameData/WaterData.xml");
                xml.assign(b.begin(), b.end());
            } catch (const std::exception&) { continue; }
        }

        std::size_t pos = 0;
        while (true) {
            std::size_t tag = xml.find("<CWater id=\"", pos);
            if (tag == std::string::npos) break;
            std::size_t idStart = tag + 12;
            std::size_t idEnd = xml.find('"', idStart);
            if (idEnd == std::string::npos) break;
            const std::string id = xml.substr(idStart, idEnd - idStart);
            pos = idEnd + 1;
            if (out.count(id)) continue;

            std::size_t gt = xml.find_first_of("/>", pos);
            if (gt == std::string::npos) break;
            if (xml[gt] == '/') { pos = gt + 2; continue; }
            pos = gt + 1;

            std::size_t blockEnd = xml.find("</CWater>", pos);
            if (blockEnd == std::string::npos) break;
            std::size_t stateStart = xml.find("<State", pos);
            if (stateStart != std::string::npos && stateStart < blockEnd) {
                std::size_t nextState = xml.find("<State", stateStart + 1);
                const std::size_t stateEnd = (nextState != std::string::npos && nextState < blockEnd)
                                                  ? nextState
                                                  : blockEnd;
                std::size_t h = xml.find("<Height value=\"", stateStart);
                if (h != std::string::npos && h < stateEnd) {
                    h += 15;
                    std::size_t hEnd = xml.find('"', h);
                    if (hEnd != std::string::npos)
                        out.emplace(id, std::strtof(xml.substr(h, hEnd - h).c_str(), nullptr));
                }
            }
            pos = blockEnd + 9;
        }
    }
    return out;
}

}
