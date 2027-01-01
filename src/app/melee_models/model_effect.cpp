#include "melee_models_internal.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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

const formats::Model* MeleeModels::carry_model(casc::Storage& store, const std::string& node_type) {
    if (auto it = carries_.find(node_type); it != carries_.end())
        return it->second.vertex_count > 0 ? &it->second : nullptr;
    formats::Model model;
    data::Catalog& cat = catalog(store);
    std::string carry_id;
    for (const std::string& link : cat.array_links("CUnit", node_type, "BehaviorArray")) {
        const data::Catalog::Entry* be = cat.find("CBehavior", link);
        if (!be || be->tag != "CBehaviorResource") continue;
        if (auto cb = cat.scalar("CBehavior", link, "CarryResourceBehavior");
            cb && !cb->empty()) {
            carry_id = *cb;
            break;
        }
        if (auto def = cat.tag_default_scalar("CBehaviorResource", "CarryResourceBehavior");
            def && !def->empty()) {
            carry_id = *def;
            for (std::size_t at = carry_id.find("##id##"); at != std::string::npos;
                 at = carry_id.find("##id##", at))
                carry_id.replace(at, 6, link);
            if (!carry_id.empty()) break;
        }
    }
    if (!carry_id.empty()) {
        auto pth = cat.scalar("CModel", carry_id, "Model");
        if (std::optional<std::string> path = pth) {
            std::string rel = *path;
            for (char& c : rel)
                if (c == '\\') c = '/';
            for (const char* root : kAssetRoots)
                if (try_decode(store, std::string(root) + rel, model)) break;
        }
    }
    formats::Model& slot = carries_[node_type];
    slot = std::move(model);
    return slot.vertex_count > 0 ? &slot : nullptr;
}

const formats::Model* MeleeModels::death_model(casc::Storage& store, const std::string& actor_model_id, unsigned pick) {
    if (actor_model_id.empty()) return nullptr;
    static const bool kEmitterOnlyOld = std::getenv("OMC_DEATH_EMITTER_ONLY_OLD") != nullptr;
    auto usable = [](const formats::Model& m) { return m.vertex_count > 0 || (!kEmitterOnlyOld && !m.particles.empty()); };
    static const bool kVariationOld = std::getenv("OMC_DEATH_VARIATION_OLD") != nullptr;
    std::string slot_key = actor_model_id;
    int variations = 0;
    if (!kVariationOld) {
        data::Catalog& vcat = catalog(store);
        std::optional<std::string> vmid = vcat.scalar("CActorModel", actor_model_id, "Model");
        if (!vmid) vmid = actor_model_id;
        if (const auto vc = vcat.scalar("CModel", *vmid, "VariationCount")) variations = std::atoi(vc->c_str());
        if (variations > 1) slot_key += "#v" + std::to_string(pick % unsigned(variations));
    }
    if (auto it = deaths_.find(slot_key); it != deaths_.end())
        return usable(it->second) ? &it->second : nullptr;
    formats::Model model;
    data::Catalog& cat = catalog(store);
    std::optional<std::string> model_id = cat.scalar("CActorModel", actor_model_id, "Model");
    if (!model_id) model_id = actor_model_id;
    if (auto path = cat.scalar("CModel", *model_id, "Model")) {
        std::string rel = *path;
        static const bool kRawPath = std::getenv("OMC_DEATH_PATH_RAW") != nullptr;
        if (!kRawPath && rel.find("##") != std::string::npos) rel = cat.expand_entry_tokens("CModel", *model_id, rel);
        for (char& c : rel)
            if (c == '\\') c = '/';
        for (const char* root : kAssetRoots) {
            if (try_decode(store, std::string(root) + rel, model)) break;
            if (variations > 1) {
                const std::size_t dot = rel.rfind(".m3");
                std::size_t di = dot == std::string::npos ? 0 : dot;
                while (di > 0 && std::isdigit(static_cast<unsigned char>(rel[di - 1]))) --di;
                const bool already_numbered = dot != std::string::npos && di != dot && di > 0 && rel[di - 1] == '_';
                char nn[16];
                std::snprintf(nn, sizeof nn, "_%02u", pick % unsigned(variations));
                if (dot != std::string::npos && !already_numbered && try_decode(store, std::string(root) + rel.substr(0, dot) + nn + rel.substr(dot), model)) break;
            }
            if (!kEmitterOnlyOld && model.vertex_count == 0 && !model.particles.empty()) break;
        }
    }
    formats::Model& slot = deaths_[slot_key];
    slot = std::move(model);
    return usable(slot) ? &slot : nullptr;
}

