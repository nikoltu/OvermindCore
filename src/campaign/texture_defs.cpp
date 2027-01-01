#include "omc/campaign/texture_defs.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "omc/core/xml.hpp"
#include "omc/formats/film_name.hpp"

namespace omc::campaign {

namespace {

std::string lowered(std::string s) {
    for (char& c : s) c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}

void TextureDefs::add_catalog_xml(const std::vector<std::uint8_t>& xml) {
    const core::XmlNode root = core::xml_parse(xml);
    const core::XmlNode* cat = root.name == "Catalog" ? &root : nullptr;
    if (!cat)
        for (const core::XmlNode& c : root.children)
            if (c.name == "Catalog") cat = &c;
    if (!cat) return;
    for (const core::XmlNode& e : cat->children) {
        if (e.name != "CTexture") continue;
        const std::string* id = e.attr("id");
        if (!id) continue;
        TextureDef& d = raw_[*id];
        if (const std::string* parent = e.attr("parent")) d.parent = *parent;
        for (const core::XmlNode& f : e.children) {
            const std::string value = f.attr_or("value", "");
            if (f.name == "File") {
                d.file = value;
                std::replace(d.file.begin(), d.file.end(), '\\', '/');
            } else if (f.name == "Slot") {
                d.slot = value;
            } else if (f.name == "Component") {
                d.component = std::int32_t(std::atoi(value.c_str()));
                d.layer = !value.empty() && std::isalpha(static_cast<unsigned char>(value[0])) ? value : std::string();
            }
        }
    }
}

TextureDef TextureDefs::find(const std::string& id) const {
    TextureDef out;
    std::string at = id;
    for (int depth = 0; depth < 16 && !at.empty(); ++depth) {
        const auto it = raw_.find(at);
        if (it == raw_.end()) break;
        if (out.file.empty()) out.file = it->second.file;
        if (out.slot.empty()) out.slot = it->second.slot;
        if (!out.component) out.component = it->second.component;
        if (out.layer.empty()) out.layer = it->second.layer;
        at = it->second.parent;
    }
    if (out.slot.empty() && formats::film_file(out.file)) out.slot = "video";
    return out;
}

static bool declared_place(const std::string& path, const std::string& slot, const std::vector<TextureDeclare>& declares) {
    return std::any_of(declares.begin(), declares.end(), [&](const TextureDeclare& d) { return !d.prefix.empty() && d.slot_of(path) == slot; });
}

bool put_texture(const formats::Model& body, formats::Model& to, const TextureDef& def, const std::string& file, const std::vector<TextureDeclare>& declares) {
    struct Place {
        std::size_t material, layer;
    };
    const std::string slot = lowered(def.slot), usage = lowered(def.layer);
    std::vector<Place> named, only, declared;
    for (std::size_t m = 0; m < body.materials.size(); ++m)
        for (std::size_t l = 0; l < body.materials[m].layers.size(); ++l) {
            const formats::M3Layer& layer = body.materials[m].layers[l];
            if (layer.image_path.empty() || (!usage.empty() && lowered(layer.usage) != usage)) continue;
            if (!usage.empty()) only.push_back({m, l});
            if (!slot.empty() && lowered(layer.image_path).find(slot) != std::string::npos) named.push_back({m, l});
            if (!slot.empty() && declared_place(lowered(layer.image_path), slot, declares)) declared.push_back({m, l});
        }
    const std::vector<Place>& at = !named.empty() ? named : !declared.empty() ? declared : only;
    const auto path = [&](const Place& p) { return lowered(body.materials[p.material].layers[p.layer].image_path); };
    const bool sure = !file.empty() && !at.empty() && std::all_of(at.begin(), at.end(), [&](const Place& p) { return path(p) == path(at.front()); });
    static const bool trace = std::getenv("OMC_TEXTURE_SELECT_TRACE") != nullptr;
    if (trace) {
        std::fprintf(stderr, "[texture] slot '%s' component %d '%s' file '%s' %s '%s'\n", def.slot.c_str(), int(def.component), def.layer.c_str(), def.file.c_str(),
                     sure ? "replaces" : file.empty() ? "is not in the install" : at.empty() ? "has no layer in" : "fits several pictures in",
                     sure ? path(at.front()).c_str() : body.name.c_str());
        if (!sure)
            for (const formats::M3Material& m : body.materials)
                for (const formats::M3Layer& l : m.layers)
                    if (!l.image_path.empty()) std::fprintf(stderr, "[texture]   material '%s' layer %s '%s'\n", m.name.c_str(), l.usage.c_str(), l.image_path.c_str());
    }
    if (!sure) return false;
    for (const Place& p : at) {
        formats::M3Layer& layer = to.materials[p.material].layers[p.layer];
        layer.image_path = file;
        layer.inline_rgba.clear();
        layer.inline_w = layer.inline_h = 0;
    }
    return true;
}

}
