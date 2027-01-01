#pragma once

#include <cstdint>
#include <cstring>
#include <string>

namespace omc::render {

enum class SourceKind : std::uint8_t { Unit = 1, Child, Carry, Flame, Corpse, Impact, Effect, Actor, Beam, Shot, Pending, Nova, Placed, Fluff, Rally, Addon, AddonFrame, Zone, Flyer };

inline std::uint64_t source_mix(std::uint64_t h, std::uint64_t v) {
    h = (h ^ v) * 0x9E3779B97F4A7C15ull;
    return h ^ (h >> 32);
}

template <class... Parts> std::uint64_t source_id(SourceKind kind, Parts... parts) {
    std::uint64_t h = source_mix(0xD6E8FEB86659FD93ull, std::uint64_t(kind));
    ((h = source_mix(h, std::uint64_t(parts))), ...);
    return h ? h : 1;
}

inline std::uint64_t source_part(const std::string& name) {
    std::uint64_t h = 1469598103934665603ull;
    for (const char c : name) h = (h ^ std::uint8_t(c)) * 1099511628211ull;
    return h;
}

inline std::uint32_t source_part(float place) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &place, sizeof(bits));
    return bits;
}

}