static bool dark_models() {
    static const bool old = std::getenv("OMC_LIGHT_ONLY_MODEL_OLD") != nullptr;
    return old;
}

const formats::Model* MeleeModels::scaffold_model(casc::Storage& store, const std::string& actor_model_id, float scale[3]) {
    if (actor_model_id.empty()) return nullptr;
    auto it = scaffolds_.find(actor_model_id);
    if (it == scaffolds_.end()) {
        Scaffold sc;
        data::Catalog& cat = catalog(store);
        if (cat.find("CActorModel", actor_model_id)) {
            std::optional<std::string> model_id = cat.scalar("CActorModel", actor_model_id, "Model");
            if (!model_id || model_id->empty()) model_id = actor_model_id;
            static const bool kScaffoldParentOld = std::getenv("OMC_SCAFFOLD_PARENT_OLD") != nullptr;
            if (!kScaffoldParentOld && !cat.find("CModel", *model_id)) {
                const data::Catalog::Entry* ae = cat.find("CActorModel", actor_model_id);
                for (int hops = 0; ae && !ae->parent.empty() && hops < 16; ++hops) {
                    if (cat.find("CModel", ae->parent)) {
                        model_id = ae->parent;
                        break;
                    }
                    ae = cat.find("CActorModel", ae->parent);
                }
            }
            if (auto path = cat.scalar("CModel", *model_id, "Model")) {
                std::string rel = cat.expand_entry_tokens("CModel", *model_id, *path);
                for (char& c : rel)
                    if (c == '\\') c = '/';
                for (const char* root : kAssetRoots)
                    if (try_decode(store, std::string(root) + rel, sc.model)) break;
            }
            if (auto sm = cat.scalar("CModel", *model_id, "ScaleMax"); sm && !sm->empty()) {
                float v[3] = {1.0f, 1.0f, 1.0f};
                if (std::sscanf(sm->c_str(), "%f,%f,%f", &v[0], &v[1], &v[2]) >= 1) {
                    sc.scale[0] = v[0];
                    sc.scale[1] = v[1];
                    sc.scale[2] = v[2];
                }
            }
        }
        it = scaffolds_.emplace(actor_model_id, std::move(sc)).first;
    }
    static const bool kMeshOnly = std::getenv("OMC_SCAFFOLD_MESH_ONLY") != nullptr;
    const formats::Model& sm = it->second.model;
    if (sm.vertex_count == 0 && (kMeshOnly || (sm.particles.empty() && sm.ribbons.empty() && (dark_models() || sm.lights.empty())))) return nullptr;
    for (int k = 0; k < 3; ++k) scale[k] = it->second.scale[k];
    return &it->second.model;
}

const formats::Model* MeleeModels::scaffold_projector(casc::Storage& store, const std::string& actor_model_id, float scale[3]) {
    float unused[3] = {1.0f, 1.0f, 1.0f};
    scaffold_model(store, actor_model_id, unused);
    const auto it = scaffolds_.find(actor_model_id);
    if (it == scaffolds_.end() || it->second.model.vertex_count != 0 || it->second.model.projectors.empty()) return nullptr;
    for (int k = 0; k < 3; ++k) scale[k] = it->second.scale[k];
    auto dit = projector_decals_.find(actor_model_id);
    if (dit == projector_decals_.end()) {
        formats::Model copy = it->second.model;
        if (!prepare_decal_model(copy, actor_model_id)) copy.projectors.clear();
        dit = projector_decals_.emplace(actor_model_id, std::move(copy)).first;
    }
    return dit->second.projectors.empty() ? nullptr : &dit->second;
}

const formats::Model* MeleeModels::missile_model(casc::Storage& store, const std::string& weapon_id) {
    if (weapon_id.empty()) return nullptr;
    static const bool kMeshOnly = std::getenv("OMC_MISSILE_MESH_ONLY") != nullptr;
    auto usable = [&](const formats::Model& m) { return m.vertex_count > 0 || (!kMeshOnly && (!m.particles.empty() || !m.ribbons.empty())); };
    if (auto it = missiles_.find(weapon_id); it != missiles_.end())
        return usable(it->second) ? &it->second : nullptr;
    formats::Model model;
    data::Catalog& cat = catalog(store);
    if (auto id = cat.weapon_missile_model_id(weapon_id)) {
        if (auto path = cat.scalar("CModel", *id, "Model")) {
            std::string rel = *path;
            for (char& c : rel)
                if (c == '\\') c = '/';
            for (const char* root : kAssetRoots)
                if (try_decode(store, std::string(root) + rel, model)) break;
        }
    }
    formats::Model& slot = missiles_[weapon_id];
    slot = std::move(model);
    return usable(slot) ? &slot : nullptr;
}

