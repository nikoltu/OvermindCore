#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace omc::video {

struct FilmMark {
    double seconds = 0.0;
    int stream = 0;
    std::string text;
};

std::string film_words(const std::uint8_t* bytes, std::size_t count);
bool film_says(const std::string& words, const std::string& name);
std::string film_mark_name(const FilmMark& mark, const std::vector<std::string>& names);
void trace_film_marks(const std::string& path, const std::vector<FilmMark>& marks, const std::vector<std::string>& notes);

}
