#include "melee_models_internal.hpp"
#include "model_parts.hpp"

#include <unordered_map>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iterator>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "omc/app/glaze_version.hpp"
#include "omc/campaign/texture_defs.hpp"
#include "omc/casc/storage.hpp"
#include "omc/core/env_once.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/core/par_rows.hpp"
#include "omc/data/actor_model.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/melee_mods.hpp"
#include "omc/formats/m3.hpp"
#include "omc/render/anim.hpp"
#include "omc/render/quality.hpp"
#include "omc/render/texture_decode.hpp"
#include "omc/render/vertex_ao.hpp"

namespace omc::app {

namespace {

struct Fallback {
    const char* token;
    const char* suffixes[3];
};
const Fallback kFallbacks[] = {
    {"CommandCenter",
     {"Assets/Buildings/Terran/CommandCenterEx1/CommandCenterEx1.m3",
      "Assets/Buildings/Terran/CommandCenter/CommandCenter.m3", nullptr}},
    {"SCV", {"Assets/Units/Terran/SCV/SCV.m3", nullptr, nullptr}},
    {"Barracks",
     {"Assets/Buildings/Terran/Barracks/Barracks.m3", nullptr, nullptr}},
    {"Marine", {"Assets/Units/Terran/Marine/Marine.m3", nullptr, nullptr}},
    {"MineralField",
     {"Assets/Buildings/Resources/CrystalsLow/CrystalsLow_00.m3",
      "Assets/Buildings/Resources/Crystals/Crystals_00.m3", nullptr}},
    {"VespeneGeyser",
     {"Assets/Buildings/Resources/VespeneGeyser_Ex2/VespeneGeyser_Ex2_Low.m3",
      "Assets/Buildings/Resources/VespeneGeyser/VespeneGeyser.m3", nullptr}},
    {"SupplyDepot", {"Assets/Buildings/Terran/SupplyDepot/SupplyDepot.m3", nullptr, nullptr}},
    {"Marauder", {"Assets/Units/Terran/Marauder/Marauder.m3", nullptr, nullptr}},
    {"Nexus", {"Assets/Buildings/Protoss/Nexus/Nexus.m3", nullptr, nullptr}},
    {"Pylon", {"Assets/Buildings/Protoss/Pylon/Pylon.m3", nullptr, nullptr}},
    {"Probe", {"Assets/Units/Protoss/Probe/Probe.m3", nullptr, nullptr}},
    {"Zealot", {"Assets/Units/Protoss/Zealot/Zealot.m3", nullptr, nullptr}},
    {"Stalker", {"Assets/Units/Protoss/Stalker/Stalker.m3", nullptr, nullptr}},
    {"Hatchery", {"Assets/Buildings/Zerg/Hatchery/Hatchery.m3", nullptr, nullptr}},
    {"Drone", {"Assets/Units/Zerg/Drone/Drone.m3", nullptr, nullptr}},
    {"Zergling", {"Assets/Units/Zerg/Zergling/Zergling.m3", nullptr, nullptr}},
    {"Roach", {"Assets/Units/Zerg/Roach/Roach.m3", nullptr, nullptr}},
};

}

bool try_decode(casc::Storage& store, const std::string& name, formats::Model& out) {
    if (!read_model(store, name, out)) return false;
    out.file_key = formats::model_file_key(name);
    return out.vertex_count > 0 && !out.indices.empty();
}

void apply_texture_declares(casc::Storage& store, const data::Catalog& cat, const std::string& model_id,
                            const std::string& prop, formats::Model& model) {
    if (prop.empty() || model.materials.empty() || !cat.find("CModel", model_id)) return;
    auto lower = [](std::string s) { for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; };
    struct Decl { std::string prefix; std::vector<std::string> subs; bool all = false; };
    std::vector<Decl> decls;
    for (const core::XmlNode& n : cat.resolved("CModel", model_id)) {
        if (n.name != "TextureDeclares") continue;
        Decl d;
        d.prefix = lower(n.attr_or("Prefix", ""));
        for (const core::XmlNode& c : n.children) {
            if (c.name != "Adaptions") continue;
            const std::string* s = c.attr("TriggerOnSubstring");
            if (s && !s->empty()) d.subs.push_back(lower(*s)); else d.all = true;
        }
        if (!d.prefix.empty() && (d.all || !d.subs.empty())) decls.push_back(std::move(d));
    }
    if (decls.empty()) return;
    for (formats::M3Material& mat : model.materials)
        for (formats::M3Layer& layer : mat.layers) {
            if (layer.image_path.size() < 5) continue;
            std::string p = layer.image_path;
            for (char& c : p) if (c == '\\') c = '/';
            const std::size_t slash = p.find_last_of('/');
            const std::string base = lower(slash == std::string::npos ? p : p.substr(slash + 1));
            if (base.size() < 5 || base.compare(base.size() - 4, 4, ".dds") != 0) continue;
            for (const Decl& d : decls) {
                if (base.compare(0, d.prefix.size(), d.prefix) != 0) continue;
                bool hit = d.all;
                for (const std::string& s : d.subs) hit = hit || base.find(s) != std::string::npos;
                if (!hit) continue;
                const std::string cand = p.substr(0, p.size() - 4) + "_" + prop + ".dds";
                bool found = false;
                for (const char* root : kAssetRoots)
                    if (store.resolve_name_ci(std::string(root) + cand)) { found = true; break; }
                if (found) layer.image_path = cand;
                break;
            }
        }
}

bool asset_ships(const casc::Storage& store, const std::string& rel, bool story) {
    for (const char* root : kAssetRoots)
        if (store.resolve_name_ci(std::string(root) + rel)) return true;
    if (story)
        for (const char* root : kStoryAssetRoots)
            if (store.resolve_name_ci(std::string(root) + rel)) return true;
    return false;
}

namespace {

bool decode_rel(casc::Storage& store, const std::string& rel, formats::Model& out, bool story) {
    for (const char* root : kAssetRoots)
        if (try_decode(store, std::string(root) + rel, out)) return true;
    if (story)
        for (const char* root : kStoryAssetRoots)
            if (try_decode(store, std::string(root) + rel, out)) return true;
    return false;
}

}

void bind_story_textures(const casc::Storage& store, formats::Model& model) {
    for (formats::M3Material& mat : model.materials)
        for (formats::M3Layer& layer : mat.layers) {
            if (layer.image_path.empty()) continue;
            std::string rel = layer.image_path;
            for (char& c : rel)
                if (c == '\\') c = '/';
            if (asset_ships(store, rel, false)) continue;
            bool found = false;
            for (const char* root : kStoryAssetRoots)
                if (store.resolve_name_ci(std::string(root) + rel)) { layer.image_path = std::string(root) + rel; found = true; break; }
            if (found || OMC_ENV_ONCE("OMC_STORY_LANGUAGE_TEXTURES_OLD")) continue;
            for (const char* root : kStoryLanguageRoots)
                if (store.resolve_name_ci(std::string(root) + rel)) { layer.image_path = std::string(root) + rel; break; }
        }
}

static std::string shipped_picture(const casc::Storage& store, const std::string& rel) {
    if (rel.empty() || asset_ships(store, rel, false)) return rel;
    for (const char* root : kStoryAssetRoots)
        if (store.resolve_name_ci(std::string(root) + rel)) return std::string(root) + rel;
    for (const char* root : kStoryLanguageRoots)
        if (store.resolve_name_ci(std::string(root) + rel)) return std::string(root) + rel;
    return {};
}

const formats::Model* MeleeModels::textured_model(casc::Storage& store, const formats::Model& body, const std::vector<TexturePick>& picks,
                                                   const std::string& token) {
    std::string key;
    for (const TexturePick& p : picks) key += p.id + '\n' + p.slot + '\n' + p.file + '\n';
    TexturedSlot& kept = textured_[{&body, key}];
    if (kept.body_id == body.identity.value()) return kept.changed ? kept.model.get() : &body;
    if (!texture_defs_) {
        texture_defs_ = std::make_unique<campaign::TextureDefs>();
        std::vector<std::string> roots;
        for (const char* mod : data::kMeleeMods) roots.push_back(std::string("mods/") + mod + ".sc2mod/base.sc2data");
        roots.insert(roots.end(), std::begin(kStoryDataRoots), std::end(kStoryDataRoots));
        for (const std::string& root : roots) {
            try {
                texture_defs_->add_catalog_xml(store.read_by_name(root + "/GameData/TextureData.xml"));
            } catch (const std::exception&) {
            }
        }
    }
    formats::Model own = body;
    kept.body_id = body.identity.value();
    kept.changed = false;
    static const bool places_old = std::getenv("OMC_TEXTURE_PLACE_OLD") != nullptr;
    const std::vector<campaign::TextureDeclare> declares = token.empty() || places_old ? std::vector<campaign::TextureDeclare>{} : wardrobe(store, token).declares;
    for (const TexturePick& p : picks) {
        campaign::TextureDef def;
        if (p.id.empty()) {
            def.slot = p.slot;
            def.file = p.file;
        } else {
            def = texture_defs_->find(p.id);
        }
        if (campaign::put_texture(body, own, def, shipped_picture(store, def.file), declares)) kept.changed = true;
    }
    if (!kept.changed) return &body;
    if (!kept.model) kept.model = std::make_unique<formats::Model>();
    *kept.model = std::move(own);
    return kept.model.get();
}

void take_interpolation(formats::Model& model, const formats::Model& anims) {
    static const bool kOld = std::getenv("OMC_ANIM_INTERP_OLD") != nullptr;
    if (kOld) return;
    std::unordered_map<std::uint32_t, std::uint16_t> kinds;
    for (const formats::M3Bone& b : anims.bones)
        for (const formats::M3AnimRef* a : {&b.location, &b.rotation, &b.scale})
            if (a->anim_flags != 0 && a->interp != 0) kinds[a->anim_id] = a->interp;
    for (formats::M3Bone& b : model.bones)
        for (formats::M3AnimRef* a : {&b.location, &b.rotation, &b.scale})
            if (a->interp == 0)
                if (const auto it = kinds.find(a->anim_id); it != kinds.end()) a->interp = it->second;
}

void append_anims(formats::Model& model, formats::Model&& anims, bool replace_same, bool skip_same) {
    take_interpolation(model, anims);
    model.stg.resize(model.sequences.size());
    const std::uint32_t base = std::uint32_t(model.stc.size());
    const std::size_t own = model.sequences.size();
    for (std::size_t i = 0; i < anims.sequences.size(); ++i) {
        formats::M3STG g = i < anims.stg.size() ? anims.stg[i] : formats::M3STG{};
        for (std::uint32_t& idx : g.stc_indices) idx += base;
        std::size_t same = model.sequences.size();
        if (replace_same || skip_same)
            for (std::size_t j = 0; j < own; ++j)
                if (model.sequences[j].name == anims.sequences[i].name) { same = j; break; }
        if (same < model.sequences.size() && skip_same) continue;
        if (same < model.sequences.size()) {
            model.sequences[same] = anims.sequences[i];
            model.stg[same] = std::move(g);
        } else {
            model.sequences.push_back(anims.sequences[i]);
            model.stg.push_back(std::move(g));
        }
    }
    for (formats::M3STC& c : anims.stc) model.stc.push_back(std::move(c));
}

bool required_anims_wanted() { return std::getenv("OMC_NO_REQUIRED_ANIMS") == nullptr; }

std::vector<std::vector<std::string>> required_anim_files(const data::Catalog& cat, const std::string& model_id, bool story) {
    static const bool kStoryOnlyOld = std::getenv("OMC_STORY_ANIMS_OLD") != nullptr;
    std::vector<std::vector<std::string>> out;
    if (!cat.find("CModel", model_id)) return out;
    for (const core::XmlNode& n : cat.resolved("CModel", model_id)) {
        if (n.name != "RequiredAnims") continue;
        const std::string* v = n.attr("value");
        if (!v || v->empty()) continue;
        std::string rel = *v;
        for (char& c : rel)
            if (c == '\\') c = '/';
        std::vector<std::string>& names = out.emplace_back();
        for (const char* root : kAssetRoots) names.push_back(std::string(root) + rel);
        if (story || !kStoryOnlyOld)
            for (const char* root : kStoryAssetRoots) names.push_back(std::string(root) + rel);
    }
    return out;
}

void graft_required_anims(casc::Storage& store, const data::Catalog& cat, const std::string& model_id, formats::Model& model, bool story, bool add_missing) {
    static const bool kOverride = std::getenv("OMC_REQUIRED_ANIMS_OVERRIDE") != nullptr;
    static const bool kStandlessOld = std::getenv("OMC_ANIMS_STANDLESS_OLD") != nullptr;
    const bool had_own = !model.sequences.empty();
    if (had_own && !kStandlessOld && std::none_of(model.sequences.begin(), model.sequences.end(), [](const auto& q) { return q.name.rfind("Stand", 0) == 0; }))
        add_missing = true;
    if ((had_own && !kOverride && !add_missing) || !required_anims_wanted()) return;
    for (const std::vector<std::string>& names : required_anim_files(cat, model_id, story)) {
        formats::Model anims;
        bool got = false;
        for (const std::string& name : names)
            if (!got) got = read_model(store, name, anims) && !anims.sequences.empty();
        if (!got) continue;
        if (std::getenv("OMC_REQUIRED_ANIMS_TRACE"))
            std::fprintf(stderr, "[reqanims] %s: %zu clips from %s (model had %s)\n", model_id.c_str(), anims.sequences.size(), names.front().c_str(), had_own ? "its own" : "none");
        append_anims(model, std::move(anims), had_own && (!add_missing || kOverride), had_own && add_missing && !kOverride);
    }
}

namespace {

struct UnitModelSource {
    std::string model_id;
    std::optional<std::string> path;
};
UnitModelSource unit_model_source(const casc::Storage& store, const data::Catalog& cat, const std::string& unit_token, bool story) {
    UnitModelSource out;
    const std::string token = data::unit_actor_id(cat, unit_token);
    std::optional<std::string> am = cat.scalar("CActorUnit", token, "Model");
    out.model_id = (!am || am->empty() || am->find("##unitName##") != std::string::npos) ? token : *am;
    out.path = data::resolve_unit_model(cat, token);
    if (out.path && !OMC_ENV_ONCE("OMC_NO_UNIT_FAMILY_PATH") && cat.scalar("CModel", out.model_id, "VariationCount")) {
        const std::string& rel = *out.path;
        const std::size_t dot = rel.rfind(".m3");
        const bool numbered = dot != std::string::npos && dot >= 3 && rel[dot - 3] == '_' &&
                              std::isdigit(static_cast<unsigned char>(rel[dot - 2])) && std::isdigit(static_cast<unsigned char>(rel[dot - 1]));
        if (dot != std::string::npos && !numbered && !asset_ships(store, rel, story)) {
            const std::string fam = rel.substr(0, dot) + "_00" + rel.substr(dot);
            if (asset_ships(store, fam, story)) out.path = fam;
        }
    }
    if (OMC_ENV_ONCE("OMC_NO_OPTION_MODELSWAP") || !cat.find("CActorUnit", token)) return out;
    static const char* const kShaderNames[] = {"Low", "Medium", "High", "Ultra", "Extreme"};
    const std::string shader_term = render::quality_terms_old()
                                        ? std::string("Option Shader Ultra")
                                        : std::string("Option Shader ") + kShaderNames[std::min<int>(4, render::render_quality().shader_level)];
    for (const core::XmlNode& n : cat.resolved("CActorUnit", token)) {
        if (n.name != "On") continue;
        const std::string terms = n.attr_or("Terms", ""), send = n.attr_or("Send", "");
        if (terms.compare(0, 13, "ActorCreation") != 0 || terms.find(shader_term) == std::string::npos) continue;
        if (send.compare(0, 10, "ModelSwap ") != 0) continue;
        const std::string swap_id = send.substr(10);
        std::optional<std::string> sp = cat.scalar("CModel", swap_id, "Model");
        if (!sp || sp->empty()) continue;
        std::string rel = cat.expand_entry_tokens("CModel", swap_id, *sp);
        for (char& c : rel)
            if (c == '\\') c = '/';
        if (cat.scalar("CModel", swap_id, "VariationCount")) {
            const std::size_t dot = rel.rfind(".m3");
            const bool numbered = dot != std::string::npos && dot >= 3 && rel[dot - 3] == '_' &&
                                  std::isdigit(static_cast<unsigned char>(rel[dot - 2])) && std::isdigit(static_cast<unsigned char>(rel[dot - 1]));
            if (dot != std::string::npos && !numbered) rel = rel.substr(0, dot) + "_00" + rel.substr(dot);
        }
        out.model_id = swap_id;
        out.path = rel;
        break;
    }
    return out;
}

}

const std::vector<std::string>& MeleeModels::type_tokens() {
    static const std::vector<std::string> kTokens = {
        "CommandCenter", "SCV", "Barracks", "Marine", "MineralField", "VespeneGeyser"};
    return kTokens;
}

data::Catalog& MeleeModels::catalog(casc::Storage& store) {
    if (shared_catalog_) return *shared_catalog_;
    if (!catalog_ready_) {
        catalog_ = std::make_unique<data::Catalog>();
        try {
            catalog_->load_melee(store);
        } catch (const std::exception&) {
        }
        catalog_ready_ = true;
    }
    return *catalog_;
}

data::Catalog& MeleeModels::unit_catalog(casc::Storage& store, const std::string& token, bool& story) {
    story = false;
    data::Catalog& cat = catalog(store);
    if (token.empty() || OMC_ENV_ONCE("OMC_NO_STORY_MODELS") || cat.find("CActorUnit", data::unit_actor_id(cat, token))) return cat;
    if (!story_ready_) {
        const std::vector<std::string> roots(std::begin(kStoryDataRoots), std::end(kStoryDataRoots));
        if (!story_ids_ready_ && !std::getenv("OMC_STORY_SCAN_OLD") && !story_ids_apart(store, roots)) {
            OMC_PROF_SCOPE("models.story_ids");
            story_ids_ready_ = true;
            story_ids_ = data::Catalog::ids_in_roots(store, roots);
        }
        if (story_ids_ && !story_ids_->count(token)) return cat;
        open_story_catalog(store);
    }
    const bool found = story_catalog_->find("CActorUnit", token) != nullptr;
    if (std::getenv("OMC_PLACED_DROP_TRACE"))
        std::fprintf(stderr, "[story-model] %s -> %s\n", token.c_str(), found ? "campaign actor" : "none");
    if (!found) return cat;
    story = true;
    return *story_catalog_;
}

bool story_portrait_old() {
    static const bool old = [] {
        const char* e = std::getenv("OMC_STORY_PORTRAIT_OLD");
        return e && *e && *e != '0';
    }();
    return old;
}

void MeleeModels::open_story_catalog(casc::Storage& store) {
    const std::vector<std::string> roots(std::begin(kStoryDataRoots), std::end(kStoryDataRoots));
    if (story_ready_ || story_catalog_apart(store, roots)) return;
    OMC_PROF_SCOPE("models.story_catalog");
    story_ready_ = true;
    story_catalog_ = std::make_unique<data::Catalog>();
    try {
        story_catalog_->load_campaign(store, roots);
    } catch (const std::exception&) {
    }
}

data::Catalog& MeleeModels::portrait_catalog(casc::Storage& store, const std::string& unit_id, bool& story) {
    story = false;
    if (story_portrait_old()) return catalog(store);
    return unit_catalog(store, unit_id, story);
}

data::Catalog& MeleeModels::model_catalog(casc::Storage& store, const std::string& model_id, bool& story) {
    story = false;
    data::Catalog& cat = catalog(store);
    if (story_portrait_old() || cat.find("CModel", model_id)) return cat;
    open_story_catalog(store);
    if (!story_catalog_->find("CModel", model_id)) return cat;
    story = true;
    return *story_catalog_;
}

void MeleeModels::finish_story_portrait(casc::Storage& store, const data::Catalog& cat, const std::string& model_id, formats::Model& model) {
    bind_story_textures(store, model);
    graft_required_anims(store, cat, model_id, model, true, true);
}

std::size_t MeleeModels::memory_limit() {
    static const char* text = std::getenv("OMC_MODEL_LIMIT_MB");
    static const std::size_t limit = std::size_t(text ? std::max(0, std::atoi(text)) : 256) << 20;
    return limit;
}

std::set<std::string> MeleeModels::held_names() const {
    std::set<std::string> names;
    for (const auto& kv : models_) names.insert(names.end(), kv.first);
    return names;
}

void MeleeModels::drop_without_terrain(const std::set<std::string>& keep) {
    for (auto it = models_.begin(); it != models_.end();) {
        if (keep.count(it->first) || !it->second.terrain_regions.empty()) {
            ++it;
            continue;
        }
        unit_prop_done_.erase(it->first);
        anim_base_.erase(it->first);
        it = models_.erase(it);
    }
    weighed_count_ = 0;
}

bool MeleeModels::over_limit() const {
    if (memory_limit() == 0) return false;
    const std::size_t n = models_.size() + doodads_.size();
    if (n != weighed_count_) {
        weighed_count_ = n;
        weighed_bytes_ = memory_bytes(nullptr);
    }
    return weighed_bytes_ >= memory_limit();
}

void MeleeModels::ensure_all(casc::Storage& store, const std::vector<std::string>& tokens, std::size_t limit_bytes) {
    constexpr std::size_t kBatch = 8;
    if (limit_bytes && tokens.size() > kBatch) {
        for (std::size_t i = 0; i < tokens.size(); i += kBatch)
            ensure_all(store, {tokens.begin() + std::ptrdiff_t(i), tokens.begin() + std::ptrdiff_t(std::min(i + kBatch, tokens.size()))}, limit_bytes);
        return;
    }
    if (limit_bytes && memory_bytes(nullptr) >= limit_bytes) return;
    std::vector<std::string> todo;
    std::vector<std::vector<std::string>> names;
    for (const std::string& t : tokens) {
        if (t.empty() || models_.count(t) || std::find(todo.begin(), todo.end(), t) != todo.end()) continue;
        bool story = false;
        std::string model_id;
        todo.push_back(t);
        names.push_back(unit_candidates(store, t, story, model_id));
    }
    if (!std::getenv("OMC_MODEL_DECODE_SERIAL_OLD")) {
        std::vector<Decoded> out(todo.size());
        std::vector<char> ok(todo.size(), 0);
        core::RowPool::instance().run(0, int(todo.size()), 1, [&](int a, int b) {
            for (std::size_t i = std::size_t(a); i < std::size_t(b); ++i)
                for (const std::string& n : names[i])
                    if (try_decode(store, n, out[i].model)) { out[i].name = n; ok[i] = 1; break; }
        });
        for (std::size_t i = 0; i < todo.size(); ++i)
            if (ok[i]) decoded_[todo[i]] = std::move(out[i]);
    }
    for (const std::string& t : todo) resolve_one(store, t);
    decoded_.clear();
}

void MeleeModels::resolve_one(casc::Storage& store, const std::string& token) {
    static const bool kTwice = std::getenv("OMC_MODEL_DECODE_TWICE_OLD") != nullptr;
    std::optional<formats::Model> plain;
    std::string plain_name;
    if (auto it = decoded_.find(token); it != decoded_.end()) {
        plain = std::move(it->second.model);
        plain_name = std::move(it->second.name);
        decoded_.erase(it);
    }
    if (!texture_prop_.empty() && !std::getenv("OMC_NO_TEXTURE_SETS")) {
        const std::string pkey = token + "@" + texture_prop_;
        if (!unit_prop_done_.count(pkey)) {
            unit_prop_done_.insert(pkey);
            bool story = false;
            data::Catalog& cat = unit_catalog(store, token, story);
            const UnitModelSource src = unit_model_source(store, cat, token, story);
            const std::string model_id = src.model_id;
            bool declares = false;
            if (cat.find("CModel", model_id))
                for (const core::XmlNode& n : cat.resolved("CModel", model_id))
                    if (n.name == "TextureDeclares") { declares = true; break; }
            if (declares) {
                if (const std::optional<std::string>& path = src.path) {
                    formats::Model m;
                    bool had = false;
                    if (!kTwice && plain) {
                        for (const char* root : kAssetRoots) had = had || plain_name == std::string(root) + *path;
                        if (story)
                            for (const char* root : kStoryAssetRoots) had = had || plain_name == std::string(root) + *path;
                    }
                    if (had) m = *plain;
                    if (had || decode_rel(store, *path, m, story)) {
                            if (!kTwice && !had && !models_.count(token)) plain = m;
                            if (story) bind_story_textures(store, m);
                            graft_required_anims(store, cat, model_id, m, story);
                            std::string before, after;
                            for (const formats::M3Material& mat : m.materials)
                                for (const formats::M3Layer& l : mat.layers) before += l.image_path + "|";
                            apply_texture_declares(store, cat, model_id, texture_prop_, m);
                            for (const formats::M3Material& mat : m.materials)
                                for (const formats::M3Layer& l : mat.layers) after += l.image_path + "|";
                            if (after != before) models_.emplace(pkey, std::move(m));
                    }
                }
            }
        }
    }
    if (models_.count(token)) return;

    bool story = false;
    std::string model_id;
    const std::vector<std::string> candidates = unit_candidates(store, token, story, model_id);
    bool catalog_story = false;
    data::Catalog& ucat = unit_catalog(store, token, catalog_story);

    formats::Model model;
    if (plain) {
        model = std::move(*plain);
        if (story) bind_story_textures(store, model);
        graft_required_anims(store, ucat, model_id, model, story);
        models_.emplace(token, std::move(model));
        if (render::TextureDecodePool* pool = render::TextureDecodePool::existing()) pool->take("m3tok:" + token);
        return;
    }
    if (render::TextureDecodePool* pool = render::TextureDecodePool::existing())
        if (std::optional<render::DecodedTexture> d = pool->take("m3tok:" + token); d && d->ok && d->model) {
            model = std::move(*d->model);
            if (story) bind_story_textures(store, model);
            graft_required_anims(store, ucat, model_id, model, story);
            models_.emplace(token, std::move(model));
            return;
        }
    for (const std::string& name : candidates) {
        if (try_decode(store, name, model)) {
            if (story) bind_story_textures(store, model);
            graft_required_anims(store, ucat, model_id, model, story);
            models_.emplace(token, std::move(model));
            break;
        }
    }
}

std::vector<std::string> MeleeModels::unit_candidates(casc::Storage& store, const std::string& token, bool& story, std::string& model_id) {
    std::vector<std::string> candidates;
    story = false;
    data::Catalog& ucat = unit_catalog(store, token, story);
    const UnitModelSource src = unit_model_source(store, ucat, token, story);
    model_id = src.model_id;
    if (!story && !OMC_ENV_ONCE("OMC_CAMPAIGN_ASSET_MODELS_OLD") && src.path && !asset_ships(store, *src.path, false) && asset_ships(store, *src.path, true))
        story = true;
    const auto push_rel = [&](const std::string& rel) {
        for (const char* root : kAssetRoots) candidates.push_back(std::string(root) + rel);
        if (story)
            for (const char* root : kStoryAssetRoots) candidates.push_back(std::string(root) + rel);
    };
    if (src.path) push_rel(*src.path);
    if (auto path = data::resolve_unit_model(ucat, data::unit_actor_id(ucat, token))) push_rel(*path);
    for (const Fallback& fb : kFallbacks) {
        if (token != fb.token) continue;
        for (const char* suffix : fb.suffixes) {
            if (!suffix) break;
            for (const char* root : kAssetRoots)
                candidates.push_back(std::string(root) + suffix);
        }
    }
    return candidates;
}

bool MeleeModels::prefetch(casc::Storage& store, const std::string& token) {
    if (token.empty() || models_.count(token) || std::getenv("OMC_MODEL_DECODE_SYNC")) return true;
    render::TextureDecodePool& pool = render::TextureDecodePool::instance();
    const std::string key = "m3tok:" + token;
    if (pool.ready(key)) return true;
    if (pool.has(key)) return false;
    bool story = false;
    std::string model_id;
    std::vector<std::string> cands = unit_candidates(store, token, story, model_id);
    casc::Storage* st = &store;
    pool.request(key, [st, cands] {
        render::DecodedTexture d;
        formats::Model m;
        for (const std::string& name : cands)
            if (try_decode(*st, name, m)) {
                d.model = std::make_shared<formats::Model>(std::move(m));
                d.ok = true;
                break;
            }
        return d;
    });
    return false;
}

std::size_t MeleeModels::memory_bytes(std::size_t* count) const {
    auto vb = [](const auto& v) { return v.capacity() * sizeof(v[0]); };
    auto model_bytes = [&](const formats::Model& m) {
        std::size_t b = vb(m.positions) + vb(m.uvs) + vb(m.uvs1) + vb(m.vertex_colors) + vb(m.indices) + vb(m.regions) +
                        vb(m.materials) + vb(m.inverse_bind) + vb(m.vertex_bone_weights) + vb(m.vertex_bone_indices) +
                        vb(m.normals) + vb(m.tangents) + vb(m.normals_w) + vb(m.bones) + vb(m.sequences) + vb(m.attachments) + vb(m.attach_volumes) +
                        vb(m.particles) + vb(m.splat_weights) + vb(m.vertex_shade) + vb(m.vertex_ao) + vb(m.splat_height);
        for (const formats::M3Material& mat : m.materials)
            for (const formats::M3Layer& l : mat.layers) b += l.inline_rgba.capacity() + l.raw_record.capacity();
        for (const auto& s : m.splat_layers) b += s.rgba.capacity() + s.file.capacity();
        for (const auto& s : m.splat_normals) b += s.rgba.capacity() + s.file.capacity();
        for (const formats::M3STC& s : m.stc) {
            b += vb(s.anim_ids) + vb(s.anim_refs);
            for (const std::vector<formats::M3Track>& slot : s.sd)
                for (const formats::M3Track& t : slot) b += vb(t.keys) + vb(t.values) + vb(t.events);
        }
        return b;
    };
    std::size_t n = 0, b = 0;
    for (const auto* mp : {&models_, &doodads_, &carries_, &missiles_, &impacts_, &launches_, &burn_models_, &deaths_, &splats_, &actor_splats_})
        for (const auto& kv : *mp) { ++n; b += model_bytes(kv.second); }
    for (const auto& kv : beams_) { ++n; b += model_bytes(kv.second.model); }
    for (const auto& kv : scaffolds_) { ++n; b += model_bytes(kv.second.model); }
    for (const auto& kv : portraits_) { ++n; b += model_bytes(kv.second.model); }
    if (count) *count = n;
    return b;
}

void MeleeModels::load(casc::Storage& store) {
    for (const std::string& token : type_tokens()) resolve_one(store, token);
}

const formats::Model* MeleeModels::ensure_variation(casc::Storage& store, const std::string& token, unsigned pick) {
    if (token.empty()) return nullptr;
    bool story = false;
    data::Catalog& cat = unit_catalog(store, token, story);
    const UnitModelSource src = unit_model_source(store, cat, token, story);
    if (!src.path) return nullptr;
    const std::optional<std::string> vc = cat.scalar("CModel", src.model_id, "VariationCount");
    const int count = vc ? std::atoi(vc->c_str()) : 0;
    if (count <= 1) return nullptr;
    const std::size_t dot = src.path->rfind(".m3");
    if (dot == std::string::npos || dot < 3 || (*src.path)[dot - 3] != '_') return nullptr;
    char nn[16];
    std::snprintf(nn, sizeof nn, "%02u", pick % unsigned(count));
    const std::string rel = src.path->substr(0, dot - 2) + nn + src.path->substr(dot);
    const std::string key = token + "#v" + nn + (texture_prop_.empty() ? std::string() : "@" + texture_prop_);
    if (auto it = models_.find(key); it != models_.end()) return it->second.vertex_count ? &it->second : nullptr;
    formats::Model m;
    if (decode_rel(store, rel, m, story)) {
        if (story) bind_story_textures(store, m);
        graft_required_anims(store, cat, src.model_id, m, story);
        if (!texture_prop_.empty() && !std::getenv("OMC_NO_TEXTURE_SETS")) apply_texture_declares(store, cat, src.model_id, texture_prop_, m);
    }
    const formats::Model& kept = models_.emplace(key, std::move(m)).first->second;
    return kept.vertex_count ? &kept : nullptr;
}

const formats::Model* MeleeModels::ensure(casc::Storage& store, const std::string& token) {
    resolve_one(store, token);
    if (type_anims_.count(token) && !anim_base_.count(token)) apply_type_anims(store, token);
    return model_for(token);
}

bool MeleeModels::set_type_anims(casc::Storage& store, const std::string& token, const std::vector<TypeAnim>& files) {
    const auto it = type_anims_.find(token);
    if ((it == type_anims_.end() && files.empty()) || (it != type_anims_.end() && it->second == files && anim_base_.count(token))) return false;
    type_anims_[token] = files;
    resolve_one(store, token);
    return apply_type_anims(store, token);
}

void MeleeModels::clear_type_anims() {
    for (auto& [token, base] : anim_base_)
        if (auto it = models_.find(token); it != models_.end()) it->second = std::move(base);
    anim_base_.clear();
    type_anims_.clear();
}

bool MeleeModels::apply_type_anims(casc::Storage& store, const std::string& token) {
    static const bool plain_only = std::getenv("OMC_TYPE_ANIMS_TEXTURED_OLD") != nullptr;
    const bool applied = apply_type_anims(store, token, token);
    if (!texture_prop_.empty() && !plain_only) apply_type_anims(store, token, token + "@" + texture_prop_);
    return applied;
}

bool MeleeModels::apply_type_anims(casc::Storage& store, const std::string& token, const std::string& key) {
    const auto model = models_.find(key);
    if (model == models_.end() || !model->second.vertex_count) return false;
    const auto base = anim_base_.try_emplace(key, model->second).first;
    formats::Model made = base->second;
    for (const TypeAnim& f : type_anims_[token]) {
        formats::Model anims;
        bool got = false;
        const auto try_root = [&](const char* root) {
            if (got) return;
            try {
                anims = formats::M3::parse(store.read_by_name(std::string(root) + f.first)).decode_model();
                got = !anims.sequences.empty();
            } catch (const std::exception&) {
            }
        };
        for (const char* root : kStoryAssetRoots) try_root(root);
        for (const char* root : kAssetRoots) try_root(root);
        if (got) append_anims(made, std::move(anims), f.second, false);
    }
    model->second = std::move(made);
    weighed_count_ = 0;
    return true;
}

const formats::Model* MeleeModels::ensure_build(casc::Storage& store, const std::string& token) {
    const std::string key = token + "\x1f" "BuildModel";
    if (auto it = models_.find(key); it != models_.end()) return &it->second;

    auto path = data::resolve_build_model(catalog(store), token);
    if (!path) return nullptr;

    formats::Model model;
    for (const char* root : kAssetRoots) {
        if (try_decode(store, std::string(root) + *path, model)) {
            return &models_.emplace(key, std::move(model)).first->second;
        }
    }
    return nullptr;
}

std::string with_variation(const std::string& path, int variation) {
    if (variation <= 0) return path;
    const std::size_t dot = path.rfind(".m3");
    if (dot == std::string::npos || dot < 3) return path;
    std::size_t i = dot;
    while (i > 0 && std::isdigit(static_cast<unsigned char>(path[i - 1]))) --i;
    if (i == dot || i == 0 || path[i - 1] != '_') return path;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d", variation);
    return path.substr(0, i) + buf + path.substr(dot);
}

const formats::Model* MeleeModels::model_for(const std::string& type_token) const {
    if (!texture_prop_.empty())
        if (auto pit = models_.find(type_token + "@" + texture_prop_); pit != models_.end()) return &pit->second;
    auto it = models_.find(type_token);
    return it == models_.end() ? nullptr : &it->second;
}

std::vector<std::string> MeleeModels::resolved() const {
    std::vector<std::string> out;
    for (const std::string& token : type_tokens())
        if (models_.count(token)) out.push_back(token);
    return out;
}

}
