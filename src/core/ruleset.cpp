#include "omc/core/ruleset.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace omc::core {

namespace {

constexpr const char* kTextHead = "omcr1";
constexpr const char* kNameHead = "OMC_";
constexpr std::size_t kNameHeadSize = 4;

bool plain(unsigned char c) { return c > 0x20 && c < 0x7F && c != '%' && c != ';' && c != '='; }

void put_escaped(std::string& out, const std::string& s) {
    static const char* const kHex = "0123456789ABCDEF";
    for (const char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (plain(c)) {
            out.push_back(ch);
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 15]);
        }
    }
}

int hex_digit(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

bool take_escaped(const std::string& s, std::size_t from, std::size_t to, std::string& out) {
    for (std::size_t i = from; i < to; ++i) {
        if (s[i] != '%') {
            if (!plain(static_cast<unsigned char>(s[i]))) return false;
            out.push_back(s[i]);
            continue;
        }
        if (to - i < 3) return false;
        const int hi = hex_digit(s[i + 1]), lo = hex_digit(s[i + 2]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(static_cast<char>(static_cast<unsigned char>(hi * 16 + lo)));
        i += 2;
    }
    return true;
}

bool recorded(RulesetClass kind) { return kind == RulesetClass::Rule || kind == RulesetClass::Unsure; }

std::string canonical(std::string name) {
#ifdef _WIN32
    for (char& c : name)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
#endif
    return name;
}

std::string shown(const std::string* value) {
    if (!value) return "not set";
    if (value->empty()) return "set, empty";
    std::string out;
    put_escaped(out, *value);
    return out;
}

}

const std::vector<RulesetName>& ruleset_names() {
    static const std::vector<RulesetName> names = {
#define OMC_RULESET_RULE(name) {name, RulesetClass::Rule},
#define OMC_RULESET_UNSURE(name) {name, RulesetClass::Unsure},
#define OMC_RULESET_DIAGNOSTIC(name) {name, RulesetClass::Diagnostic},
#include "ruleset_names.inc"
#undef OMC_RULESET_RULE
#undef OMC_RULESET_UNSURE
#undef OMC_RULESET_DIAGNOSTIC
    };
    return names;
}

RulesetClass ruleset_class(const std::string& name) {
    const std::vector<RulesetName>& names = ruleset_names();
    const auto it = std::lower_bound(names.begin(), names.end(), name,
                                     [](const RulesetName& a, const std::string& b) { return b.compare(a.name) > 0; });
    return it != names.end() && name == it->name ? it->kind : RulesetClass::Unknown;
}

void Ruleset::sort_entries() {
    std::stable_sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) { return a.first < b.first; });
    entries_.erase(std::unique(entries_.begin(), entries_.end(),
                               [](const Entry& a, const Entry& b) { return a.first == b.first; }),
                   entries_.end());
}

Ruleset Ruleset::from_environment() {
    Ruleset r;
    for (const RulesetName& n : ruleset_names())
        if (recorded(n.kind))
            if (const char* v = std::getenv(n.name)) r.entries_.emplace_back(n.name, v);
    r.sort_entries();
    return r;
}

Ruleset Ruleset::from_pairs(const std::vector<Entry>& variables) {
    Ruleset r;
    for (const Entry& e : variables)
        if (is_gameplay_name(e.first)) r.entries_.emplace_back(canonical(e.first), e.second);
    r.sort_entries();
    return r;
}

std::optional<Ruleset> Ruleset::from_text(const std::string& text) {
    const std::size_t head = std::strlen(kTextHead);
    if (text.compare(0, head, kTextHead) != 0) return std::nullopt;
    Ruleset r;
    std::size_t at = head;
    while (at < text.size()) {
        if (text[at] != ';') return std::nullopt;
        const std::size_t end = std::min(text.find(';', at + 1), text.size());
        const std::size_t eq = text.find('=', at + 1);
        if (eq == std::string::npos || eq >= end || eq == at + 1) return std::nullopt;
        Entry e;
        e.first = kNameHead;
        if (!take_escaped(text, at + 1, eq, e.first) || !take_escaped(text, eq + 1, end, e.second)) return std::nullopt;
        if (!r.entries_.empty() && !(r.entries_.back().first < e.first)) return std::nullopt;
        r.entries_.push_back(std::move(e));
        at = end;
    }
    return r;
}

bool Ruleset::is_gameplay_name(const std::string& name) { return recorded(ruleset_class(canonical(name))); }

const std::string* Ruleset::value(const std::string& name) const {
    for (const Entry& e : entries_)
        if (e.first == name) return &e.second;
    return nullptr;
}

std::string Ruleset::text() const {
    std::string out = kTextHead;
    for (const Entry& e : entries_) {
        out.push_back(';');
        put_escaped(out, e.first.substr(kNameHeadSize));
        out.push_back('=');
        put_escaped(out, e.second);
    }
    return out;
}

std::string Ruleset::dump() const {
    std::string out;
    for (const Entry& e : entries_) out += e.first + '=' + e.second + '\n';
    return out;
}

std::uint64_t Ruleset::hash() const {
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (const char c : text()) {
        h ^= static_cast<unsigned char>(c);
        h *= 0x100000001b3ull;
    }
    return h;
}

const Ruleset& simulation_ruleset() {
    static const Ruleset kept = Ruleset::from_environment();
    return kept;
}

std::string explain_ruleset_difference(const Ruleset& mine, const Ruleset& theirs) {
    std::vector<std::string> names;
    for (const Ruleset* r : {&mine, &theirs})
        for (const Ruleset::Entry& e : r->entries()) names.push_back(e.first);
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    std::string out;
    for (const std::string& n : names) {
        const std::string *a = mine.value(n), *b = theirs.value(n);
        if (a && b && *a == *b) continue;
        out += n + ": here " + shown(a) + ", there " + shown(b);
        if (ruleset_class(n) == RulesetClass::Unknown) out += " (unknown to this build)";
        out += '\n';
    }
    return out;
}

}
