#include "omc/video/film_marks.hpp"

#include <cstdio>
#include <cstdlib>

namespace omc::video {

namespace {

constexpr std::size_t kShortest = 3, kMostWords = 512;

bool word_char(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

}

std::string film_words(const std::uint8_t* bytes, std::size_t count) {
    std::string out, run;
    const auto keep = [&] {
        if (run.size() >= kShortest) out += (out.empty() ? "" : " ") + run;
        run.clear();
    };
    for (std::size_t i = 0; i < count && out.size() + run.size() < kMostWords; ++i) {
        if (bytes[i] >= 32 && bytes[i] < 127) run.push_back(char(bytes[i]));
        else keep();
    }
    keep();
    return out;
}

bool film_says(const std::string& words, const std::string& name) {
    if (name.empty()) return false;
    for (std::size_t at = words.find(name); at != std::string::npos; at = words.find(name, at + 1)) {
        const std::size_t end = at + name.size();
        if ((at == 0 || !word_char(words[at - 1])) && (end >= words.size() || !word_char(words[end]))) return true;
    }
    return false;
}

std::string film_mark_name(const FilmMark& mark, const std::vector<std::string>& names) {
    std::string found;
    for (const std::string& name : names) {
        if (!film_says(mark.text, name)) continue;
        if (!found.empty()) return {};
        found = name;
    }
    return found;
}

void trace_film_marks(const std::string& path, const std::vector<FilmMark>& marks, const std::vector<std::string>& notes) {
    static const bool on = std::getenv("OMC_FILM_MARKS_TRACE") != nullptr;
    if (!on) return;
    for (const std::string& note : notes) std::fprintf(stderr, "[filmmark] %s: %s\n", path.c_str(), note.c_str());
    for (const FilmMark& m : marks) std::fprintf(stderr, "[filmmark] %s: stream %d at %.3f s '%s'\n", path.c_str(), m.stream, m.seconds, m.text.c_str());
}

}