const formats::Model* MeleeModels::impact_model(casc::Storage& store, const std::string& weapon_id) {
    if (weapon_id.empty()) return nullptr;
    static const bool kImpactMeshOnly = std::getenv("OMC_MISSILE_MESH_ONLY") != nullptr;
    if (auto it = impacts_.find(weapon_id); it != impacts_.end())
        return (it->second.vertex_count > 0 || (!kImpactMeshOnly && !it->second.particles.empty())) ? &it->second : nullptr;
    formats::Model model;
    data::Catalog& cat = catalog(store);
    if (auto id = cat.weapon_impact_model_id(weapon_id)) {
        if (auto path = cat.scalar("CModel", *id, "Model")) {
            std::string rel = *path;
            for (char& c : rel)
                if (c == '\\') c = '/';
            for (const char* root : kAssetRoots)
                if (try_decode(store, std::string(root) + rel, model)) break;
        }
    }
    formats::Model& slot = impacts_[weapon_id];
    slot = std::move(model);
    return (slot.vertex_count > 0 || !slot.particles.empty()) ? &slot : nullptr;
}

const formats::Model* MeleeModels::launch_model(casc::Storage& store, const std::string& weapon_id) {
    if (weapon_id.empty()) return nullptr;
    if (auto it = launches_.find(weapon_id); it != launches_.end())
        return (it->second.vertex_count > 0 || !it->second.particles.empty()) ? &it->second : nullptr;
    formats::Model model;
    data::Catalog& cat = catalog(store);
    if (auto id = cat.weapon_launch_model_id(weapon_id)) {
        if (auto path = cat.scalar("CModel", *id, "Model")) {
            std::string rel = *path;
            for (char& c : rel)
                if (c == '\\') c = '/';
            for (const char* root : kAssetRoots)
                if (try_decode(store, std::string(root) + rel, model)) break;
        }
    }
    formats::Model& slot = launches_[weapon_id];
    slot = std::move(model);
    return (slot.vertex_count > 0 || !slot.particles.empty()) ? &slot : nullptr;
}

const formats::Model* MeleeModels::cmodel(casc::Storage& store, const std::string& cmodel_id) {
    if (cmodel_id.empty()) return nullptr;
    auto mit = burn_models_.find(cmodel_id);
    if (mit == burn_models_.end()) {
        formats::Model model;
        if (auto path = catalog(store).scalar("CModel", cmodel_id, "Model")) {
            std::string rel = *path;
            if (rel.find("##") != std::string::npos) rel = catalog(store).expand_entry_tokens("CModel", cmodel_id, rel);
            for (char& c : rel)
                if (c == '\\') c = '/';
            for (const char* root : kAssetRoots)
                if (try_decode(store, std::string(root) + rel, model)) break;
        }
        mit = burn_models_.emplace(cmodel_id, std::move(model)).first;
    }
    const formats::Model& fm = mit->second;
    return (fm.vertex_count > 0 || !fm.particles.empty() || !fm.ribbons.empty() || (!dark_models() && !fm.lights.empty())) ? &fm : nullptr;
}

const formats::Model* MeleeModels::effect_cmodel(casc::Storage& store, const std::string& cmodel_id) {
    if (const formats::Model* m = cmodel(store, cmodel_id)) return m;
    static const bool kOld = std::getenv("OMC_FX_PROJECTOR_MODEL_OLD") != nullptr;
    if (kOld || cmodel_id.empty()) return nullptr;
    auto mit = burn_models_.find(cmodel_id);
    return mit != burn_models_.end() && !mit->second.projectors.empty() ? &mit->second : nullptr;
}

