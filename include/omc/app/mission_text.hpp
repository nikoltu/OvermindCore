#pragma once

#include <string>
#include <vector>

namespace omc::app {

struct MissionText {
    std::vector<std::string> objectives;
    std::string speaker;
    std::string caption;
};

struct MissionPresentation {
    bool input_locked = false;
    bool console_hidden = false;
    float letterbox = 0.0f;
    float fade = 0.0f;
    unsigned char fade_r = 0, fade_g = 0, fade_b = 0;
    bool world_hidden = false;
    bool resources_hidden = false;
    bool supply_hidden = false;
    bool active() const { return input_locked || console_hidden || letterbox > 0.0f || fade > 0.0f || world_hidden; }
};

}
