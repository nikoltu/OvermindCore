#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "omc/net/wire.hpp"

namespace omc::net {

inline constexpr std::size_t kMaxActionUnits = 500;
inline constexpr uint32_t kMaxUpgradeLevel = 4096;

bool uses_proto(sim::CommandKind k);
void encode_compact_order(const app::TimedOrder& t, std::vector<uint8_t>& out);
bool decode_compact_order(const uint8_t* data, std::size_t len, const ProtoResolver& resolve, app::TimedOrder& out);

}
