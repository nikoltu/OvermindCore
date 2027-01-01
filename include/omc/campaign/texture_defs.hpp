#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "omc/campaign/texture_words.hpp"
#include "omc/formats/m3.hpp"

namespace omc::campaign {

struct TextureDef {
    std::string parent, file, slot, layer;
    std::int32_t component = 0;
};

class TextureDefs {
public:
    void add_catalog_xml(const std::vector<std::uint8_t>& xml);
    TextureDef find(const std::string& id) const;
    std::size_t size() const { return raw_.size(); }

private:
    std::map<std::string, TextureDef> raw_;
};

bool put_texture(const formats::Model& body, formats::Model& to, const TextureDef& def, const std::string& file,
                 const std::vector<TextureDeclare>& declares = {});

}
