#include "omc/data/attach_query.hpp"

#include <algorithm>
#include <sstream>

namespace omc::data {

namespace {

char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }

bool same(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (lower(a[i]) != lower(b[i])) return false;
    return true;
}

bool holds(std::string_view text, std::string_view part) {
    for (std::size_t at = 0; at + part.size() <= text.size(); ++at)
        if (same(text.substr(at, part.size()), part)) return true;
    return false;
}

bool digits(std::string_view s) {
    return !s.empty() && s.size() < 7 && s.find_first_not_of("0123456789") == std::string_view::npos;
}

bool matches(std::string_view point, const AttachKey& key) {
    const AttachKey own = attach_key(point);
    return same(own.word, key.word) && (key.index < 0 || own.index == key.index);
}

std::uint64_t mixed(std::uint64_t h) {
    h = (h + 1) * 0x9E3779B97F4A7C15ull;
    h ^= h >> 29;
    h *= 0xBF58476D1CE4E5B9ull;
    return h ^ (h >> 32);
}

void keep_filtered(const AttachMethod& m, const std::vector<formats::M3Attachment>& points, std::vector<int>& set) {
    std::vector<char> keep(points.size(), 0);
    std::vector<int> found;
    for (const std::string& k : m.keys) {
        match_attach(points, k, found);
        for (const int i : found) keep[std::size_t(i)] = 1;
    }
    set.erase(std::remove_if(set.begin(), set.end(), [&](int i) { return !keep[std::size_t(i)]; }), set.end());
    std::stable_partition(set.begin(), set.end(), [&](int i) { return attach_key(points[std::size_t(i)].name).index < 0; });
}

void keep_nearest(const AttachMethod& m, const AttachPlaces& places, std::vector<int>& set) {
    const std::array<float, 3>& from = m.near_target ? places.target : places.caster;
    const auto far = [&](int i) {
        float d = 0.0f;
        if (std::size_t(i) < places.points.size())
            for (std::size_t k = 0; k < 3; ++k) {
                const float v = places.points[std::size_t(i)][k] - from[k];
                d += v * v;
            }
        return d;
    };
    std::stable_sort(set.begin(), set.end(), [&](int a, int b) { return far(a) < far(b); });
    if (m.count > 0 && set.size() > std::size_t(m.count)) set.resize(std::size_t(m.count));
}

void keep_random(const AttachMethod& m, std::uint64_t seed, std::vector<int>& set) {
    if (m.count <= 0) return;
    const std::size_t want = std::min(set.size(), std::size_t(m.count));
    for (std::size_t k = 0; k < want; ++k) {
        seed = mixed(seed);
        std::swap(set[k], set[k + std::size_t(seed % (set.size() - k))]);
    }
    set.resize(want);
}

}

AttachKey attach_key(std::string_view name) {
    AttachKey key;
    if (name.size() >= 4 && same(name.substr(0, 4), "Ref_")) name.remove_prefix(4);
    const std::size_t gap = name.rfind(' ');
    if (gap != std::string_view::npos && gap > 0 && digits(name.substr(gap + 1))) {
        key.index = 0;
        for (const char c : name.substr(gap + 1)) key.index = key.index * 10 + (c - '0');
        name = name.substr(0, gap);
    }
    key.word = name;
    return key;
}

int find_attach(const std::vector<formats::M3Attachment>& points, std::string_view name) {
    const AttachKey key = attach_key(name);
    if (key.word.empty()) return -1;
    int first = -1;
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (!matches(points[i].name, key)) continue;
        if (key.index >= 0 || attach_key(points[i].name).index < 0) return int(i);
        if (first < 0) first = int(i);
    }
    if (first >= 0 || key.index >= 0) return first;
    for (std::size_t i = 0; i < points.size(); ++i)
        if (holds(points[i].name, name)) return int(i);
    return -1;
}

void match_attach(const std::vector<formats::M3Attachment>& points, std::string_view name, std::vector<int>& out) {
    out.clear();
    const AttachKey key = attach_key(name);
    if (key.word.empty()) return;
    for (std::size_t i = 0; i < points.size(); ++i)
        if (matches(points[i].name, key)) out.push_back(int(i));
    if (!out.empty() || key.index >= 0) return;
    for (std::size_t i = 0; i < points.size(); ++i)
        if (holds(points[i].name, name)) out.push_back(int(i));
}

bool AttachQuery::needs_places() const {
    return std::any_of(chain.begin(), chain.end(),
                       [](const AttachMethod& m) { return m.kind == AttachMethodKind::Proximity; });
}

AttachQuery read_attach_query(const std::string& methods, const std::string& fallback) {
    AttachQuery q;
    q.fallback = fallback;
    std::istringstream words(methods);
    std::string w;
    while (words >> w) {
        if (digits(w) && !q.chain.empty() && q.chain.back().kind == AttachMethodKind::Filter) {
            q.chain.back().keys.back() += " " + w;
            continue;
        }
        AttachMethod m;
        if (w.rfind("AM", 0) == 0) m.kind = AttachMethodKind::Unread;
        m.keys.push_back(w);
        q.chain.push_back(std::move(m));
    }
    return q;
}

std::vector<int> resolve_attach(const AttachQuery& query, const std::vector<formats::M3Attachment>& points,
                                const AttachPlaces& places) {
    std::vector<int> set;
    bool narrowed = false, known = !query.chain.empty();
    for (std::size_t i = 0; i < points.size(); ++i) set.push_back(int(i));
    for (const AttachMethod& m : query.chain) {
        if (m.kind == AttachMethodKind::Filter) keep_filtered(m, points, set);
        else if (m.kind == AttachMethodKind::Proximity) keep_nearest(m, places, set);
        else if (m.kind == AttachMethodKind::RandomUniform) keep_random(m, places.seed, set);
        else if (!narrowed) known = false;
        narrowed = narrowed || m.kind == AttachMethodKind::Filter;
    }
    if (!known) set.clear();
    if (known && (query.chain.back().kind == AttachMethodKind::Filter || query.chain.back().kind == AttachMethodKind::Unread)) {
        const int most = query.chain.back().count;
        if (most > 0 && set.size() > std::size_t(most)) set.resize(std::size_t(most));
    }
    if (set.empty() && !query.fallback.empty())
        if (const int i = find_attach(points, query.fallback); i >= 0) set.push_back(i);
    return set;
}

}
