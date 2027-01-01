#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include "omc/campaign/portraits.hpp"

namespace omc::campaign {

namespace {

std::vector<std::string> message_args(const std::string& message) {
    std::vector<std::string> out;
    std::string word;
    int depth = 0;
    bool open = false;
    for (const char ch : message) {
        if (ch == '{' && depth++ == 0) {
            open = true;
            continue;
        }
        if (ch == '}' && depth > 0 && --depth == 0) continue;
        if (depth == 0 && std::isspace(static_cast<unsigned char>(ch))) {
            if (open || !word.empty()) out.push_back(word);
            word.clear();
            open = false;
            continue;
        }
        word += ch;
    }
    if (open || !word.empty()) out.push_back(word);
    return out;
}

bool has_flag(const std::string& arg, const std::string& flag) {
    std::size_t from = 0;
    while (from <= arg.size()) {
        const std::size_t to = std::min(arg.find_first_of(", ", from), arg.size());
        if (arg.compare(from, to - from, flag) == 0) return true;
        from = to + 1;
    }
    return false;
}

bool is_option(const std::string& arg) {
    if (arg.empty()) return true;
    if (std::isdigit(static_cast<unsigned char>(arg[0])) || arg[0] == '-') return true;
    for (const char* flag : {"PlayForever", "NonLooping", "Looping", "FullMatch", "Instant", "IGNORE", "AsDuration", "AsTimeScale", "AsAutomatic", "ContentPlayOnce", "ClosingFull"})
        if (has_flag(arg, flag)) return true;
    return false;
}

std::string clip_arg(const std::vector<std::string>& args, std::size_t at) { return at < args.size() && !is_option(args[at]) ? args[at] : std::string(); }

}

void Portraits::start_base(Portrait& p, std::int64_t tick) {
    if (p.base.animation.empty()) {
        start(p, p.idle, true, tick);
        return;
    }
    const std::int64_t since = p.base.start;
    start(p, p.base.animation, !p.base.holds, tick);
    p.animation_start = since;
    p.holds = p.base.holds;
    p.clip = p.base.name;
}

void Portraits::resume_base(Portrait& p, std::int64_t tick) {
    if (p.clip == p.base.name && p.animation == p.base.animation) return;
    start_base(p, tick);
    p.animation_end = 0;
}

bool Portraits::clip_message(std::int32_t id, const std::string& message, std::int64_t tick) {
    const std::vector<std::string> args = message_args(message);
    Portrait* p = find(id);
    if (!p || p->source != PortraitSource::Model || args.size() < 2) return false;
    const std::string &verb = args[0], &name = args[1];
    if (verb == "AnimPlay") {
        std::string props;
        bool forever = false, once = false;
        std::size_t k = 2;
        for (; k < args.size() && !is_option(args[k]); ++k) props += (props.empty() ? "" : " ") + args[k];
        for (; k < args.size(); ++k) {
            forever = forever || has_flag(args[k], "PlayForever");
            once = once || has_flag(args[k], "NonLooping");
        }
        if (props.empty()) return false;
        if (forever) {
            p->base = {name, props, once, tick};
            p->closing.clear();
            start_base(*p, tick);
            return true;
        }
        start(*p, props, false, tick);
        p->clip = name;
        return true;
    }
    if (verb == "AnimBracketStart") {
        const std::string opening = clip_arg(args, 2), content = clip_arg(args, 3), closing = clip_arg(args, 4);
        if (opening.empty() && content.empty()) return false;
        p->base = {name, content.empty() ? opening : content, content.empty(), tick};
        if (opening.empty()) start_base(*p, tick);
        else start(*p, opening, false, tick);
        p->clip = name;
        p->closing = closing;
        return true;
    }
    if (verb != "AnimClear" && verb != "AnimBracketStop") return false;
    const bool top = p->clip == name;
    const std::string closing = p->base.name == name ? p->closing : std::string();
    if (p->base.name == name) {
        p->base = {};
        p->closing.clear();
    }
    if (!top) return true;
    if (verb == "AnimBracketStop" && !closing.empty()) start(*p, closing, false, tick);
    else start_base(*p, tick);
    return true;
}

}
