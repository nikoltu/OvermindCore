#include "melee_models_internal.hpp"

#include <algorithm>
#include <cctype>

#include "omc/casc/storage.hpp"
#include "omc/data/actor_model.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app {

namespace {

std::string lowered(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<std::string> shipped_layers(const casc::Storage& store) {
    static const std::string kFolder = "/assets/textures/";
    std::vector<std::string> out;
    for (const auto& [path, key] : store.mndx().enumerate()) {
        if (path.size() < 24 || path.compare(path.size() - 4, 4, ".dds") != 0) continue;
        const std::string low = lowered(path);
        const std::size_t at = low.find(kFolder);
        if (at == std::string::npos || low.find("base.sc2assets") == std::string::npos) continue;
        const bool layer = low.find("_diffuse", at) != std::string::npos || low.find("_normal", at) != std::string::npos ||
                           low.find("_specular", at) != std::string::npos || low.find("_emissive", at) != std::string::npos;
        if (layer) out.push_back(path.substr(at + 1));
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

}

MeleeModels::Wardrobe& MeleeModels::wardrobe(casc::Storage& store, const std::string& token) {
    const auto known = wardrobes_.find(token);
    if (known != wardrobes_.end()) return known->second;
    Wardrobe& w = wardrobes_[token];
    bool story = false;
    data::Catalog& cat = unit_catalog(store, token, story);
    w.model = data::unit_model_id(cat, token);
    for (const core::XmlNode& n : cat.resolved("CModel", w.model)) {
        if (n.name == "TextureAppliedGroups") w.groups.push_back(lowered(n.attr_or("value", "")));
        if (n.name != "TextureDeclares") continue;
        campaign::TextureDeclare d;
        d.prefix = n.attr_or("Prefix", "");
        for (const core::XmlNode& c : n.children)
            if (c.name == "Adaptions") d.slots.emplace_back(lowered(c.attr_or("TriggerOnSubstring", "")), lowered(c.attr_or("Slot", "")));
        if (!d.prefix.empty()) w.declares.push_back(std::move(d));
    }
    return w;
}

const formats::Model* MeleeModels::dressed_model(casc::Storage& store, const formats::Model& body, const std::string& token, const std::string& expression,
                                                  std::uint32_t pick) {
    Wardrobe& w = wardrobe(store, token);
    if (!w.listed && !w.declares.empty()) {
        if (layer_pictures_.empty()) layer_pictures_ = shipped_layers(store);
        w.pictures = campaign::declared_pictures(layer_pictures_, w.declares);
    }
    w.listed = true;
    if (w.pictures.empty()) return &body;
    campaign::TextureWish wish = campaign::texture_wish(expression);
    wish.all.insert(wish.all.end(), w.groups.begin(), w.groups.end());
    const std::string chosen = campaign::choose_picture(w.pictures, w.declares, wish, pick);
    if (chosen.empty()) return &body;
    TexturedSlot& kept = textured_[{&body, "dress " + chosen}];
    if (kept.body_id == body.identity.value()) return kept.changed ? kept.model.get() : &body;
    kept.body_id = body.identity.value();
    formats::Model own = body;
    kept.changed = campaign::dress_model(own, w.pictures, w.declares, chosen);
    if (!kept.changed) return &body;
    bind_story_textures(store, own);
    if (!kept.model) kept.model = std::make_unique<formats::Model>();
    *kept.model = std::move(own);
    return kept.model.get();
}

}
