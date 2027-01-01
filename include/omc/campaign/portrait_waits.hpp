#pragma once

#include <cstdint>
#include <vector>

namespace omc::script {
class StateWriter;
class StateReader;
}

namespace omc::campaign {

struct PortraitWait {
    std::uint32_t thread = 0;
    std::int32_t portrait = 0, ticket = 0;
};

struct PortraitWaits {
    bool watched = false;
    std::int32_t last = 0;
    std::vector<PortraitWait> open;

    bool empty() const { return !watched && !last && open.empty(); }
    void save(script::StateWriter& w) const;
    void restore(script::StateReader& r);
};

}
