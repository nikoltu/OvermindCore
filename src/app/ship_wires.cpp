#include "omc/app/ship_wires.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace omc::app {

namespace {

constexpr const char* kFound = "found";
constexpr const char* kElsewhere = "found at another thing";
constexpr const char* kNotFound = "not found";
constexpr const char* kNoClick = "there but no click";
constexpr const char* kOther = "click with another result";
constexpr std::size_t kMostOthers = 4;
constexpr const char* kButton = "button:";

std::string trimmed(const std::string& s) {
    const std::size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::vector<std::string> cut(const std::string& s, char at) {
    std::vector<std::string> out;
    std::stringstream in(s);
    for (std::string one; std::getline(in, one, at);) out.push_back(trimmed(one));
    return out;
}

bool same(char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); }

bool same_word(const std::string& a, const std::string& b) { return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), same); }

bool any_fits(const std::string& pattern, const std::vector<std::string>& names) {
    return std::any_of(names.begin(), names.end(), [&](const std::string& n) { return ship_name_fits(pattern, n); });
}

bool silent(const ShipFact& f) { return f.talks.empty() && f.leads_to.empty() && f.window.empty() && f.camera.empty() && f.shown.empty(); }

bool known(const std::string& term) {
    const std::string kind = term.substr(0, term.find(':'));
    const bool named = term.find(':') != std::string::npos;
    if (kind == "talk" || kind == "room" || kind == "window" || kind == "camera" || kind == "shows") return true;
    return named ? kind == "event" : kind.empty() || kind == "click" || kind == "something" || kind == "nothing" || kind == "no click" || kind == "absent";
}

bool holds(const std::string& term, const ShipFact& f) {
    const std::size_t colon = term.find(':');
    const std::string kind = term.substr(0, colon), name = colon == std::string::npos ? "*" : trimmed(term.substr(colon + 1));
    if (kind == "no click") return !f.click;
    if (kind == "absent" || !f.click) return false;
    if (kind.empty() || kind == "click") return true;
    if (kind == "something") return !silent(f);
    if (kind == "nothing") return silent(f);
    if (kind == "talk") return any_fits(name, f.talks);
    if (kind == "shows") return any_fits(name, f.shown);
    if (kind == "camera") return !f.camera.empty() && ship_name_fits(name, f.camera);
    if (kind == "event") return any_fits(name, f.events) || (same_word(name, "camera") && (!f.camera.empty() || any_fits("*_camera", f.events)));
    const std::string& got = kind == "room" ? f.leads_to : f.window;
    return !got.empty() && ship_name_fits(name, got);
}

template <class Each>
bool each_way(const std::string& expected, const Each& all_of_one) {
    const std::vector<std::string> ways = cut(expected, '|');
    if (ways.empty()) return all_of_one(std::vector<std::string>{std::string()});
    return std::any_of(ways.begin(), ways.end(), [&](const std::string& w) { return all_of_one(w.empty() ? std::vector<std::string>{std::string()} : cut(w, '+')); });
}

std::string got_of(const ShipFact& f) {
    std::string out;
    const auto add = [&out](const std::string& s) { out += (out.empty() ? "" : " + ") + s; };
    for (const std::string& t : f.talks) add("talk:" + t);
    if (!f.leads_to.empty()) add("room:" + f.leads_to);
    if (!f.window.empty()) add("window:" + f.window);
    if (!f.camera.empty()) add("camera:" + f.camera);
    for (const std::string& t : f.shown) add("shows:" + t);
    if (out.empty()) out = f.click ? "nothing" : "no click";
    if (f.click && silent(f))
        for (const std::string& e : f.events) add("event:" + e);
    return out;
}

bool exact(const std::string& term) {
    const std::size_t colon = term.find(':');
    const std::string kind = term.substr(0, colon), name = colon == std::string::npos ? std::string() : trimmed(term.substr(colon + 1));
    return (kind == "talk" || kind == "window") && !name.empty() && name != "*";
}

std::string place_of(const ShipFact& f) { return (f.who.empty() ? "#" + std::to_string(f.placed) : f.who) + " in " + f.room + ": "; }

}

