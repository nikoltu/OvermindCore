#include "omc/app/plan.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <istream>
#include <map>
#include <sstream>

namespace omc::app::plan {

namespace {

struct Shape {
    Verb verb;
    int least, most;
};

const std::map<std::string, Shape>& verbs() {
    static const std::map<std::string, Shape> all{
        {"go", {Verb::Go, 1, 1}},         {"walk", {Verb::Walk, 1, 1}},     {"hold", {Verb::Hold, 1, 1}},     {"wait", {Verb::Wait, 0, 0}},
        {"destroy", {Verb::Destroy, 1, 1}}, {"hunt", {Verb::Hunt, 1, 1}},   {"collect", {Verb::Collect, 1, 1}}, {"escort", {Verb::Escort, 1, 1}},
        {"order", {Verb::Order, 2, 3}},   {"mine", {Verb::Mine, 0, 1}},     {"train", {Verb::Train, 1, 2}},   {"build", {Verb::Build, 1, 2}},
        {"supply", {Verb::Supply, 1, 1}}, {"fill", {Verb::Fill, 1, 1}},     {"repair", {Verb::Repair, 0, 1}}, {"rest", {Verb::Rest, 1, 1}},
        {"cast", {Verb::Cast, 4, 5}},     {"scenes", {Verb::Scenes, 1, 1}},
        {"press", {Verb::Press, 1, 1}},   {"answer", {Verb::Answer, 1, 1}}};
    return all;
}

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool number(const std::string& s, double& out) {
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    return !s.empty() && end && !*end && out >= 0;
}

bool tagged(const std::string& s, char tag, int& id) {
    if (s.size() < 2 || s[0] != tag || !std::all_of(s.begin() + 1, s.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) return false;
    id = std::atoi(s.c_str() + 1);
    return true;
}

bool read_which(std::string s, Which& out) {
    if (tagged(s, 'U', out.unit)) return true;
    const std::size_t colon = s.find(':');
    if (tagged(s.substr(0, colon), 'p', out.player)) {
        if (colon == std::string::npos) return true;
        s = s.substr(colon + 1);
    }
    if (s.empty() || !std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; }) || !std::isalpha(static_cast<unsigned char>(s[0]))) return false;
    out.type = s;
    return true;
}

bool read_when(const std::vector<std::string>& words, std::size_t& at, When& out) {
    static const std::map<std::string, When::Kind> kinds{{"time", When::Kind::Time},   {"army", When::Kind::Army},         {"count", When::Kind::Count},
                                                         {"gone", When::Kind::Gone},   {"minerals", When::Kind::Minerals}, {"gas", When::Kind::Gas}};
    if (at >= words.size()) return false;
    const auto kind = kinds.find(words[at++]);
    if (kind == kinds.end()) return false;
    out.kind = kind->second;
    if (out.kind == When::Kind::Count || out.kind == When::Kind::Gone)
        if (at >= words.size() || !read_goal(words[at++], out.goal)) return false;
    return out.kind == When::Kind::Gone || (at < words.size() && number(words[at++], out.amount));
}

std::string read_tail(const std::vector<std::string>& words, std::size_t at, Line& out) {
    while (at < words.size()) {
        const std::string key = words[at++];
        if (key == "until") {
            if (!read_when(words, at, out.until)) return "until needs time N, army N, count WHAT N, gone WHAT, minerals N or gas N";
            continue;
        }
        if (at >= words.size()) return key + " needs a value";
        const std::string& value = words[at++];
        if (key == "at") {
            if (!read_where(value, out.at)) return "no place: " + value;
        } else if (key == "max") {
            if (!number(value, out.limit) || out.limit <= 0) return "max needs seconds";
        } else if (key == "with") {
            std::stringstream types(value);
            for (std::string type; std::getline(types, type, ',');) out.with.insert(type);
        } else {
            return "unknown word: " + key;
        }
    }
    return {};
}

bool read_ability(const std::string& word, Line& out) {
    const std::size_t comma = word.find(',');
    out.ability = word.substr(0, comma);
    double index = 0;
    if (comma != std::string::npos && !number(word.substr(comma + 1), index)) return false;
    out.command = int(index);
    return !out.ability.empty();
}

std::string read_words(const std::vector<std::string>& w, Line& out) {
    switch (out.verb) {
        case Verb::Go:
        case Verb::Walk:
        case Verb::Hold: return read_where(w[0], out.at) ? "" : "no place: " + w[0];
        case Verb::Mine:
        case Verb::Rest: return w.empty() || number(w[0], out.amount) ? "" : "no number: " + w[0];
        case Verb::Scenes:
            out.side = w[0];
            return w[0] == "skip" || w[0] == "watch" ? "" : "scenes skip or scenes watch";
        case Verb::Press: {
            out.side = w[0];
            int item = 0;
            const bool named = w[0].find('/') != std::string::npos || tagged(w[0], 'D', item);
            return named || (number(w[0], out.amount) && out.amount >= 1) ? "" : "press needs a text key, D and an id, or the number of a button";
        }
        case Verb::Answer:
            out.side = w[0];
            return w[0] == "yes" || w[0] == "no" || (number(w[0], out.amount) && out.amount >= 1) ? "" : "answer yes, no or the number of a button";
        case Verb::Wait: return {};
        case Verb::Repair: return w.empty() || read_goal(w[0], out.goal) ? "" : "no target: " + w[0];
        default: break;
    }
    if (!read_goal(w[0], out.goal)) return "no target: " + w[0];
    if (out.verb == Verb::Order) {
        if (!read_ability(w[1], out)) return "no ability: " + w[1];
        return w.size() < 3 || (number(w[2], out.amount) && out.amount >= 1) ? "" : "no number: " + w[2];
    }
    if (out.verb == Verb::Cast) {
        out.side = w[2];
        if (!read_ability(w[1], out)) return "no ability: " + w[1];
        if (w[2] != "enemy" && w[2] != "hurt") return "cast at enemy or at hurt";
        if (!number(w[3], out.range)) return "no range: " + w[3];
        out.amount = 1;
        return w.size() < 5 || number(w[4], out.amount) ? "" : "no number: " + w[4];
    }
    if (out.verb >= Verb::Train && out.verb <= Verb::Fill && out.goal.which.type.empty()) return "a type is needed";
    return w.size() < 2 || number(w[1], out.amount) ? "" : "no number: " + w[1];
}

std::string read_line(const std::vector<std::string>& words, Line& out) {
    const auto shape = verbs().find(words[0]);
    if (shape == verbs().end()) return "unknown word: " + words[0];
    out.verb = shape->second.verb;
    static const std::set<std::string> tails{"at", "with", "max", "until"};
    std::size_t end = 1;
    while (end < words.size() && !tails.count(words[end])) ++end;
    const std::vector<std::string> own(words.begin() + 1, words.begin() + std::ptrdiff_t(end));
    if (int(own.size()) < shape->second.least || int(own.size()) > shape->second.most) return words[0] + ": wrong number of words";
    if (std::string bad = read_words(own, out); !bad.empty()) return bad;
    if (std::string bad = read_tail(words, end, out); !bad.empty()) return bad;
    const bool ends = out.limit > 0 || out.until.kind != When::Kind::None;
    return out.verb == Verb::Wait && !ends ? "wait needs until or max" : "";
}

}

