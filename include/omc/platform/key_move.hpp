#pragma once

#include <string>
#include <vector>

namespace omc::platform {

struct KeyMove {
    std::string key;
    bool down = false;
};

class HeldKeys {
public:
    void follow(std::vector<KeyMove>& moves, bool front);

private:
    std::vector<std::string> held_;
};

}
