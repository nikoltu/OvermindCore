#include "omc/audio/variant.hpp"

#include <algorithm>
#include <limits>

namespace omc::audio {

std::uint32_t parse_variant_weight(const std::string& text) {
    constexpr std::uint64_t top = std::numeric_limits<std::uint32_t>::max();
    std::size_t i = 0;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
    if (i < text.size() && text[i] == '+') ++i;
    std::uint64_t v = 0;
    for (; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i) v = std::min(top, v * 10 + std::uint64_t(text[i] - '0'));
    v *= kWeightScale;
    if (i < text.size() && text[i] == '.')
        for (std::uint32_t unit = kWeightScale / 10; unit > 0 && ++i < text.size() && text[i] >= '0' && text[i] <= '9'; unit /= 10)
            v += std::uint64_t(text[i] - '0') * unit;
    return std::uint32_t(std::min(top, v));
}

std::uint64_t variant_hash(const std::string& sound, std::uint64_t play_index) {
    std::uint64_t h = 1469598103934665603ull;
    for (char ch : sound) {
        h ^= std::uint64_t(static_cast<unsigned char>(ch));
        h *= 1099511628211ull;
    }
    h ^= play_index + 0x9E3779B97F4A7C15ull;
    h *= 0xff51afd7ed558ccdull;
    h ^= h >> 33;
    return h;
}

std::size_t pick_variant(const std::string& sound, const VariantRule& rule, std::uint64_t play_index) {
    if (rule.count == 0) return 0;
    if (rule.sequential) return std::size_t(play_index % rule.count);
    const std::uint64_t h = variant_hash(sound, play_index);
    std::uint64_t total = 0;
    const std::size_t n = std::min(rule.count, rule.weights.size());
    for (std::size_t i = 0; i < n; ++i) total += rule.weights[i];
    if (total == 0) return std::size_t(h % rule.count);
    const std::uint64_t draw = (h >> 16) & 0xffffffffull;
    const std::uint64_t whole = total >> 32, part = total & 0xffffffffull;
    const std::uint64_t at = draw * whole + ((draw * part) >> 32);
    std::uint64_t acc = 0;
    for (std::size_t i = 0; i < n; ++i) {
        acc += rule.weights[i];
        if (at < acc) return i;
    }
    return n - 1;
}

std::uint64_t VariantLedger::plays(const std::string& sound) const {
    const auto it = plays_.find(sound);
    return it == plays_.end() ? 0 : it->second;
}

std::size_t VariantLedger::next(const std::string& sound, const VariantRule& rule, std::int64_t asked) const {
    if (asked >= 0 && std::uint64_t(asked) < rule.count) return std::size_t(asked);
    return pick_variant(sound, rule, plays(sound));
}

std::size_t VariantLedger::take(const std::string& sound, const VariantRule& rule, std::int64_t asked) {
    const std::size_t v = next(sound, rule, asked);
    if (asked < 0 || std::uint64_t(asked) >= rule.count) ++plays_[sound];
    return v;
}

}
