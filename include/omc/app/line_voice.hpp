#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/campaign/mission_script.hpp"

namespace omc::app {

struct LineVoice {
    std::string key;
    std::int64_t newest = -1;

    bool turn(const std::vector<campaign::MissionScript::Caption>& lines, std::int64_t now, campaign::MissionScript::Caption& line) {
        line = {};
        for (const campaign::MissionScript::Caption& c : lines)
            if (!c.sound.empty()) line = c;
        if (now < newest) newest = -1;
        std::string next = line.sound.empty() ? std::string() : line.sound + "@" + std::to_string(line.start_tick);
        if (!next.empty() && next != key && line.start_tick <= newest && !campaign::native_switch("OMC_LINE_AGAIN_OLD")) {
            next.clear();
            line = {};
        }
        if (next == key) return false;
        key = std::move(next);
        if (!key.empty()) newest = line.start_tick;
        return true;
    }
};

}