bool ship_name_fits(const std::string& pattern, const std::string& name) {
    std::size_t p = 0, n = 0, star = std::string::npos, from = 0;
    while (n < name.size()) {
        if (p < pattern.size() && pattern[p] == '*') star = p++, from = n;
        else if (p < pattern.size() && same(pattern[p], name[n])) ++p, ++n;
        else if (star != std::string::npos) p = star + 1, n = ++from;
        else return false;
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

std::vector<ShipWire> read_ship_wires(const std::string& text, std::vector<std::string>& bad) {
    std::vector<ShipWire> out;
    std::stringstream in(text);
    int line = 0;
    for (std::string one; std::getline(in, one);) {
        ++line;
        if (line == 1 && one.compare(0, 3, "\xEF\xBB\xBF") == 0) one.erase(0, 3);
        one = trimmed(one);
        if (one.empty() || one[0] == '#') continue;
        const auto wrong = [&](const std::string& why) { bad.push_back("wire list, line " + std::to_string(line) + ": " + why); };
        std::vector<std::string> parts = cut(one, ';');
        if (parts.size() == 3) parts.emplace_back();
        if (parts.size() != 4) {
            wrong("four parts are needed: after mission; room; who or what; expected");
            continue;
        }
        if (parts[2].empty()) {
            wrong("nobody is named");
            continue;
        }
        std::string unknown;
        each_way(parts[3], [&](const std::vector<std::string>& terms) {
            for (const std::string& t : terms)
                if (!known(t) && unknown.empty()) unknown = t;
            return false;
        });
        if (!unknown.empty()) {
            wrong("\"" + unknown + "\" is no result; known are click, something, nothing, no click, absent, talk:, room:, window:, camera:, shows:, event:");
            continue;
        }
        out.push_back({line, parts[0], parts[1], parts[2], parts[3]});
    }
    return out;
}

ShipAnswer answer_ship_wire(const ShipWire& wire, const std::vector<ShipFact>& facts) {
    const bool button = wire.who.compare(0, std::string(kButton).size(), kButton) == 0;
    const std::string who = button ? trimmed(wire.who.substr(std::string(kButton).size())) : wire.who;
    const bool absent = each_way(wire.expected, [](const std::vector<std::string>& t) { return t.size() == 1 && t[0] == "absent"; });
    bool stop = false, room = false;
    const ShipFact* seen = nullptr;
    const ShipFact* clicked = nullptr;
    const ShipFact* elsewhere = nullptr;
    const bool anywhere = wire.room.empty() || wire.room == "*";
    std::vector<std::string> others;
    for (const ShipFact& f : facts) {
        if (wire.after != "*" && f.after != wire.after) continue;
        stop = true;
        if (!wire.room.empty() && !ship_name_fits(wire.room, f.room)) continue;
        room = true;
        if (f.who.empty() && f.placed == 0) continue;
        if (anywhere && !elsewhere && each_way(wire.expected, [&](const std::vector<std::string>& terms) {
                return std::any_of(terms.begin(), terms.end(), exact) && std::all_of(terms.begin(), terms.end(), [&](const std::string& t) { return holds(t, f); });
            }))
            elsewhere = &f;
        if (f.button != button) continue;
        if (who[0] == '#' ? who.substr(1) != std::to_string(f.placed) : !ship_name_fits(who, f.who)) continue;
        if (each_way(wire.expected, [&](const std::vector<std::string>& terms) { return std::all_of(terms.begin(), terms.end(), [&](const std::string& t) { return holds(t, f); }); }))
            return {kFound, got_of(f)};
        if (!seen) seen = &f;
        if (f.click && !clicked) clicked = &f;
        if (const std::string one = place_of(f) + got_of(f); f.click && others.size() < kMostOthers && std::find(others.begin(), others.end(), one) == others.end()) others.push_back(one);
    }
    if (elsewhere) return {kElsewhere, place_of(*elsewhere) + got_of(*elsewhere)};
    if (clicked && others.size() > 1) {
        std::string all;
        for (const std::string& one : others) all += (all.empty() ? "" : " / ") + one;
        return {kOther, all};
    }
    if (clicked) return {kOther, got_of(*clicked)};
    if (seen) return {kNoClick, got_of(*seen)};
    if (!stop) return {kNotFound, "this stop was not looked at"};
    if (!room) return {kNotFound, "this room was not reached"};
    return {absent ? kFound : kNotFound, absent ? "absent" : ""};
}

}