MeleeModels::Glazed MeleeModels::glazed_model(const formats::Model& body, const formats::Model& glaze) {
    const auto key = std::make_pair(&body, &glaze);
    auto it = glazed_.find(key);
    bool build = it == glazed_.end();
    std::uint64_t version = 0;
    if (!glaze_key_old() && (build || it->second.body_id != body.identity.value() || it->second.glaze_id != glaze.identity.value())) {
        version = glaze_version(glaze);
        build = build || it->second.body_id != body.identity.value() || it->second.glaze_version != version;
        if (!build) it->second.glaze_id = glaze.identity.value();
    }
    if (build) {
        formats::Model m = body;
        m.materials = glaze.materials;
        m.material_refs = glaze.material_refs;
        m.composites.clear();
        std::fill(m.region_material.begin(), m.region_material.end(), glaze.region_material.empty() ? 0 : glaze.region_material[0]);
        std::fill(m.region_composite.begin(), m.region_composite.end(), -1);
        std::fill(m.region_matref.begin(), m.region_matref.end(), glaze.region_matref.empty() ? 0 : glaze.region_matref[0]);
        m.particles.clear();
        m.ribbons.clear();
        m.lights.clear();
        m.projectors.clear();
        m.caster_region_first = m.caster_region_end = 0;
        const std::uint32_t first = std::uint32_t(m.sequences.size());
        const std::uint32_t stc_base = std::uint32_t(m.stc.size());
        m.stc.insert(m.stc.end(), glaze.stc.begin(), glaze.stc.end());
        for (std::size_t i = 0; i < glaze.sequences.size(); ++i) {
            m.sequences.push_back(glaze.sequences[i]);
            formats::M3STG g = i < glaze.stg.size() ? glaze.stg[i] : formats::M3STG{};
            for (std::uint32_t& c : g.stc_indices) c += stc_base;
            while (m.stg.size() + 1 < m.sequences.size()) m.stg.push_back({});
            m.stg.push_back(std::move(g));
        }
        it = glazed_.insert_or_assign(key, GlazedSlot{std::move(m), first, body.identity.value(), glaze.identity.value(), version}).first;
    }
    return {&it->second.model, it->second.first_seq};
}

const std::vector<MeleeModels::BurnState>& MeleeModels::burn_states(casc::Storage& store, const std::string& unit_id) {
    auto hit = burn_.find(unit_id);
    if (hit != burn_.end()) return hit->second;
    std::vector<BurnState> out;
    data::Catalog& cat = catalog(store);
    const std::string create_row = "UnitCreation." + unit_id;
    for (const std::string& mon : cat.ids("CActorStateMonitor")) {
        bool mine = false;
        const auto& rows = cat.resolved("CActorStateMonitor", mon);
        for (const core::XmlNode& n : rows)
            if (n.name == "On" && n.attr_or("Terms", "") == create_row && n.attr_or("Send", "") == "Create") mine = true;
        if (!mine) continue;
        for (const core::XmlNode& n : rows) {
            if (n.name != "On") continue;
            const std::string terms = n.attr_or("Terms", ""), send = n.attr_or("Send", "");
            const std::size_t sv = terms.find("StateValid ");
            if (terms.rfind("StateChange", 0) != 0 || sv == std::string::npos || terms.find("!StateValid") != std::string::npos ||
                terms.find("!StateChanged") != std::string::npos || send.rfind("Create ", 0) != 0)
                continue;
            std::string state = terms.substr(sv + 11);
            if (const std::size_t semi = state.find(';'); semi != std::string::npos) state.erase(semi);
            const std::string set_id = send.substr(7);
            if (set_id.find("Transition") != std::string::npos || !cat.find("CActorSetQueried", set_id)) continue;
            std::string target, type;
            for (const core::XmlNode& sn : cat.resolved("CActorSetQueried", set_id))
                if (sn.name == "SpawnTarget")
                    if (const std::string* v = sn.attr("value")) target = *v;
            for (const data::Catalog::Entry* e = cat.find("CActorSetQueried", set_id); e && type.empty();
                 e = e->parent.empty() ? nullptr : cat.find("CActorSetQueried", e->parent))
                if (const std::string* v = e->attr("type")) type = *v;
            const std::string tok = "##type##";
            for (std::size_t at = target.find(tok); at != std::string::npos; at = target.find(tok, at)) target.replace(at, tok.size(), type);
            if (target.empty()) continue;
            std::string model_id = target;
            if (cat.find("CActorModel", target))
                for (const core::XmlNode& mn : cat.resolved("CActorModel", target))
                    if (mn.name == "Model")
                        if (const std::string* v = mn.attr("value"); v && !v->empty() && v->find("##") == std::string::npos) model_id = *v;
            auto mit = burn_models_.find(model_id);
            if (mit == burn_models_.end()) {
                formats::Model model;
                if (auto path = cat.scalar("CModel", model_id, "Model")) {
                    std::string rel = *path;
                    for (char& c : rel)
                        if (c == '\\') c = '/';
                    for (const char* root : kAssetRoots)
                        if (try_decode(store, std::string(root) + rel, model)) break;
                }
                mit = burn_models_.emplace(model_id, std::move(model)).first;
            }
            if (mit->second.vertex_count == 0 && mit->second.particles.empty()) continue;
            bool dup = false;
            for (const BurnState& b : out) dup = dup || b.state == state;
            if (!dup) out.push_back({state, &mit->second});
        }
        if (!out.empty()) break;
    }
    return burn_.emplace(unit_id, std::move(out)).first->second;
}

