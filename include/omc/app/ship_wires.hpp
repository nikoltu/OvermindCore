#pragma once

#include <string>
#include <vector>

namespace omc::app {

struct ShipWire {
    int line = 0;
    std::string after, room, who, expected;
};

struct ShipFact {
    std::string after, room, who;
    int placed = 0;
    bool button = false, click = false;
    std::vector<std::string> talks, events;
    std::string leads_to, window, camera;
    std::vector<std::string> shown;
};

struct ShipAnswer {
    std::string word, got;
};

std::vector<ShipWire> read_ship_wires(const std::string& text, std::vector<std::string>& bad);
bool ship_name_fits(const std::string& pattern, const std::string& name);
ShipAnswer answer_ship_wire(const ShipWire& wire, const std::vector<ShipFact>& facts);

}
