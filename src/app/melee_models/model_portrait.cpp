#include "melee_models_internal.hpp"
#include "model_parts.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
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
#include "omc/casc/storage.hpp"
#include "omc/core/par_rows.hpp"
#include "omc/data/actor_model.hpp"
#include "omc/data/catalog.hpp"
#include "omc/formats/m3.hpp"
#include "omc/render/anim.hpp"
#include "omc/render/console_panel.hpp"
#include "omc/render/quality.hpp"
#include "omc/render/texture_decode.hpp"
#include "omc/render/vertex_ao.hpp"

namespace omc::app {

static bool focus_ok(float focus, float start, float end, float amount) {
    return focus > 0.0f && focus < 1000.0f && start >= 0.0f && end > start && end < 1000.0f && amount > 0.0f && amount <= 16.0f;
}

static void read_portrait_cam(const formats::M3& parsed, MeleeModels::Portrait& p, const std::string& camera = std::string()) {
    const formats::M3Section* cam = parsed.section_by_tag("CAM_");
    if (!cam || cam->count == 0) return;
    static const bool kCamV5Old = std::getenv("OMC_PORTRAIT_CAM_V5_OLD") != nullptr;
    const std::size_t sh = cam->version >= 5 && !kCamV5Old ? 4 : 0;
    std::size_t base = std::size_t(cam->offset);
    if (!camera.empty() && cam->count > 1) {
        std::size_t next = parsed.index_offset > base ? std::size_t(parsed.index_offset) : parsed.data.size();
        for (const formats::M3Section& s : parsed.sections)
            if (std::size_t(s.offset) > base) next = std::min(next, std::size_t(s.offset));
        const auto lower = [](std::string s) {
            for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
            return s.substr(0, s.find(char(0)));
        };
        const auto name_at = [&](std::size_t at) {
            return at + 72 + sh <= parsed.data.size() ? lower(parsed.char_ref(parsed.read_ref(at + 4))) : std::string();
        };
        const auto named = [&](std::size_t step) {
            for (std::size_t k = 0; k < cam->count; ++k) {
                const std::string n = name_at(base + k * step);
                if (n.empty() || !std::all_of(n.begin(), n.end(), [](unsigned char c) { return c >= 0x20 && c < 0x7f; })) return false;
            }
            return true;
        };
        static const bool stride_old = std::getenv("OMC_CAMERA_STRIDE_OLD") != nullptr;
        constexpr std::size_t kAlign = 16;
        const std::size_t whole = (next - base) / cam->count;
        std::size_t stride = whole;
        if (!stride_old)
            for (std::size_t step = whole / 4 * 4; step + kAlign > whole && step >= 72 + sh; step -= 4)
                if (named(step)) {
                    stride = step;
                    break;
                }
        for (std::size_t k = 0; k < cam->count; ++k) {
            const std::size_t at = std::size_t(cam->offset) + k * stride;
            if (name_at(at) == lower(camera)) {
                base = at;
                break;
            }
        }
    }
    if (base + 72 + sh > parsed.data.size()) return;
    auto f32 = [&](std::size_t at) {
        float v = 0.0f;
        std::memcpy(&v, &parsed.data[base + at], 4);
        return v;
    };
    std::uint32_t bone = 0;
    std::memcpy(&bone, &parsed.data[base], 4);
    const float f = f32(24), zf = f32(48 + sh), zn = f32(68 + sh);
    if (f > 0.01f && f < 3.14f) p.fov_rad = f;
    std::memcpy(&p.fov_ref.interp, &parsed.data[base + 16], 2);
    std::memcpy(&p.fov_ref.anim_flags, &parsed.data[base + 18], 2);
    std::memcpy(&p.fov_ref.anim_id, &parsed.data[base + 20], 4);
    p.fov_ref.init[0] = f;
    if (zn > 0.0f && zf > zn) {
        p.znear = std::max(zn, 0.01f);
        p.zfar = zf;
    }
    p.cam_bone = int(bone);
    const bool dof_layout = cam->version == 3 || (sh != 0 && cam->version == 5);
    if (dof_layout && base + 172 + sh <= parsed.data.size()) {
        constexpr std::size_t kFocusRefs[4] = {100, 120, 140, 160};
        for (std::size_t k = 0; k < 4 && !portrait_dof_old(); ++k) {
            formats::M3AnimRef& ref = p.dof_ref[k];
            std::memcpy(&ref.interp, &parsed.data[base + kFocusRefs[k] + sh], 2);
            std::memcpy(&ref.anim_flags, &parsed.data[base + kFocusRefs[k] + sh + 2], 2);
            std::memcpy(&ref.anim_id, &parsed.data[base + kFocusRefs[k] + sh + 4], 4);
            ref.init[0] = f32(kFocusRefs[k] + sh + 8);
        }
        const float fd = f32(108 + sh), fs = f32(128 + sh), fe2 = f32(148 + sh), da = f32(168 + sh);
        if (focus_ok(fd, fs, fe2, da)) {
            p.dof_focus = fd;
            p.dof_start = fs;
            p.dof_end = fe2;
            p.dof_amount = da;
        }
    }
}

MeleeModels::Focus MeleeModels::camera_focus(const Portrait& p, std::uint32_t seq, float time_ms) {
    float v[4];
    bool moves = false;
    for (std::size_t k = 0; k < 4; ++k) {
        moves = moves || p.dof_ref[k].anim_flags != 0;
        v[k] = render::animated_scalar(p.model, seq, p.dof_ref[k], time_ms, p.dof_ref[k].init[0]);
    }
    if (!moves) return {p.dof_focus, p.dof_start, p.dof_end, p.dof_amount};
    return focus_ok(v[0], v[1], v[2], v[3]) ? Focus{v[0], v[1], v[2], v[3]} : Focus{};
}

MeleeModels::Focus MeleeModels::portrait_focus(const Portrait& p, const std::string& sequence, float time_ms) {
    const std::vector<formats::M3Sequence>& all = p.model.sequences;
    if (all.empty()) return camera_focus(p, 0, 0.0f);
    const auto named = [&all](const std::string& name) {
        return std::find_if(all.begin(), all.end(), [&name](const formats::M3Sequence& s) { return s.name == name; });
    };
    auto at = sequence.empty() ? all.end() : named(sequence);
    if (at == all.end()) at = named("Stand");
    if (at == all.end()) at = all.begin();
    const float len = float(at->length_ms());
    return camera_focus(p, std::uint32_t(at - all.begin()), len > 1.0f && time_ms > 0.0f ? std::fmod(time_ms, len) : 0.0f);
}

float MeleeModels::story_fovy(const Portrait& p, std::uint32_t seq, float time_ms) {
    static const bool old = std::getenv("OMC_STORY_FOV_OLD") != nullptr;
    if (old) return p.fov_rad;
    constexpr float kHeightToWidth = 0.5625f;
    float f = render::animated_scalar(p.model, seq, p.fov_ref, time_ms, p.fov_rad);
    if (!(f > 0.01f && f < 3.14f)) f = p.fov_rad;
    return f > 0.01f ? 2.0f * std::atan(std::tan(f * 0.5f) * kHeightToWidth) : 0.0f;
}

const MeleeModels::Portrait* MeleeModels::scene_model(casc::Storage& store, const std::string& path,
                                                     const std::vector<std::string>& anim_files) {
    const auto slashed = [](std::string s) {
        for (char& c : s)
            if (c == '\\') c = '/';
        return s;
    };
    const std::string rel = slashed(path);
    std::string key = "scene_model:" + rel;
    for (const std::string& f : anim_files) key += "|" + f;
    if (auto it = portraits_.find(key); it != portraits_.end()) return it->second.ok ? &it->second : nullptr;
    std::string asked = "scene|" + path;
    for (const std::string& f : anim_files) asked += "|" + f;
    if (given_up(asked)) return nullptr;
    Portrait p;
    std::vector<const char*> roots(std::begin(kStoryAssetRoots), std::end(kStoryAssetRoots));
    roots.insert(roots.end(), std::begin(kAssetRoots), std::end(kAssetRoots));
    const auto names = [&](const std::string& file) {
        std::vector<std::string> out;
        for (const char* root : roots) out.push_back(std::string(root) + file);
        return out;
    };
    if (ModelAttempt* a = ModelAttempt::now()) {
        a->need(store, names(rel), ModelAttempt::Until::Read);
        for (const std::string& f : anim_files) a->need(store, names(slashed(f)), ModelAttempt::Until::Read);
        a->hold();
    }
    const auto parse = [&](const std::string& file, formats::Model& out, Portrait* camera) {
        for (const std::string& name : names(file))
            if (read_model(store, name, out, [&](const formats::M3& parsed) { if (camera) read_portrait_cam(parsed, *camera); })) return true;
        return false;
    };
    if (parse(rel, p.model, &p)) {
        p.model.file_key = formats::model_file_key(rel);
        bind_story_textures(store, p.model);
        for (const std::string& f : anim_files) {
            formats::Model anims;
            if (parse(slashed(f), anims, nullptr) && !anims.sequences.empty()) append_anims(p.model, std::move(anims), false, false);
        }
        p.ok = p.model.vertex_count > 0 || p.cam_bone >= 0;
    }
    const Portrait& kept = portraits_.emplace(key, std::move(p)).first->second;
    return kept.ok ? &kept : nullptr;
}

const MeleeModels::Portrait* MeleeModels::cutscene_model(casc::Storage& store, const std::string& model_id, const std::string& light_id) {
    if (model_id.empty()) return nullptr;
    camera_model(store, model_id, light_id);
    const std::string key = "camera_model:" + model_id + "|" + light_id;
    auto it = portraits_.find(key);
    if (it == portraits_.end() || !it->second.model.vertex_count) return nullptr;
    static const bool kAnimsOld = std::getenv("OMC_CUTSCENE_ANIMS_OLD") != nullptr;
    if (!kAnimsOld && !it->second.cutscene_anims) {
        it->second.cutscene_anims = true;
        static const bool kUnflaggedOld = std::getenv("OMC_ANIM_UNFLAGGED_OLD") != nullptr;
        it->second.model.unflagged_tracks = !kUnflaggedOld;
        if (!it->second.story_alias.empty() && glue_story_catalog_)
            graft_required_anims(store, *glue_story_catalog_, it->second.story_alias, it->second.model, true, true);
        else {
            static const bool kAddMissingOld = std::getenv("OMC_CUTSCENE_ADD_MISSING_OLD") != nullptr;
            graft_required_anims(store, catalog(store), model_id, it->second.model, true, !kAddMissingOld);
        }
    }
    return &it->second;
}

static bool camera_only_old() {
    static const bool old = std::getenv("OMC_CAMERA_ONLY_MODEL_OLD") != nullptr;
    return old;
}

const MeleeModels::Portrait* MeleeModels::camera_model(casc::Storage& store, const std::string& model_id, const std::string& light_id, const std::string& camera) {
    if (model_id.empty()) return nullptr;
    const std::string key = "camera_model:" + model_id + "|" + light_id + (camera.empty() ? std::string() : "|" + camera);
    if (auto it = portraits_.find(key); it != portraits_.end()) return it->second.ok ? &it->second : nullptr;
    if (given_up("camera|" + model_id + "|" + light_id + "|" + camera)) return nullptr;
    Portrait p;
    bool story = false;
    data::Catalog& cat = model_catalog(store, model_id, story);
    std::optional<std::string> path = cat.scalar("CModel", model_id, "Model");
    static const bool kGluePathOld = std::getenv("OMC_GLUE_MODEL_PATH_OLD") != nullptr;
    if ((!path || path->empty()) && !kGluePathOld && cat.find("CModel", "UIGlue"))
        for (const core::XmlNode& n : cat.resolved("CModel", "UIGlue")) {
            const std::string* raw = n.name == "Model" ? n.attr("value") : nullptr;
            if (!raw || raw->empty()) continue;
            std::string g = *raw;
            for (std::size_t at = g.find("##id##"); at != std::string::npos; at = g.find("##id##", at + model_id.size())) g.replace(at, 6, model_id);
            std::string probe = g;
            for (char& c : probe)
                if (c == '\\') c = '/';
            if (asset_ships(store, probe, false)) {
                path = g;
                break;
            }
        }
    static const bool kGlueSubfolderOld = std::getenv("OMC_GLUE_SUBFOLDER_OLD") != nullptr;
    if ((!path || path->empty()) && !kGluePathOld && !kGlueSubfolderOld && cat.find("CModel", "UIGlue"))
        for (const core::XmlNode& n : cat.resolved("CModel", "UIGlue")) {
            const std::string* raw = n.name == "Model" ? n.attr("value") : nullptr;
            if (!raw || raw->empty()) continue;
            const std::string tmpl = *raw;
            const std::size_t first = tmpl.find("##id##");
            if (first == std::string::npos) continue;
            const std::string head = tmpl.substr(0, first);
            std::string tail = tmpl.substr(first);
            for (std::size_t at = tail.find("##id##"); at != std::string::npos; at = tail.find("##id##", at + model_id.size())) tail.replace(at, 6, model_id);
            for (std::size_t b = 0; b < model_id.size() && !(path && !path->empty());) {
                std::size_t e = model_id.find('_', b);
                if (e == std::string::npos) e = model_id.size();
                if (e > b) {
                    std::string g = head + model_id.substr(b, e - b) + "\\" + tail;
                    std::string probe = g;
                    for (char& c : probe)
                        if (c == '\\') c = '/';
                    if (asset_ships(store, probe, false)) path = g;
                }
                b = e + 1;
            }
            if (path && !path->empty()) break;
        }
    static const bool kGlueStoryOld = std::getenv("OMC_GLUE_STORY_MODEL_OLD") != nullptr;
    if ((!path || path->empty()) && !kGlueStoryOld && model_id.rfind("Glue", 0) == 0 && model_id.size() > 4) {
        const std::vector<std::string> roots = {"campaigns/liberty.sc2campaign/base.sc2data", "campaigns/swarm.sc2campaign/base.sc2data",
                                                "campaigns/void.sc2campaign/base.sc2data", "campaigns/voidstory.sc2campaign/base.sc2data",
                                                "campaigns/swarmstory.sc2campaign/base.sc2data", "campaigns/libertystory.sc2campaign/base.sc2data"};
        if (!glue_story_ready_ && !story_catalog_apart(store, roots, true)) {
            glue_story_ready_ = true;
            glue_story_catalog_ = std::make_unique<data::Catalog>();
            try {
                glue_story_catalog_->load_campaign(store, roots);
            } catch (const std::exception&) {
            }
        }
        const std::string rest = model_id.substr(4);
        for (const char* pre : {"SMX1", "SMX2", "SMX3", "SM"}) {
            const std::string alias = std::string(pre) + rest;
            std::optional<std::string> sp = glue_story_catalog_->scalar("CModel", alias, "Model");
            if (!sp || sp->empty()) continue;
            std::string sprobe = glue_story_catalog_->expand_entry_tokens("CModel", alias, *sp);
            for (char& c : sprobe)
                if (c == '\\') c = '/';
            if (!asset_ships(store, sprobe, true)) continue;
            path = sprobe;
            p.story_alias = alias;
            break;
        }
    }
    if (const std::optional<std::string> pace = cat.scalar("CModel", model_id, "AnimSpeed"); pace && std::atof(pace->c_str()) > 0.0) p.anim_speed = float(std::atof(pace->c_str()));
    static const bool kModelScaleOld = std::getenv("OMC_GLUE_MODEL_SCALE_OLD") != nullptr;
    if (!kModelScaleOld && path && !path->empty()) {
        const std::optional<std::string> sm = !p.story_alias.empty() && glue_story_catalog_ ? glue_story_catalog_->scalar("CModel", p.story_alias, "ScaleMax")
                                                                                              : cat.scalar("CModel", model_id, "ScaleMax");
        float v[3] = {1.0f, 1.0f, 1.0f};
        if (sm && !sm->empty() && std::sscanf(sm->c_str(), "%f,%f,%f", &v[0], &v[1], &v[2]) == 3 && v[0] > 0.0f && v[1] > 0.0f && v[2] > 0.0f)
            for (int k = 0; k < 3; ++k) p.model_scale[k] = v[k];
    }
    if (path && !path->empty()) {
        std::string rel = cat.expand_entry_tokens("CModel", model_id, *path);
        for (char& c : rel)
            if (c == '\\') c = '/';
        std::vector<const char*> roots(std::begin(kAssetRoots), std::end(kAssetRoots));
        if (story || !p.story_alias.empty() || !story_portrait_old()) roots.insert(roots.end(), std::begin(kStoryAssetRoots), std::end(kStoryAssetRoots));
        if (ModelAttempt* a = ModelAttempt::now()) {
            std::vector<std::string> names;
            for (const char* root : roots) names.push_back(std::string(root) + rel);
            a->need(store, names, ModelAttempt::Until::Shown);
            if (story || p.story_alias.empty()) a->need_anims(store, cat, model_id, true);
            a->hold();
        }
        for (std::size_t r = 0; r < roots.size(); ++r) {
            const char* root = roots[r];
            try {
                if (!read_model(store, std::string(root) + rel, p.model, [&](const formats::M3& parsed) { read_portrait_cam(parsed, p, camera); })) continue;
                if (p.model.vertex_count || (p.cam_bone >= 0 && !camera.empty() && !camera_only_old())) {
                    p.path = std::string(root) + rel;
                    if (story || (p.story_alias.empty() && r >= std::size(kAssetRoots))) finish_story_portrait(store, cat, model_id, p.model);
                    p.ok = p.cam_bone >= 0;
                    if (!light_id.empty() && cat.find("CLight", light_id)) {
                        p.light = data::resolve_environment_light(cat, light_id);
                        p.light.params["ExposureAsAuthored"] = 1.0;
                    }
                    break;
                }
            } catch (const std::exception&) {
            }
        }
    }
    if (ModelAttempt* a = ModelAttempt::now()) a->forget();
    Portrait& slot = portraits_[key];
    slot = std::move(p);
    return slot.ok ? &slot : nullptr;
}

const MeleeModels::Portrait* MeleeModels::portrait(casc::Storage& store, const std::string& unit_id) {
    if (unit_id.empty()) return nullptr;
    if (auto it = portraits_.find(unit_id); it != portraits_.end()) return it->second.ok ? &it->second : nullptr;
    Portrait p;
    bool story = false;
    data::Catalog& cat = portrait_catalog(store, unit_id, story);
    static const bool kAnimsOld = std::getenv("OMC_PORTRAIT_ANIMS_OLD") != nullptr;
    std::string src_id, src_rel;
    if (!story && !std::getenv("OMC_MODEL_DECODE_SYNC") && portrait_source(store, unit_id, src_id, src_rel)) {
        const std::string& expand_id = src_id;
        const std::string& rel = src_rel;
        if (ModelAttempt* a = ModelAttempt::now()) {
            std::vector<std::string> names;
            for (const char* root : kAssetRoots) names.push_back(std::string(root) + rel);
            a->need(store, names, ModelAttempt::Until::Shown);
            if (!kAnimsOld) a->need_anims(store, cat, expand_id, true);
            a->hold();
        }
        render::DecodedTexture pre;
        if (render::TextureDecodePool* pool = render::TextureDecodePool::existing())
            if (std::optional<render::DecodedTexture> d = pool->take("m3por:" + unit_id); d && d->ok && d->m3 && d->model) pre = std::move(*d);
        int ri = -1;
        for (const char* root : kAssetRoots) {
            ++ri;
            if (pre.ok && ri < pre.pick) continue;
            try {
                if (pre.ok && ri == pre.pick) {
                    read_portrait_cam(*pre.m3, p);
                    p.model = std::move(*pre.model);
                } else if (!read_model(store, std::string(root) + rel, p.model, [&](const formats::M3& parsed) { read_portrait_cam(parsed, p); })) {
                    continue;
                }
                if (p.model.vertex_count) {
                    p.path = std::string(root) + rel;
                    p.ok = true;
                    if (!kAnimsOld) graft_required_anims(store, cat, expand_id, p.model, true, true);
                    if (cat.find("CLight", expand_id)) {
                        p.light = data::resolve_environment_light(cat, expand_id);
                        p.light.params["ExposureAsAuthored"] = 1.0;
                    }
                    break;
                }
            } catch (const std::exception&) {
            }
        }
        Portrait& slot = portraits_[unit_id];
        slot = std::move(p);
        return slot.ok ? &slot : nullptr;
    }
    std::optional<std::string> pm = cat.scalar("CActorUnit", unit_id, "PortraitModel");
    if (!pm || pm->empty()) pm = unit_id + "Portrait";
    for (std::size_t at; (at = pm->find("##unitName##")) != std::string::npos;) pm->replace(at, 12, unit_id);
    std::string expand_id = *pm;
    for (int depth = 0; depth < 16; ++depth) {
        const data::Catalog::Entry* e = cat.find("CModel", expand_id);
        if (!e || e->parent.empty()) break;
        bool own_model = false;
        for (const core::XmlNode& n : e->own)
            if (n.name == "Model") { own_model = true; break; }
        const data::Catalog::Entry* pe = cat.find("CModel", e->parent);
        if (own_model || !pe || pe->is_default) break;
        expand_id = e->parent;
    }
    if (auto path = cat.scalar("CModel", expand_id, "Model")) {
        std::string rel = cat.expand_entry_tokens("CModel", expand_id, *path);
        for (char& c : rel)
            if (c == '\\') c = '/';
        std::vector<const char*> roots(std::begin(kAssetRoots), std::end(kAssetRoots));
        if (story) roots.insert(roots.end(), std::begin(kStoryAssetRoots), std::end(kStoryAssetRoots));
        if (ModelAttempt* a = ModelAttempt::now()) {
            std::vector<std::string> names;
            for (const char* root : roots) names.push_back(std::string(root) + rel);
            a->need(store, names, ModelAttempt::Until::Shown);
            if (story || !kAnimsOld) a->need_anims(store, cat, expand_id, true);
            a->hold();
        }
        for (const char* root : roots) {
            try {
                if (!read_model(store, std::string(root) + rel, p.model, [&](const formats::M3& parsed) { read_portrait_cam(parsed, p); })) continue;
                if (p.model.vertex_count) {
                    p.path = std::string(root) + rel;
                    p.ok = true;
                    if (story) finish_story_portrait(store, cat, expand_id, p.model);
                    else if (!kAnimsOld) graft_required_anims(store, cat, expand_id, p.model, true, true);
                    if (cat.find("CLight", expand_id)) {
                        p.light = data::resolve_environment_light(cat, expand_id);
                        p.light.params["ExposureAsAuthored"] = 1.0;
                    }
                    break;
                }
            } catch (const std::exception&) {
            }
        }
    }
    Portrait& slot = portraits_[unit_id];
    slot = std::move(p);
    return slot.ok ? &slot : nullptr;
}

const MeleeModels::Portrait* MeleeModels::speaker_portrait(casc::Storage& store, const std::string& unit_id, const std::string& model_id, const std::string& camera) {
    const auto plain = [&]() -> const Portrait* {
        const Portrait* p = model_id.empty() ? nullptr : camera_model(store, model_id, model_id, camera);
        return p || unit_id.empty() ? p : portrait(store, unit_id);
    };
    if (story_portrait_old()) return plain();
    const std::string key = "speaker:" + unit_id + "|" + model_id + (camera.empty() ? std::string() : "|" + camera);
    if (auto it = portraits_.find(key); it != portraits_.end()) return it->second.ok ? &it->second : nullptr;
    std::string id = model_id;
    if (id.empty() && unit_id.compare(0, 2, "SM") == 0) {
        const auto known = [&](const std::string& want) {
            bool story = false;
            return model_catalog(store, want, story).find("CModel", want) != nullptr;
        };
        bool story = false;
        std::string still = model_catalog(store, unit_id, story).scalar("CModel", unit_id, "Image").value_or(std::string());
        const std::size_t end = still.rfind("Portrait_Static");
        if (end != std::string::npos) {
            const std::size_t from = still.find_last_of("\\/") + 1;
            if (from < end && known(still.substr(from, end - from) + "Portrait")) id = still.substr(from, end - from) + "Portrait";
        }
        if (id.empty() && known(unit_id.substr(2) + "Portrait")) id = unit_id.substr(2) + "Portrait";
    }
    if (id.empty() && !unit_id.empty()) {
        bool story = false;
        data::Catalog& cat = portrait_catalog(store, unit_id, story);
        std::optional<std::string> pm = cat.scalar("CActorUnit", unit_id, "PortraitModel");
        if (!pm || pm->empty()) pm = unit_id + "Portrait";
        for (std::size_t at; (at = pm->find("##unitName##")) != std::string::npos;) pm->replace(at, 12, unit_id);
        id = *pm;
    }
    const Portrait* base = id.empty() ? nullptr : camera_model(store, id, id, camera);
    if (!base) return plain();
    bool story = false;
    data::Catalog& cat = model_catalog(store, id, story);
    std::unique_ptr<Portrait> own;
    if (ModelAttempt* a = ModelAttempt::now()) {
        a->need_copy(*base);
        a->need_anims(store, cat, id, true);
        a->hold();
        own = a->take_copy();
    }
    Portrait p = own ? std::move(*own) : *base;
    p.znear = std::max(p.znear, 0.01f);
    bind_story_textures(store, p.model);
    graft_required_anims(store, cat, id, p.model, true, true);
    Portrait& slot = portraits_[key];
    slot = std::move(p);
    return &slot;
}

bool MeleeModels::portrait_source(casc::Storage& store, const std::string& unit_id, std::string& expand_id, std::string& rel) {
    data::Catalog& cat = catalog(store);
    std::optional<std::string> pm = cat.scalar("CActorUnit", unit_id, "PortraitModel");
    if (!pm || pm->empty()) pm = unit_id + "Portrait";
    for (std::size_t at; (at = pm->find("##unitName##")) != std::string::npos;) pm->replace(at, 12, unit_id);
    expand_id = *pm;
    for (int depth = 0; depth < 16; ++depth) {
        const data::Catalog::Entry* e = cat.find("CModel", expand_id);
        if (!e || e->parent.empty()) break;
        bool own_model = false;
        for (const core::XmlNode& n : e->own)
            if (n.name == "Model") { own_model = true; break; }
        const data::Catalog::Entry* pe = cat.find("CModel", e->parent);
        if (own_model || !pe || pe->is_default) break;
        expand_id = e->parent;
    }
    auto path = cat.scalar("CModel", expand_id, "Model");
    if (!path) return false;
    rel = cat.expand_entry_tokens("CModel", expand_id, *path);
    for (char& c : rel)
        if (c == '\\') c = '/';
    return true;
}

bool MeleeModels::prefetch_portrait(casc::Storage& store, const std::string& unit_id) {
    if (unit_id.empty() || portraits_.count(unit_id) || std::getenv("OMC_MODEL_DECODE_SYNC")) return true;
    bool story = false;
    portrait_catalog(store, unit_id, story);
    if (story) return true;
    render::TextureDecodePool& pool = render::TextureDecodePool::instance();
    const std::string key = "m3por:" + unit_id;
    if (pool.ready(key)) return true;
    if (pool.has(key)) return false;
    std::string expand_id, rel;
    if (!portrait_source(store, unit_id, expand_id, rel)) return true;
    casc::Storage* st = &store;
    pool.request(key, [st, rel] {
        render::DecodedTexture d;
        int ri = -1;
        for (const char* root : kAssetRoots) {
            ++ri;
            try {
                auto m3 = std::make_shared<formats::M3>(formats::M3::parse(st->read_by_name(std::string(root) + rel)));
                auto model = std::make_shared<formats::Model>(m3->decode_model());
                if (model->vertex_count) {
                    d.m3 = std::move(m3);
                    d.model = std::move(model);
                    d.pick = ri;
                    d.ok = true;
                    break;
                }
            } catch (const std::exception&) {
            }
        }
        return d;
    });
    return false;
}

}
