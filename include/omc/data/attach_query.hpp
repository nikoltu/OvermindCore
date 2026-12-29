#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "omc/formats/m3.hpp"

namespace omc::data {

struct AttachKey {
    std::string_view word;
    int index = -1;
};

AttachKey attach_key(std::string_view name);
int find_attach(const std::vector<formats::M3Attachment>& points, std::string_view name);
void match_attach(const std::vector<formats::M3Attachment>& points, std::string_view name, std::vector<int>& out);

enum class AttachMethodKind { Filter, Proximity, RandomUniform, Unread };

struct AttachMethod {
    AttachMethodKind kind = AttachMethodKind::Filter;
    std::vector<std::string> keys;
    int count = 1;
    bool near_target = false;
};

struct AttachQuery {
    std::vector<AttachMethod> chain;
    std::string fallback;
    bool empty() const { return chain.empty() && fallback.empty(); }
    bool needs_places() const;
};

struct AttachPlaces {
    std::vector<std::array<float, 3>> points;
    std::array<float, 3> caster{};
    std::array<float, 3> target{};
    std::uint64_t seed = 0;
};

AttachQuery read_attach_query(const std::string& methods, const std::string& fallback);
std::vector<int> resolve_attach(const AttachQuery& query, const std::vector<formats::M3Attachment>& points,
                                const AttachPlaces& places);

}
