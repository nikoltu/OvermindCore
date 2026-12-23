#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace omc::audio {

struct VariantRule {
    std::size_t count = 0;
    bool sequential = false;
    std::vector<std::uint32_t> weights;
};

constexpr std::uint32_t kWeightScale = 1000;

std::uint32_t parse_variant_weight(const std::string& text);

std::uint64_t variant_hash(const std::string& sound, std::uint64_t play_index);

std::size_t pick_variant(const std::string& sound, const VariantRule& rule, std::uint64_t play_index);

class VariantLedger {
public:
    std::size_t next(const std::string& sound, const VariantRule& rule, std::int64_t asked = -1) const;
    std::size_t take(const std::string& sound, const VariantRule& rule, std::int64_t asked = -1);
    std::uint64_t plays(const std::string& sound) const;

private:
    std::map<std::string, std::uint64_t> plays_;
};

}
