#include "melee_models_internal.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <optional>
#include <utility>
#include <vector>

#include "omc/app/glaze_version.hpp"
#include "omc/casc/storage.hpp"
#include "omc/core/par_rows.hpp"
#include "omc/data/actor_model.hpp"
#include "omc/data/catalog.hpp"
#include "omc/formats/m3.hpp"
#include "omc/render/anim.hpp"
#include "omc/render/quality.hpp"
#include "omc/render/texture_decode.hpp"
#include "omc/render/vertex_ao.hpp"

namespace omc::app {

const formats::Model* MeleeModels::unit_splat(casc::Storage& store, const std::string& unit_id) {
    if (unit_id.empty()) return nullptr;
    if (auto it = splats_.find(unit_id); it != splats_.end())
        return it->second.vertex_count == 0 && !it->second.materials.empty() ? &it->second : nullptr;
    data::Catalog& cat = catalog(store);
    if (!splat_index_built_) {
        splat_index_built_ = true;
        for (const std::string& id : cat.ids("CActorSplat")) {
            const data::Catalog::Entry* e = cat.find("CActorSplat", id);
            if (!e) continue;
            const std::string* un = e->attr("unitName");
            if (!un || un->empty() || *un == "Bogus" || *un == "BogusBurrowed") continue;
            splat_actor_by_unit_.emplace(*un, id);
        }
        if (!std::getenv("OMC_NO_BIRTH_SPLAT"))
            for (const std::string& id : cat.ids("CActorSplat"))
                for (const core::XmlNode& n : cat.resolved("CActorSplat", id)) {
                    if (n.name != "On") continue;
                    const std::string* terms = n.attr("Terms");
                    const std::string* send = n.attr("Send");
                    if (!terms || !send || *send != "Create" || terms->compare(0, 10, "UnitBirth.") != 0) continue;
                    const std::string who = terms->substr(10, terms->find(';') == std::string::npos ? std::string::npos : terms->find(';') - 10);
                    if (!who.empty() && who != "*" && who.find("##") == std::string::npos) splat_actor_by_unit_.emplace(who, id);
                }
    }
    formats::Model model;
    auto it = splat_actor_by_unit_.find(unit_id);
    if (it != splat_actor_by_unit_.end()) {
        model = load_splat_model(store, it->second);
        const std::optional<std::string> mid = cat.scalar("CActorSplat", it->second, "Model");
        if (auto sc = cat.scalar("CModel", mid ? *mid : it->second, "ScaleMax")) {
            const float v = std::strtof(sc->c_str(), nullptr);
            if (v > 0.0f) splat_scale_by_unit_[unit_id] = v;
        }
    }
    if (model.materials.empty() && !std::getenv("OMC_NO_ACTOR_SPLAT")) {
        std::string created;
        for (const core::XmlNode& n : cat.resolved("CActorUnit", unit_id)) {
            if (n.name != "On") continue;
            const std::string* terms = n.attr("Terms");
            const std::string* send = n.attr("Send");
            if (!terms || !send || send->compare(0, 7, "Create ") != 0 || terms->compare(0, 14, "BehaviorLevel.") != 0) continue;
            const std::string target = send->substr(7);
            if (target.find("Splat") != std::string::npos && cat.find("CModel", target)) created = target;
        }
        if (!created.empty()) {
            model = load_splat_model(store, created);
            if (!model.materials.empty()) actor_created_splats_.insert(unit_id);
        }
    }
    formats::Model& slot = splats_[unit_id];
    slot = std::move(model);
    return slot.vertex_count == 0 && !slot.materials.empty() ? &slot : nullptr;
}

bool MeleeModels::prepare_decal_model(formats::Model& model, const std::string& label) {
    std::vector<formats::M3Projector> flat;
    for (const formats::M3Projector& pj : model.projectors) {
        if (pj.material_type != 3 || pj.material_index >= model.composites.size()) {
            flat.push_back(pj);
            continue;
        }
        for (const formats::M3CompositeChild& ch : model.composites[pj.material_index].children) {
            if (!ch.resolved || ch.type != 1) continue;
            formats::M3Projector c = pj;
            c.material_type = 1;
            c.material_index = ch.index;
            flat.push_back(std::move(c));
        }
    }
    model.projectors = std::move(flat);
    if (model.projectors.empty()) return false;
    static const bool kRest = std::getenv("OMC_DECAL_REST_VALUES") != nullptr;
    int stand = -1;
    for (std::size_t si = 0; si < model.sequences.size() && stand < 0; ++si)
        if (model.sequences[si].name.compare(0, 5, "Stand") == 0) stand = int(si);
    if (kRest || stand < 0) {
        for (formats::M3Material& mat : model.materials)
            mat.layers.erase(std::remove_if(mat.layers.begin(), mat.layers.end(),
                                            [](const formats::M3Layer& L) { return L.usage == "AlphaMask2"; }),
                             mat.layers.end());
        return true;
    }
    const std::uint32_t s = std::uint32_t(stand);
    for (formats::M3Material& mat : model.materials)
        for (formats::M3Layer& L : mat.layers) {
            formats::M3Layer::AnimRefs& a = L.anim;
            float v[3];
            render::animated_layer_field(model, s, a.bright_mult_interp, a.bright_mult_flags, a.bright_mult_id, 0.0f, 1, &a.bright_mult, v);
            a.bright_mult = v[0];
            render::animated_layer_field(model, s, a.midtone_interp, a.midtone_flags, a.midtone_id, 0.0f, 1, &a.midtone_offset, v);
            a.midtone_offset = v[0];
            render::animated_layer_field(model, s, a.brightness_interp, a.brightness_flags, a.brightness_id, 0.0f, 1, &a.brightness, v);
            a.brightness = v[0];
            render::animated_layer_field(model, s, a.uv_offset_interp, a.uv_offset_flags, a.uv_offset_id, 0.0f, 2, a.uv_offset, v);
            a.uv_offset[0] = v[0]; a.uv_offset[1] = v[1];
            render::animated_layer_field(model, s, a.uv_angle_interp, a.uv_angle_flags, a.uv_angle_id, 0.0f, 3, a.uv_angle, v);
            for (int k = 0; k < 3; ++k) a.uv_angle[k] = v[k];
            render::animated_layer_field(model, s, a.uv_tiling_interp, a.uv_tiling_flags, a.uv_tiling_id, 0.0f, 2, a.uv_tiling, v);
            a.uv_tiling[0] = v[0]; a.uv_tiling[1] = v[1];
            if (std::getenv("OMC_SPLAT_TRACE"))
                std::fprintf(stderr, "[decalstand] %s %s %s '%s' mult %.3f add %.3f bright %.3f uvoff %.3f,%.3f uvang %.3f tile %.3f,%.3f\n", label.c_str(), mat.name.c_str(),
                             L.usage.c_str(), L.image_path.c_str(), double(a.bright_mult), double(a.midtone_offset), double(a.brightness), double(a.uv_offset[0]),
                             double(a.uv_offset[1]), double(a.uv_angle[2]), double(a.uv_tiling[0]), double(a.uv_tiling[1]));
        }
    return true;
}

const MeleeModels::GroundDecal* MeleeModels::unit_ground_decal(casc::Storage& store, const std::string& unit_id) {
    if (unit_id.empty()) return nullptr;
    if (auto it = ground_decals_.find(unit_id); it != ground_decals_.end())
        return it->second.model.projectors.empty() ? nullptr : &it->second;
    GroundDecal& slot = ground_decals_[unit_id];
    data::Catalog& cat = catalog(store);
    const auto pair_of = [](const std::string& v, float* out) {
        char* end = nullptr;
        out[0] = std::strtof(v.c_str(), &end);
        if (end && *end == ',') out[1] = std::strtof(end + 1, nullptr);
    };
    for (const core::XmlNode& mn : cat.resolved("CActorUnit", unit_id)) {
        if (mn.name != "Macros") continue;
        const std::string* macro = mn.attr("value");
        if (!macro || !cat.find("CActorEventMacro", *macro)) continue;
        for (const core::XmlNode& on : cat.resolved("CActorEventMacro", *macro)) {
            if (on.name != "On") continue;
            const std::string* send = on.attr("Send");
            if (!send || send->compare(0, 7, "Create ") != 0) continue;
            const std::string actor = send->substr(7);
            if (!cat.find("CActorModel", actor)) continue;
            std::string ops;
            for (const core::XmlNode& hn : cat.resolved("CActorModel", actor))
                if (hn.name == "HostSiteOps")
                    if (const std::string* o = hn.attr("Ops")) ops = *o;
            GroundDecal g;
            bool has_offset = false;
            std::size_t p = 0;
            while (p < ops.size()) {
                std::size_t e = ops.find(' ', p);
                if (e == std::string::npos) e = ops.size();
                const std::string op = ops.substr(p, e - p);
                p = e + 1;
                if (op.empty()) continue;
                if (cat.find("CActorSiteOpForward", op)) {
                    if (auto v = cat.scalar("CActorSiteOpForward", op, "Forward")) {
                        pair_of(*v, g.forward);
                        g.has_forward = true;
                    }
                } else if (cat.find("CActorSiteOpLocalOffset", op)) {
                    if (auto v = cat.scalar("CActorSiteOpLocalOffset", op, "LocalOffset")) {
                        pair_of(*v, g.offset);
                        has_offset = true;
                    }
                }
            }
            if (!g.has_forward || !has_offset) continue;
            if (auto sc = cat.scalar("CActorModel", actor, "Scale")) {
                const float v = std::strtof(sc->c_str(), nullptr);
                if (v > 0.0f) g.scale = v;
            }
            std::optional<std::string> mid = cat.scalar("CActorModel", actor, "Model");
            if (!mid) mid = actor;
            const std::optional<std::string> path = cat.scalar("CModel", *mid, "Model");
            if (!path) continue;
            std::string rel = *path;
            for (char& c : rel)
                if (c == '\\') c = '/';
            for (const char* root : kAssetRoots) {
                try {
                    g.model = formats::M3::parse(store.read_by_name(std::string(root) + rel)).decode_model();
                } catch (const std::exception&) {
                    continue;
                }
                if (!g.model.projectors.empty()) break;
            }
            if (g.model.projectors.empty() || g.model.vertex_count != 0) continue;
            if (!prepare_decal_model(g.model, unit_id)) continue;
            slot = std::move(g);
            return &slot;
        }
    }
    return nullptr;
}

formats::Model MeleeModels::load_splat_model(casc::Storage& store, const std::string& actor_id) {
    data::Catalog& cat = catalog(store);
    formats::Model model;
    std::optional<std::string> model_id = cat.scalar("CActorSplat", actor_id, "Model");
    if (!model_id) model_id = actor_id;
    if (auto path = cat.scalar("CModel", *model_id, "Model")) {
        std::string rel = *path;
        for (char& c : rel)
            if (c == '\\') c = '/';
        std::string rel00 = rel;
        if (rel00.size() > 3 && rel00.compare(rel00.size() - 3, 3, ".m3") == 0) rel00.insert(rel00.size() - 3, "_00");
        for (const char* root : kAssetRoots) {
            bool ok = false;
            for (const std::string& r : {rel, rel00}) {
                try {
                    model = formats::M3::parse(store.read_by_name(std::string(root) + r)).decode_model();
                    ok = !model.materials.empty();
                } catch (const std::exception&) { ok = false; }
                if (ok) break;
            }
            if (ok) break;
        }
    }
    return model;
}

const formats::Model* MeleeModels::actor_splat(casc::Storage& store, const std::string& actor_id) {
    if (actor_id.empty()) return nullptr;
    if (auto it = actor_splats_.find(actor_id); it != actor_splats_.end())
        return it->second.vertex_count == 0 && !it->second.materials.empty() ? &it->second : nullptr;
    formats::Model& slot = actor_splats_[actor_id];
    slot = load_splat_model(store, actor_id);
    return slot.vertex_count == 0 && !slot.materials.empty() ? &slot : nullptr;
}

const formats::Model* MeleeModels::doodad_model(casc::Storage& store, const std::string& type,
                                                int variation) {
    const std::string key = doodad_key(type, variation);
    const auto drawable = [](const formats::Model& dm) {
        const bool mesh = dm.vertex_count > 0 && !(dm.regions.empty() && !dm.terrain_regions.empty());
        return mesh || !dm.particles.empty() || !dm.ribbons.empty() || !dm.lights.empty();
    };
    if (auto it = doodads_.find(key); it != doodads_.end())
        return drawable(it->second) ? &it->second : nullptr;
    formats::Model model;
    const auto unresolved = [&model] { return model.vertex_count == 0 && model.projectors.empty(); };
    data::Catalog& cat = catalog(store);
    std::optional<std::string> model_id = cat.scalar("CActorDoodad", type, "Model");
    if (!model_id) model_id = type;
    {
        if (std::optional<std::string> path = cat.scalar("CModel", *model_id, "Model")) {
            std::string rel = *path;
            for (char& c : rel)
                if (c == '\\') c = '/';
            const std::string vrel = with_variation(rel, variation);
            for (const char* root : kAssetRoots)
                if (try_decode(store, std::string(root) + vrel, model)) break;
            if (unresolved() && vrel != rel)
                for (const char* root : kAssetRoots)
                    if (try_decode(store, std::string(root) + rel, model)) break;
            if (unresolved() && rel.size() > 3 &&
                rel.compare(rel.size() - 3, 3, ".m3") == 0) {
                std::size_t i = rel.size() - 3;
                while (i > 0 && std::isdigit(static_cast<unsigned char>(rel[i - 1]))) --i;
                const bool already_numbered = i != rel.size() - 3 && i > 0 && rel[i - 1] == '_';
                if (!already_numbered && cat.scalar("CModel", *model_id, "VariationCount")) {
                    const std::string base = rel.substr(0, rel.size() - 3);
                    char suf[16];
                    std::snprintf(suf, sizeof(suf), "_%02d.m3", variation > 0 ? variation : 0);
                    for (const char* root : kAssetRoots)
                        if (try_decode(store, std::string(root) + base + suf, model)) break;
                    if (unresolved() && variation > 0)
                        for (const char* root : kAssetRoots)
                            if (try_decode(store, std::string(root) + base + "_00.m3", model)) break;
                }
            }
        }
    }
    if (unresolved()) {
        char vsuf[16];
        std::snprintf(vsuf, sizeof(vsuf), "_%02d.m3", variation);
        for (const char* root : kAssetRoots) {
            bool got = false;
            for (const char* suf :
                 {static_cast<const char*>(vsuf), "_00.m3", ".m3", "_01.m3"}) {
                const std::string name =
                    std::string(root) + "Assets/Doodads/" + type + "/" + type + suf;
                if (try_decode(store, name, model)) { got = true; break; }
            }
            if (got) break;
        }
    }
    if (!drawable(model) && model.projectors.empty() && model.terrain_regions.empty()) doodad_misses_.insert(type);
    if (std::getenv("OMC_X_RGB_NO_CUTOUT"))
        for (formats::M3Material& mat : model.materials) {
            bool mask = false, rgb = false;
            for (const formats::M3Layer& ly : mat.layers) {
                if (ly.usage == "AlphaMask") mask = true;
                if (ly.usage == "Diffuse") rgb = !ly.raw_record.empty() && ly.word44 == 0;
            }
            if (rgb && !mask) mat.cutout_thresh = 0;
        }
    if (!std::getenv("OMC_NO_TEXTURE_SETS")) apply_texture_declares(store, cat, *model_id, texture_prop_, model);
    if (std::getenv("OMC_VERTEX_AO") && cat.find("CModel", *model_id)) {
        bool ao_data = false;
        for (const core::XmlNode& n : cat.resolved("CModel", *model_id)) {
            if (n.name != "Flags") continue;
            const std::string* ix = n.attr("index");
            const std::string* v = n.attr("value");
            if (ix && v && *ix == "AOData") ao_data = *v != "0";
        }
        if (ao_data) {
            render::VertexAoParams ap;
            if (const char* e = std::getenv("OMC_VERTEX_AO_REACH")) ap.reach = float(std::atof(e));
            if (const char* e = std::getenv("OMC_VERTEX_AO_RAYS")) ap.rays = std::atoi(e);
            if (const char* e = std::getenv("OMC_VERTEX_AO_STRENGTH")) ap.strength = float(std::atof(e));
            ap.ground = std::getenv("OMC_VERTEX_AO_GROUND") != nullptr;
            render::bake_vertex_ao(model, ap);
            if (std::getenv("OMC_VERTEX_AO_TRACE")) {
                std::size_t dark = 0;
                unsigned lo = 255;
                for (const std::uint8_t a : model.vertex_ao) { if (a < 230) ++dark; lo = std::min(lo, unsigned(a)); }
                std::fprintf(stderr, "[vao] %s verts %u baked %zu under 0.9: %zu lowest %u\n", type.c_str(), model.vertex_count, model.vertex_ao.size(), dark, lo);
            }
        }
    }
    auto [it, _] = doodads_.emplace(key, std::move(model));
    return drawable(it->second) ? &it->second : nullptr;
}

void MeleeModels::set_tileset(casc::Storage& store, const std::string& tileset) {
    texture_prop_.clear();
    if (tileset.empty()) return;
    std::optional<std::string> p = catalog(store).scalar("CTerrain", tileset, "TextureProp");
    if (!p && !std::getenv("OMC_TEXTURE_PROP_ID_OLD")) p = tileset;
    if (p)
        for (char c : *p) texture_prop_ += char(std::tolower(static_cast<unsigned char>(c)));
    if (!texture_prop_.empty()) {
        std::vector<std::string> loaded;
        for (const auto& kv : models_)
            if (kv.first.find('@') == std::string::npos && kv.first.find('\x1f') == std::string::npos) loaded.push_back(kv.first);
        for (const std::string& t : loaded) resolve_one(store, t);
    }
}

const formats::Model* MeleeModels::doodad_projectors(casc::Storage& store, const std::string& type, int variation) {
    doodad_model(store, type, variation);
    const std::string key = doodad_key(type, variation);
    const auto it = doodads_.find(key);
    return it != doodads_.end() && !it->second.projectors.empty() ? &it->second : nullptr;
}

const formats::Model* MeleeModels::foliage_model(casc::Storage& store, const std::string& id, int variation) {
    const std::string key = doodad_key("foliage:" + id, variation);
    if (auto it = doodads_.find(key); it != doodads_.end()) return it->second.vertex_count > 0 ? &it->second : nullptr;
    formats::Model model;
    std::string low = id;
    for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
    char suffix[16];
    std::snprintf(suffix, sizeof(suffix), "_%02d", variation < 0 ? 0 : variation);
    for (const char* root : kAssetRoots)
        if (try_decode(store, std::string(root) + "assets/foliage/" + low + "/" + low + suffix + ".m3", model)) break;
    const auto it = doodads_.emplace(key, std::move(model)).first;
    return it->second.vertex_count > 0 ? &it->second : nullptr;
}

const formats::Model* MeleeModels::doodad_terrain(casc::Storage& store, const std::string& type, int variation) {
    doodad_model(store, type, variation);
    const std::string key = doodad_key(type, variation);
    const auto it = doodads_.find(key);
    return it != doodads_.end() && !it->second.terrain_regions.empty() ? &it->second : nullptr;
}

bool MeleeModels::doodad_adjusts_terrain(casc::Storage& store, const std::string& type) {
    data::Catalog& cat = catalog(store);
    std::optional<std::string> model_id = cat.scalar("CActorDoodad", type, "Model");
    if (!model_id) model_id = type;
    if (!cat.find("CModel", *model_id)) return false;
    bool on = false;
    for (const core::XmlNode& n : cat.resolved("CModel", *model_id)) {
        if (n.name != "Flags") continue;
        const std::string* ix = n.attr("index");
        const std::string* v = n.attr("value");
        if (ix && v && *ix == "AdjustTerrain") on = *v != "0";
    }
    return on;
}

}
