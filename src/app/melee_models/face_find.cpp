#include "omc/app/face_find.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iterator>
#include <utility>

#include "melee_models_internal.hpp"
#include "omc/data/actor_model.hpp"

namespace omc::app {

const data::Catalog& FaceFinder::mission() {
    if (!mission_ && open_mission_) mission_ = open_mission_();
    if (!mission_) mission_ = std::make_unique<data::Catalog>();
    return *mission_;
}

const data::Catalog* FaceFinder::story() {
    if (!story_ && open_story_) story_ = open_story_();
    open_story_ = nullptr;
    return story_.get();
}

const data::Catalog& FaceFinder::of_unit(const std::string& unit) {
    const data::Catalog& own = mission();
    if (own.find("CActorUnit", data::unit_actor_id(own, unit))) return own;
    const data::Catalog* other = story();
    return other && other->find("CActorUnit", unit) ? *other : own;
}

const data::Catalog* FaceFinder::of_model(const std::string& model) {
    if (mission().find("CModel", model)) return &mission();
    const data::Catalog* other = story();
    return other && other->find("CModel", model) ? other : nullptr;
}

static std::string plain_path(std::string path) {
    for (char& c : path) c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
    return path;
}

static std::string model_text(const data::Catalog& cat, const std::string& id, const char* field) {
    const std::string text = cat.scalar("CModel", id, field).value_or(std::string());
    return text.empty() ? text : cat.expand_entry_tokens("CModel", id, text);
}

static bool names_a_face(const data::Catalog& cat, const std::string& id) {
    const data::Catalog::Entry* e = cat.find("CModel", id);
    for (int depth = 0; e && depth < 16; ++depth) {
        for (const core::XmlNode& n : e->own)
            if (n.name == "FacialController") return true;
        e = e->parent.empty() ? nullptr : cat.find("CModel", e->parent);
    }
    return false;
}

static std::map<std::string, std::vector<std::uint32_t>> looks_by_face(const data::Catalog& cat) {
    std::map<std::string, std::vector<std::uint32_t>> out;
    for (const std::string& id : cat.ids("CModel")) {
        if (!names_a_face(cat, id)) continue;
        const std::string face = model_text(cat, id, "FacialController");
        const std::uint32_t key = formats::model_file_key(model_text(cat, id, "Model"));
        if (face.empty() || !key) continue;
        std::vector<std::uint32_t>& keys = out[plain_path(face)];
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
    }
    return out;
}

std::vector<std::uint32_t> FaceFinder::looks_of(const std::string& file) {
    std::vector<std::uint32_t> out;
    for (const data::Catalog* cat : {mission_.get(), story_.get()}) {
        if (!cat) continue;
        const auto [at, fresh] = looks_.try_emplace(cat);
        if (fresh) at->second = looks_by_face(*cat);
        const auto keys = at->second.find(plain_path(file));
        if (keys != at->second.end()) out.insert(out.end(), keys->second.begin(), keys->second.end());
    }
    return out;
}

render::FaceFound FaceFinder::find(const render::FaceName& who) {
    render::FaceFound out;
    std::vector<std::string> ids;
    if (!who.model.empty()) ids.push_back(who.model);
    if (!who.unit.empty()) {
        const data::Catalog& cat = of_unit(who.unit);
        const std::string actor = data::unit_actor_id(cat, who.unit);
        const auto named = [&](const char* field, const std::string& other) {
            std::string id = cat.scalar("CActorUnit", actor, field).value_or(std::string());
            for (std::size_t at; (at = id.find("##unitName##")) != std::string::npos;) id.replace(at, 12, who.unit);
            return id.empty() ? other : id;
        };
        const std::string body = named("Model", actor), face = named("PortraitModel", who.unit + "Portrait");
        ids.push_back(who.window ? face : body);
        ids.push_back(who.window ? body : face);
    }
    mission();
    for (const std::string& id : ids) {
        const data::Catalog* cat = of_model(id);
        out.file = cat ? model_text(*cat, id, "FacialController") : std::string();
        if (!out.file.empty()) break;
    }
    std::replace(out.file.begin(), out.file.end(), '\\', '/');
    out.looks = looks_of(out.file);
    return out;
}

render::FaceStage::Find face_finder(const casc::Storage& store, std::vector<std::string> mission_roots) {
    static const std::vector<std::string> kFiles{"ActorData.xml", "ModelData.xml"};
    const auto mission = [from = &store, roots = std::move(mission_roots)] {
        auto cat = std::make_unique<data::Catalog>();
        if (roots.empty()) cat->load_files(*from, kFiles);
        else cat->load_root_files(*from, roots, kFiles);
        return cat;
    };
    const auto story = [from = &store]() -> std::unique_ptr<data::Catalog> {
        if (story_portrait_old() || std::getenv("OMC_NO_STORY_MODELS")) return nullptr;
        auto cat = std::make_unique<data::Catalog>();
        cat->load_files(*from, kFiles);
        cat->load_root_files(*from, {std::begin(kStoryDataRoots), std::end(kStoryDataRoots)}, kFiles);
        return cat;
    };
    return [finder = std::make_shared<FaceFinder>(mission, story)](const render::FaceName& who) { return finder->find(who); };
}

}
