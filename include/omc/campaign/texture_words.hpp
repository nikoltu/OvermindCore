#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "omc/formats/m3.hpp"

namespace omc::campaign {

struct TextureWish {
    std::vector<std::string> all, any, none;
    bool fits(const std::vector<std::string>& words) const;
};

struct TextureDeclare {
    std::string prefix;
    std::vector<std::pair<std::string, std::string>> slots;
    std::string slot_of(const std::string& picture) const;
};

TextureWish texture_wish(const std::string& expression);
std::vector<std::string> texture_words(const std::string& picture);
std::vector<std::string> declared_pictures(const std::vector<std::string>& shipped, const std::vector<TextureDeclare>& declares);
std::string choose_picture(const std::vector<std::string>& declared, const std::vector<TextureDeclare>& declares, const TextureWish& wish, std::uint32_t pick);
bool dress_model(formats::Model& model, const std::vector<std::string>& declared, const std::vector<TextureDeclare>& declares, const std::string& chosen);

}
