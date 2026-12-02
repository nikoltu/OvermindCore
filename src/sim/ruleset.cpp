#include "omc/sim/ruleset.hpp"

#include <algorithm>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#else
extern char** environ;
#endif

namespace omc::sim {

namespace {

bool ends_with(const std::string& s, const char* suffix) {
    const std::size_t n = std::strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

bool starts_with(const std::string& s, const char* prefix) {
    return s.rfind(prefix, 0) == 0;
}

void mix(uint64_t& h, const std::string& s) {
    for (unsigned char c : s) {
        h ^= c;
        h *= 0x100000001b3ull;
    }
    h ^= 0xFFu;
    h *= 0x100000001b3ull;
}

std::string canonical(const std::string& name) {
#ifdef _WIN32
    std::string up = name;
    for (char& c : up)
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    return up;
#else
    return name;
#endif
}

}

bool SimulationRuleset::is_gameplay_name(const std::string& raw) {
    const std::string name = canonical(raw);
    if (!starts_with(name, "OMC_")) return false;
    static const char* const kSuffixes[] = {"_TRACE", "_DUMP", "_DEBUG", "_LOG", "_HASHLOG", "_DIR",
                                            "_ROOT", "_PATH", "_BIN", "_GOLDEN", "_FILE"};
    for (const char* s : kSuffixes)
        if (ends_with(name, s)) return false;
    static const char* const kPrefixes[] = {"OMC_DET_", "OMC_PLAYED_", "OMC_DUMP", "OMC_TRACE",
                                            "OMC_NET_", "OMC_API_", "OMC_SHOT", "OMC_CAPTURE"};
    for (const char* p : kPrefixes)
        if (starts_with(name, p)) return false;
    static const char* const kExact[] = {"OMC_ENGINE_DIR", "OMC_DEV_DATA", "OMC_DATA_DIR", "OMC_MAPS_ROOT",
                                         "OMC_BANK_DIR", "OMC_INSTALL", "OMC_LANG"};
    for (const char* e : kExact)
        if (name == e) return false;
    return true;
}

SimulationRuleset SimulationRuleset::from_pairs(const std::vector<Entry>& variables) {
    SimulationRuleset r;
    for (const Entry& e : variables)
        if (is_gameplay_name(e.first)) r.entries_.emplace_back(canonical(e.first), e.second);
    std::sort(r.entries_.begin(), r.entries_.end());
    r.entries_.erase(std::unique(r.entries_.begin(), r.entries_.end(),
                                 [](const Entry& a, const Entry& b) { return a.first == b.first; }),
                     r.entries_.end());
    return r;
}

SimulationRuleset SimulationRuleset::from_environment() {
    std::vector<Entry> vars;
    auto take = [&](const char* line) {
        const char* eq = std::strchr(line, '=');
        if (!eq || eq == line) return;
        vars.emplace_back(std::string(line, std::size_t(eq - line)), std::string(eq + 1));
    };
#ifdef _WIN32
    char* block = GetEnvironmentStringsA();
    if (block) {
        for (const char* p = block; *p; p += std::strlen(p) + 1) take(p);
        FreeEnvironmentStringsA(block);
    }
#else
    for (char** p = environ; p && *p; ++p) take(*p);
#endif
    return from_pairs(vars);
}

uint64_t SimulationRuleset::hash() const {
    uint64_t h = 0xcbf29ce484222325ull;
    mix(h, "omc-ruleset-1");
    for (const Entry& e : entries_) {
        mix(h, e.first);
        mix(h, e.second);
    }
    return h;
}

std::string SimulationRuleset::dump() const {
    std::string out;
    for (const Entry& e : entries_) {
        out += e.first;
        out += '=';
        out += e.second;
        out += '\n';
    }
    return out;
}

}
