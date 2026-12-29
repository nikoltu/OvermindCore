#pragma once

#include <cctype>
#include <string>

namespace omc::formats {

inline bool film_file(const std::string& path) {
    if (path.size() <= 4) return false;
    std::string end = path.substr(path.size() - 4);
    for (char& c : end) c = char(std::tolower(static_cast<unsigned char>(c)));
    return end == ".ogv" || end == ".ogg";
}

}
