#include "omc/campaign/mission_script.hpp"

#include <utility>

namespace omc::campaign {

bool MissionScript::script_hash(std::uint64_t& out) const {
    MissionScript& self = const_cast<MissionScript&>(*this);
    const std::size_t drawn = std::exchange(self.wstats_.doodad_targets, 0);
    std::vector<std::uint8_t> bytes;
    std::string error;
    const bool ok = write_state(bytes, error, false);
    self.wstats_.doodad_targets = drawn;
    if (!ok) return false;
    out = 14695981039346656037ull;
    for (std::uint8_t b : bytes) out = (out ^ b) * 1099511628211ull;
    return true;
}

}