bool read_where(const std::string& word, Where& out) {
    const std::size_t wave = word.find('~');
    const std::string s = word.substr(0, wave);
    if (wave != std::string::npos && (!number(word.substr(wave + 1), out.radius) || out.radius <= 0)) return false;
    out.kind = Where::Kind::Home;
    if (s == "home") return true;
    out.kind = Where::Kind::Point;
    if (tagged(s, 'P', out.id)) return true;
    out.kind = Where::Kind::Region;
    if (tagged(s, 'R', out.id)) return true;
    out.kind = Where::Kind::Spot;
    if (const std::size_t comma = s.find(','); comma != std::string::npos) return number(s.substr(0, comma), out.x) && number(s.substr(comma + 1), out.y);
    out.kind = Where::Kind::Units;
    return read_which(s, out.units);
}

bool read_goal(const std::string& word, Goal& out) {
    out.text = word;
    const std::size_t at = word.find('@');
    if (at != std::string::npos && !read_where(word.substr(at + 1), out.at)) return false;
    return read_which(word.substr(0, at), out.which);
}

const Plan* Reading::find(const std::string& mission) const {
    for (const Plan& p : plans)
        if (p.mission == lower(mission)) return &p;
    return nullptr;
}

Reading read(std::istream& in) {
    Reading out;
    int at = 0;
    for (std::string text; std::getline(in, text);) {
        ++at;
        std::stringstream all(text.substr(0, text.find('#')));
        std::vector<std::string> words;
        for (std::string w; all >> w;) words.push_back(w);
        if (words.empty()) continue;
        std::string bad;
        if (words[0] == "mission") {
            if (words.size() != 2) bad = "mission needs one name";
            else if (out.find(words[1])) bad = "this mission has a plan already: " + words[1];
            else out.plans.push_back({lower(words[1]), {}});
        } else if (out.plans.empty()) {
            bad = "the first line names the mission";
        } else {
            Line line;
            line.number = at;
            for (const std::string& w : words) line.text += (line.text.empty() ? "" : " ") + w;
            bad = read_line(words, line);
            if (bad.empty()) out.plans.back().lines.push_back(std::move(line));
        }
        if (!bad.empty()) out.errors.push_back("line " + std::to_string(at) + ": " + bad);
    }
    return out;
}

}