MeleeModels::BeamModel MeleeModels::actor_beam_model(casc::Storage& store, const std::string& beam_actor_id) {
    BeamModel out;
    if (beam_actor_id.empty()) return out;
    auto it = beams_.find(beam_actor_id);
    if (it == beams_.end()) {
        BeamSlot slot;
        data::Catalog& cat = catalog(store);
        if (cat.find("CActorBeamSimple", beam_actor_id)) {
            std::string model_id = beam_actor_id;
            for (const core::XmlNode& n : cat.resolved("CActorBeamSimple", beam_actor_id)) {
                if (n.name == "Model")
                    if (const std::string* v = n.attr("value"); v && !v->empty()) model_id = *v;
                if (n.name == "Scale")
                    if (const std::string* v = n.attr("value"); v && !v->empty()) slot.scale = float(std::atof(v->c_str()));
            }
            const std::string tok = "##id##";
            for (std::size_t at = model_id.find(tok); at != std::string::npos; at = model_id.find(tok, at))
                model_id.replace(at, tok.size(), beam_actor_id);
            for (const data::Catalog::Entry* e = cat.find("CActorBeamSimple", beam_actor_id); e;
                 e = e->parent.empty() ? nullptr : cat.find("CActorBeamSimple", e->parent))
                if (e->parent == "BeamSimpleAnimationStyleContinuous" ||
                    e->parent == "BeamSimpleAnimationStyleContinuousClosingFull") { slot.continuous = true; break; }
            if (auto path = cat.scalar("CModel", model_id, "Model")) {
                std::string rel = *path;
                for (char& c : rel)
                    if (c == '\\') c = '/';
                for (const char* root : kAssetRoots)
                    if (try_decode(store, std::string(root) + rel, slot.model)) break;
            }
            static const bool kBeamScaleOld = std::getenv("OMC_BEAM_MODEL_SCALE_OLD") != nullptr;
            if (!kBeamScaleOld) slot.scale *= data::resolve_model_scale(cat, model_id)[0];
        }
        it = beams_.emplace(beam_actor_id, std::move(slot)).first;
    }
    const BeamSlot& s = it->second;
    if (s.model.vertex_count > 0 || !s.model.particles.empty() || !s.model.ribbons.empty()) {
        out.model = &s.model;
        out.continuous = s.continuous;
        out.scale = s.scale;
    }
    return out;
}

MeleeModels::BeamModel MeleeModels::beam_model(casc::Storage& store, const std::string& weapon_id) {
    if (weapon_id.empty()) return {};
    auto wit = weapon_beam_.find(weapon_id);
    if (wit == weapon_beam_.end()) {
        std::string beam;
        data::Catalog& cat = catalog(store);
        const std::string eff = cat.weapon_effect_id(weapon_id);
        for (const std::string& act : cat.ids("CActorAction")) {
            std::string attack;
            for (const data::Catalog::Entry* e = cat.find("CActorAction", act); e && attack.empty();
                 e = e->parent.empty() ? nullptr : cat.find("CActorAction", e->parent))
                if (const std::string* v = e->attr("effectAttack")) attack = *v;
            if (attack.empty() || (attack != weapon_id && attack != eff)) continue;
            std::string b;
            for (const core::XmlNode& n : cat.resolved("CActorAction", act))
                if (n.name == "Beam")
                    if (const std::string* v = n.attr("value")) b = *v;
            const std::string tok = "##id##";
            for (std::size_t at = b.find(tok); at != std::string::npos; at = b.find(tok, at)) b.replace(at, tok.size(), act);
            if (!b.empty() && cat.find("CActorBeamSimple", b)) { beam = b; break; }
        }
        wit = weapon_beam_.emplace(weapon_id, beam).first;
    }
    return wit->second.empty() ? BeamModel{} : actor_beam_model(store, wit->second);
}

}
