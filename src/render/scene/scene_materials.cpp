#include "scene_internal.hpp"
#include "clip_blend.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "omc/render/anim.hpp"

namespace omc::render {

float diffuse_layer_packed(const formats::Model& m, int mi, float mult) {
    static const bool kOff = std::getenv("OMC_DIFFUSE_ADD_OFF") != nullptr;
    mult = std::min(std::max(mult, 0.0f), 999.0f);
    if (kOff || mi < 0 || std::size_t(mi) >= m.materials.size()) return mult;
    for (const formats::M3Layer& L : m.materials[std::size_t(mi)].layers)
        if (L.usage == "Diffuse") {
            if (L.raw_record.empty() || L.word44 != 0) return mult;
            const float add = L.anim.midtone_offset;
            static const bool kLinear = std::getenv("OMC_DIFFUSE_MULT_LINEAR") != nullptr;
            static const bool kAddLinearOld = std::getenv("OMC_DIFFUSE_ADD_LINEAR_OLD") != nullptr;
            if (kLinear || (!kAddLinearOld && formats::material_is_additive(m.materials[std::size_t(mi)]))) return std::min(mult, 999.0f) + 1000.0f * std::floor(std::min(std::max(add, 0.0f), 1.0f) * 100.0f + 0.5f);
            const float a = std::min(std::max(mult + add, 0.0f), 1.0f);
            return std::min(mult * a, 999.0f) + 1000.0f * std::floor(std::min(std::max(add * a, 0.0f), 1.0f) * 100.0f + 0.5f);
        }
    return mult;
}

const formats::M3Layer* occlusion_layer(const formats::Model& m, int mi) {
    static const bool kOff = std::getenv("OMC_AO_LAYER_OLD") != nullptr || std::getenv("OMC_AO_LAYER") != nullptr;
    if (kOff || mi < 0 || std::size_t(mi) >= m.materials.size()) return nullptr;
    static const bool kChannelOld = std::getenv("OMC_AO_CHANNEL_OLD") != nullptr;
    const formats::M3Layer* found = nullptr;
    for (const formats::M3Layer& L : m.materials[std::size_t(mi)].layers) {
        if (L.usage == "AlphaMask2") return nullptr;
        if (L.usage == "AmbientOcclusion" && !L.raw_record.empty() && L.word40 <= 1 && (kChannelOld || L.word44 != 0)) found = &L;
    }
    return found;
}

const char* second_mask_usage(const formats::Model& m, int mi) { return occlusion_layer(m, mi) ? "AmbientOcclusion" : "AlphaMask2"; }

bool planar_map_old() {
    static const bool old = std::getenv("OMC_PLANAR_MAP_OLD") != nullptr;
    return old;
}

int glow_plane(const formats::M3Layer& L) {
    if (planar_map_old() || L.usage != "Emissive" || L.raw_record.empty() || L.anim.flipbook_rows > 0) return -1;
    switch (L.word40) {
        case 5: return 0;
        case 13: return 1;
        case 14: return 2;
        case 4: return 4;
        case 11: return 5;
        case 12: return 6;
        default: return -1;
    }
}

bool lacks_diffuse(const formats::M3Material& mat) {
    return std::none_of(mat.layers.begin(), mat.layers.end(), [](const formats::M3Layer& L) { return L.usage == "Diffuse"; });
}

bool black_base(const formats::Model& m, int mi, bool diffuse_gone) {
    static const bool kWhiteOld = std::getenv("OMC_UNSHADED_BASE_WHITE_OLD") != nullptr;
    static const bool kShadedBlack = std::getenv("OMC_SHADED_BASE_BLACK") != nullptr;
    if (mi < 0 || std::size_t(mi) >= m.materials.size()) return false;
    const formats::M3Material& mat = m.materials[std::size_t(mi)];
    if (formats::material_is_additive(mat)) return true;
    if (mat.blend_mode == formats::kBlendMod || mat.blend_mode == formats::kBlendMod2x || (!diffuse_gone && !lacks_diffuse(mat))) return false;
    const bool glows = std::any_of(mat.layers.begin(), mat.layers.end(), [](const formats::M3Layer& L) { return L.usage == "Emissive" || L.usage == "Emissive2"; });
    return glows && ((mat.flags & 0x10u) != 0 ? !kWhiteOld : kShadedBlack);
}

bool emis_op_old() {
    static const bool old = std::getenv("OMC_EMIS_OP_OLD") != nullptr;
    return old;
}

bool weighted_glow(const formats::M3Material& mat) {
    static const bool kOld = std::getenv("OMC_EMIS_ALPHA_OLD") != nullptr;
    static const bool kChannels = std::getenv("OMC_EMIS_CHANNEL_WEIGHT") != nullptr;
    if (mat.emis_op != 2) return false;
    for (const formats::M3Layer& L : mat.layers)
        if (L.usage == "Emissive") return !L.raw_record.empty() && ((L.word44 == 1 && !kOld) || (L.word44 >= 2 && L.word44 <= 5 && kChannels));
    return false;
}

bool has_second_glow(const formats::M3Material& mat) {
    if (emis_op_old()) return false;
    for (const formats::M3Layer& L : mat.layers)
        if (L.usage == "Emissive2") return !L.raw_record.empty();
    return false;
}

bool glow_on_surface(const formats::M3Material& mat) {
    if (emis_op_old() || !changes_surface(mat.emis_op)) return false;
    for (const formats::M3Layer& L : mat.layers)
        if (L.usage == "Emissive") return !L.raw_record.empty();
    return false;
}

bool zero_mask_hidden(const SceneInstance& inst, int mi) {
    static const bool kOld = std::getenv("OMC_ZERO_CUTOUT_MASK_OLD") != nullptr;
    if (kOld || !inst.model || mi < 0 || std::size_t(mi) >= inst.model->materials.size()) return false;
    const formats::M3Material& zm = inst.model->materials[std::size_t(mi)];
    if (zm.cutout_thresh == 0 || zm.blend_mode != formats::kBlendOpaque) return false;
    const formats::M3Layer* zl = formats::material_alpha_mask(zm);
    if (!zl || zl->raw_record.empty() || zl->anim.midtone_offset > 0.0f) return false;
    float b = zl->anim.bright_mult;
    if (zl->anim.bright_mult_flags != 0 && inst.seq >= 0)
        layer_field_now(inst, zl->anim.bright_mult_interp, zl->anim.bright_mult_flags, zl->anim.bright_mult_id, 1, &zl->anim.bright_mult, &b);
    return b <= 0.0f;
}

static float layer_colour_gain(const formats::Model& m, const formats::M3Layer& L, int seq, float time_ms, const ClipLayers* gl) {
    const formats::M3Layer::AnimRefs& a = L.anim;
    if (!a.color_moves || L.inline_rgba.size() < 4) return 1.0f;
    float now[4] = {a.color_first[0], a.color_first[1], a.color_first[2], a.color_first[3]};
    if (seq >= 0) animated_layer_field(m, std::uint32_t(seq), a.color_interp, a.color_flags, a.color_id, time_ms, 4, a.color_first, now, gl);
    const float peak = float(L.inline_rgba[0] + L.inline_rgba[1] + L.inline_rgba[2]) / 255.0f;
    return peak > 0.0f ? std::max(0.0f, now[0] + now[1] + now[2]) / peak : 0.0f;
}

void material_anim(const formats::Model& m, int mi, int seq, float time_ms, float out[4], const ClipLayers* gl) {
    out[0] = 0.0f; out[1] = 0.0f; out[2] = 1.0f; out[3] = 1.0f;
    if (mi < 0 || std::size_t(mi) >= m.materials.size()) return;
    static const bool kNoEmisSelect = std::getenv("OMC_NO_EMIS_SELECT") != nullptr;
    static const bool kNoEmisAdd = std::getenv("OMC_NO_EMIS_ADD") != nullptr;
    static const bool kNoBrightMult = std::getenv("OMC_NO_BRIGHTMULT") != nullptr;
    static const std::string kBrightTraceValue = std::getenv("OMC_BRIGHT_TRACE") ? std::getenv("OMC_BRIGHT_TRACE") : "";
    static const char* const kBrightTrace = std::getenv("OMC_BRIGHT_TRACE") ? kBrightTraceValue.c_str() : nullptr;
    const formats::M3Material& mat = m.materials[std::size_t(mi)];
    const uint32_t s = seq >= 0 ? uint32_t(seq) : UINT32_MAX;
    for (const formats::M3Layer& L : mat.layers) {
        const formats::M3Layer::AnimRefs& a = L.anim;
        if (L.usage == "Diffuse") {
            if (seq >= 0) {
                animated_layer_field(m, s, a.uv_offset_interp, a.uv_offset_flags, a.uv_offset_id, time_ms, 2, a.uv_offset, out, gl);
                animated_layer_field(m, s, a.bright_mult_interp, a.bright_mult_flags, a.bright_mult_id, time_ms, 1, &a.bright_mult, out + 3, gl);
            } else {
                out[0] = a.uv_offset[0]; out[1] = a.uv_offset[1]; out[3] = a.bright_mult;
            }
            if (diffuse_uv_centred(L)) {
                const float off[2] = {out[0], out[1]};
                float xf[3];
                material_uv_xform(m, mi, seq, time_ms, xf, gl);
                layer_uv_shift(xf, xf[2], off, out);
            }
            out[3] *= layer_colour_gain(m, L, seq, time_ms, gl);
        } else if (L.usage == "Emissive") {
            if (seq >= 0)
                animated_layer_field(m, s, a.bright_mult_interp, a.bright_mult_flags, a.bright_mult_id, time_ms, 1, &a.bright_mult, out + 2, gl);
            else
                out[2] = a.bright_mult;
            out[2] *= layer_colour_gain(m, L, seq, time_ms, gl);
            static const bool kEmisSquareOld = std::getenv("OMC_EMIS_SQUARE_OLD") != nullptr;
            if (kEmisSquareOld && !L.raw_record.empty() && L.word44 == 0) out[2] *= std::max(out[2] + a.midtone_offset, 0.0f);
            static const bool kTeamClampOld = std::getenv("OMC_EMIS_TEAM_CLAMP_AFTER_MULT") != nullptr;
            if ((kTeamClampOld || mat.emis_op != 4 || kNoEmisSelect) && !glow_on_surface(mat) && !formats::unshaded_add_emis2_const(mat))
                out[2] *= mat.emis_mult;
            static const bool kBrightStatic = std::getenv("OMC_EMIS_BRIGHTNESS_STATIC") != nullptr;
            if (!L.raw_record.empty()) {
                float br = a.brightness;
                if (!kBrightStatic && seq >= 0 && a.brightness_flags) animated_layer_field(m, s, a.brightness_interp, a.brightness_flags, a.brightness_id, time_ms, 1, &a.brightness, &br, gl);
                if (const char* bt = kBrightTrace; bt && mat.name == bt) {
                    static int nb = 0;
                    if (nb++ < 40) std::fprintf(stderr, "[emisbright] %s seq %d t %.0f brightness init %.3f null %.3f now %.3f flags %u | mult init %.3f null %.3f flags %u\n", mat.name.c_str(), seq, double(time_ms), double(a.brightness), double(a.brightness_null), double(br), unsigned(a.brightness_flags), double(a.bright_mult), double(a.bright_mult_null), unsigned(a.bright_mult_flags));
                }
                out[2] *= br;
            }
            static const bool kPosAdd = std::getenv("OMC_NO_EMIS_ADD_POS") == nullptr;
            static const bool kAddRgbOnlyOld = std::getenv("OMC_EMIS_ADD_SELECT_OLD") != nullptr;
            if (!L.raw_record.empty() && (L.word44 == 0 || !kAddRgbOnlyOld) && a.bright_mult > 0.0f && out[2] < 999.0f && !kNoEmisAdd &&
                (a.midtone_offset < 0.0f || (kPosAdd && a.midtone_offset > 0.0f))) {
                const float k = std::floor(std::max(-400.0f, std::min(100.0f, -a.midtone_offset / a.bright_mult * 100.0f)) + 0.5f);
                out[2] = std::max(out[2], 0.0f) + 1000.0f * k;
            }
        }
    }
    if (const char* bt = kBrightTrace; bt && mat.name == bt) {
        static int n = 0;
        if (n++ < 12)
            for (const formats::M3Layer& L : mat.layers)
                if (L.usage == "Diffuse") {
                    const float none = -777.0f;
                    float got = none;
                    if (seq >= 0) animated_layer_field(m, s, L.anim.bright_mult_interp, L.anim.bright_mult_flags, L.anim.bright_mult_id, time_ms, 1, &none, &got, gl);
                    std::fprintf(stderr, "[layeranim] %s seq %d t %.0f uv %.3f %.3f mult %.3f emissive gain %.3f (op %u, emisMult %.2f) | init mult %.3f flags %u id %08x track %d | uv flags %u\n",
                                 mat.name.c_str(), seq, double(time_ms), double(out[0]), double(out[1]), double(out[3]), double(out[2]), unsigned(mat.emis_op), double(mat.emis_mult),
                                 double(L.anim.bright_mult), unsigned(L.anim.bright_mult_flags), unsigned(L.anim.bright_mult_id), int(got != none), unsigned(L.anim.uv_offset_flags));
                }
    }
    if (kBrightTrace && (out[3] > 1.01f || out[2] > 1.01f))
        std::fprintf(stderr, "bright mat=%s diffuse=%.2f emissive=%.2f\n", mat.name.c_str(), out[3], out[2]);
    if (kNoBrightMult) { out[2] = 1.0f; out[3] = 1.0f; }
}

bool layer_uv_centred() {
    static const bool on = std::getenv("OMC_LAYER_UV_CENTRE_OLD") == nullptr;
    return on;
}

void layer_uv_shift(const float til[2], float angle, const float off[2], float out[2]) {
    const float x = 0.5f * til[0], y = 0.5f * til[1], c = std::cos(angle), s = std::sin(angle);
    out[0] = off[0] * til[0] + 0.5f - (c * x - s * y);
    out[1] = off[1] * til[1] + 0.5f - (s * x + c * y);
}

void layer_uv_place(const float til[2], float angle, const float off[2], float out[2]) {
    if (layer_uv_centred()) return layer_uv_shift(til, angle, off, out);
    out[0] = off[0];
    out[1] = off[1];
}

bool diffuse_uv_centred(const formats::M3Layer& L) {
    static const bool on = std::getenv("OMC_DIFFUSE_UV_CENTRE") != nullptr;
    return on && L.word40 != 5 && (L.word40 < 16 || L.word40 > 18);
}

std::uint32_t decal_rules(const formats::Model& m, int mi) {
    static const bool kOld = std::getenv("OMC_DECAL_PLAIN_OLD") != nullptr;
    if (kOld || mi < 0 || std::size_t(mi) >= m.materials.size()) return 0u;
    const formats::M3Material& mat = m.materials[std::size_t(mi)];
    for (const formats::M3Layer& L : mat.layers) {
        if (L.usage != "Decal") continue;
        static constexpr std::uint32_t kOps[] = {1u, 2u, 3u, 0u, 0u, 0u, 4u};
        const std::uint32_t op = mat.decal_op < 7u ? kOps[mat.decal_op] : 0u;
        return ((L.word40 == 0 ? 1u : 0u) | (op << 1)) << 18;
    }
    return 0u;
}

bool decal_changes(const formats::M3Layer& L) {
    static const bool kOld = std::getenv("OMC_DECAL_PLAIN_OLD") != nullptr;
    return !kOld && L.usage == "Decal" &&
           (L.word44 != 1 || L.anim.bright_mult != 1.0f || L.anim.midtone_offset != 0.0f || L.anim.brightness != 1.0f || (L.word36 & 0x10u) != 0);
}

void decal_bake(const formats::M3Layer& L, std::vector<std::uint8_t>& rgba) {
    for (std::size_t px = 0; px + 3 < rgba.size(); px += 4) {
        float c[4];
        for (int k = 0; k < 4; ++k) c[k] = float(rgba[px + std::size_t(k)]) / 255.0f;
        if (L.word44 == 0) c[3] = 1.0f;
        if (L.word44 >= 2 && L.word44 <= 5) c[0] = c[1] = c[2] = c[3] = c[L.word44 == 2 ? 3 : L.word44 - 3];
        c[3] *= L.anim.brightness;
        for (int k = 0; k < 4; ++k) {
            const float v = ((L.word36 & 0x10u) != 0 ? 1.0f - c[k] : c[k]) * L.anim.bright_mult + L.anim.midtone_offset;
            rgba[px + std::size_t(k)] = std::uint8_t(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
        }
    }
}

bool material_uv_xform(const formats::Model& m, int mi, int seq, float time_ms, float out[3], const ClipLayers* gl) {
    out[0] = 1.0f; out[1] = 1.0f; out[2] = 0.0f;
    if (mi < 0 || std::size_t(mi) >= m.materials.size()) return false;
    for (const formats::M3Layer& L : m.materials[std::size_t(mi)].layers) {
        if (L.usage != "Diffuse") continue;
        const formats::M3Layer::AnimRefs& a = L.anim;
        float til[2] = {a.uv_tiling[0], a.uv_tiling[1]};
        float ang[3] = {a.uv_angle[0], a.uv_angle[1], a.uv_angle[2]};
        if (seq >= 0) {
            animated_layer_field(m, uint32_t(seq), a.uv_tiling_interp, a.uv_tiling_flags, a.uv_tiling_id, time_ms, 2, a.uv_tiling, til, gl);
            animated_layer_field(m, uint32_t(seq), a.uv_angle_interp, a.uv_angle_flags, a.uv_angle_id, time_ms, 3, a.uv_angle, ang, gl);
        }
        if (std::isfinite(til[0]) && std::isfinite(til[1]) && (til[0] != 0.0f || til[1] != 0.0f)) { out[0] = til[0]; out[1] = til[1]; }
        if (std::isfinite(ang[2])) out[2] = ang[2];
        break;
    }
    return out[0] != 1.0f || out[1] != 1.0f || out[2] != 0.0f;
}

float cutout_threshold(const formats::M3Material& mm, const SceneInstance* inst) {
    const float t = float(mm.cutout_thresh) / 255.0f;
    static const bool kRaw = std::getenv("OMC_CUTOUT_RAW_ALPHA") != nullptr;
    if (kRaw) return t;
    const formats::M3Layer* diff = nullptr;
    const formats::M3Layer* mask = nullptr;
    for (const formats::M3Layer& ly : mm.layers) {
        if (ly.usage == "Diffuse") diff = &ly;
        else if (ly.usage == "AlphaMask") mask = &ly;
    }
    static const bool kOwnOnly = std::getenv("OMC_CUTOUT_DIFFUSE_ALPHA") != nullptr;
    if (!diff || !mask || mask->raw_record.empty() || mask->word44 < 2 || mask->word44 > 5 || mask->image_path.empty()) return t;
    if (kOwnOnly) {
        if (mask->word44 != 2 || mask->image_path.size() != diff->image_path.size()) return t;
        for (std::size_t i = 0; i < mask->image_path.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(mask->image_path[i])) != std::tolower(static_cast<unsigned char>(diff->image_path[i]))) return t;
    }
    float mul = mask->anim.bright_mult, add = mask->anim.midtone_offset;
    if (inst && inst->model && inst->seq >= 0) {
        const formats::M3Layer::AnimRefs& a = mask->anim;
        animated_layer_field(*inst->model, std::uint32_t(inst->seq), a.bright_mult_interp, a.bright_mult_flags, a.bright_mult_id, inst->time_ms, 1, &a.bright_mult, &mul, &inst->global_layers);
        animated_layer_field(*inst->model, std::uint32_t(inst->seq), a.midtone_interp, a.midtone_flags, a.midtone_id, inst->time_ms, 1, &a.midtone_offset, &add, &inst->global_layers);
    }
    if (mul <= 0.0f) return t;
    return std::min(1.0f, std::max(1.0f / 255.0f, (t - add) / mul));
}

bool material_cutout_without_team(const formats::M3Material& mm) {
    if (mm.cutout_thresh == 0 || mm.blend_mode != formats::kBlendOpaque) return false;
    const formats::M3Layer* diff = nullptr;
    for (const formats::M3Layer& ly : mm.layers)
        if (ly.usage == "Diffuse") { diff = &ly; break; }
    return diff && !diff->raw_record.empty() && diff->word44 == 0 && formats::material_alpha_mask(mm) != nullptr;
}

int cutout_mask_channel(const formats::M3Material& mm) {
    static const bool kOld = std::getenv("OMC_CUTOUT_DIFFUSE_ALPHA") != nullptr;
    if (kOld || mm.blend_mode != formats::kBlendOpaque || mm.cutout_thresh == 0) return 0;
    const formats::M3Layer* diff = nullptr;
    const formats::M3Layer* mask = nullptr;
    for (const formats::M3Layer& ly : mm.layers) {
        if (ly.usage == "Diffuse") diff = &ly;
        else if (ly.usage == "AlphaMask") mask = &ly;
    }
    if (!mask || mask->raw_record.empty() || mask->image_path.empty() || mask->word44 < 2 || mask->word44 > 5) return 0;
    bool same = diff && mask->word44 == 2 && mask->image_path.size() == diff->image_path.size();
    for (std::size_t i = 0; same && i < mask->image_path.size(); ++i)
        same = std::tolower(static_cast<unsigned char>(mask->image_path[i])) == std::tolower(static_cast<unsigned char>(diff->image_path[i]));
    static const bool kTrace = std::getenv("OMC_CUTOUT_TRACE") != nullptr;
    if (kTrace && !same) std::fprintf(stderr, "[cutmask] '%s' channel %d thresh %u mask '%s'\n", mm.name.c_str(), int(mask->word44) - 1, unsigned(mm.cutout_thresh), mask->image_path.c_str());
    return same ? 0 : int(mask->word44) - 1;
}

}
