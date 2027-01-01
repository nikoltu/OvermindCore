#include "material_trace.hpp"

#include <cstdint>
#include <cstdio>
#include <set>
#include <string>
#include <utility>

#include "omc/core/env_once.hpp"
#include "scene_internal.hpp"

namespace omc::render {

const char* material_trace() { return OMC_ENV_ONCE("OMC_MATERIAL_TRACE"); }

static const char* select_name(std::uint32_t code) {
    static const char* const kNames[6] = {"rgb", "rgba", "a", "r", "g", "b"};
    return code < 6 ? kNames[code] : "?";
}

static const char* operation_name(std::uint32_t code) {
    static const char* const kNames[7] = {"mod", "mod2x", "add", "lerp", "team-emissive-add", "team-diffuse-add", "add-no-alpha"};
    return code < 7 ? kNames[code] : "?";
}

static const char* mapping_name(std::uint32_t code) {
    static const char* const kNames[19] = {"uv0", "uv1", "reflect-cube", "reflect-sphere", "local-xy", "world-xy", "flipbook", "cube", "sphere", "uv2",
                                           "uv3", "local-yz", "local-xz", "world-yz", "world-xz", "screen", "tri-local", "tri-world", "tri-world-local-z"};
    return code < 19 ? kNames[code] : "?";
}

static const char* blend_name(std::uint32_t code) {
    static const char* const kNames[6] = {"opaque", "alpha", "add", "alpha-add", "mod", "mod2x"};
    return code < 6 ? kNames[code] : "?";
}

static bool file_gone(const formats::Model& m, int mi, const SceneMesh& mesh, std::size_t d, const formats::M3Layer& L) {
    static const char* const kSlots[11] = {"Diffuse", "Normal", "Emissive", "Specular", "AlphaMask", "EnvironmentVIO", "EnvironmentVIOMask", "Decal", "AmbientOcclusion", nullptr, "Emissive2"};
    for (int s = 0; s < 11; ++s) {
        const char* const usage = s == 9 ? second_mask_usage(m, mi) : kSlots[s];
        if (usage && L.usage == usage && mesh.layer_gone(d, s)) return true;
    }
    return false;
}

static void trace_layer(const formats::M3Layer& L, const formats::M3Material& mat, bool gone) {
    const formats::M3Layer::AnimRefs& a = L.anim;
    std::fprintf(stderr, "[material]   %s '%s' select %u %s", L.usage.c_str(), L.const_colour ? "(colour)" : L.image_path.c_str(), unsigned(L.word44), select_name(L.word44));
    if (L.usage == "Emissive") std::fprintf(stderr, " op %u %s", unsigned(mat.emis_op), operation_name(mat.emis_op));
    if (L.usage == "Emissive2") std::fprintf(stderr, " op %u %s", unsigned(mat.emis2_op), operation_name(mat.emis2_op));
    if (L.const_colour && L.inline_rgba.size() >= 4)
        std::fprintf(stderr, " colour %u %u %u %u", unsigned(L.inline_rgba[0]), unsigned(L.inline_rgba[1]), unsigned(L.inline_rgba[2]), unsigned(L.inline_rgba[3]));
    std::fprintf(stderr, " multiply %.3f%s add %.3f%s brightness %.3f%s", double(a.bright_mult), a.bright_mult_flags ? "~" : "", double(a.midtone_offset), a.midtone_flags ? "~" : "",
                 double(a.brightness), a.brightness_flags ? "~" : "");
    std::fprintf(stderr, " mapping %u %s offset %.3f %.3f%s tiling %.3f %.3f%s angle %.3f%s", unsigned(L.word40), mapping_name(L.word40), double(a.uv_offset[0]), double(a.uv_offset[1]),
                 a.uv_offset_flags ? "~" : "", double(a.uv_tiling[0]), double(a.uv_tiling[1]), a.uv_tiling_flags ? "~" : "", double(a.uv_angle[2]), a.uv_angle_flags ? "~" : "");
    std::uint32_t mode = 0;
    float exponent = 0.0f, bias = 0.0f, scale = 0.0f;
    if (formats::layer_fresnel(L, mode, exponent, bias, scale))
        std::fprintf(stderr, " fresnel %s exponent %.3f bias %.3f scale %.3f", mode == 2 ? "inverted" : "direct", double(exponent), double(bias), double(scale));
    else
        std::fprintf(stderr, " fresnel none");
    if (gone) std::fprintf(stderr, " FILE MISSING, counts as no layer");
    std::fprintf(stderr, " flags 0x%x%s%s\n", unsigned(L.word36), (L.word36 & 0x10u) ? " invert" : "", (L.word36 & 0x20u) ? " clamp" : "");
}

static void trace_row(const char* name, const float v[4]) { std::fprintf(stderr, " %s %.4f %.4f %.4f %.4f", name, double(v[0]), double(v[1]), double(v[2]), double(v[3])); }

void trace_material(const SceneInstance& inst, const SceneMesh& mesh, std::size_t d, const FxRecord& rec) {
    const char* part = material_trace();
    const formats::Model& m = *inst.model;
    if (!part || (std::string(part) != "*" && m.name.find(part) == std::string::npos)) return;
    const int mi = mesh.draws[d].material;
    if (mi < 0 || std::size_t(mi) >= m.materials.size() || material_hidden(m, mi) || !region_visible(m, inst.seq, inst.time_ms, d, glayers(inst))) return;
    static std::set<std::pair<std::string, int>> told;
    if (!told.insert({m.name + "#" + std::to_string(m.vertex_count), mi}).second) return;
    const formats::M3Material& mat = m.materials[std::size_t(mi)];
    std::fprintf(stderr, "[material] model '%s' material %d '%s' blend %u %s flags 0x%08x cutout %u specular %.2f x%.3f emissive x%.3f seq %d t %.0f opacity %.3f tint %.3f %.3f %.3f\n",
                 m.name.c_str(), mi, mat.name.c_str(), unsigned(mat.blend_mode), blend_name(mat.blend_mode), unsigned(mat.flags), unsigned(mat.cutout_thresh),
                 double(mat.specularity), double(mat.spec_mult), double(mat.emis_mult), inst.seq, double(inst.time_ms), double(inst.opacity), double(inst.tint[0]),
                 double(inst.tint[1]), double(inst.tint[2]));
    if (lacks_diffuse(mat) || mesh.layer_gone(d, 0)) std::fprintf(stderr, "[material]   no diffuse layer, base %s, %s\n", black_base(m, mi, mesh.layer_gone(d, 0)) ? "black" : "white", (mat.flags & 0x10u) != 0 ? "unshaded" : "shaded");
    for (const formats::M3Layer& L : mat.layers) trace_layer(L, mat, file_gone(m, mi, mesh, d, L));
    float anim[4];
    material_anim(m, mi, inst.seq, inst.time_ms, anim, &inst.global_layers);
    anim[3] = diffuse_layer_packed(m, mi, anim[3]);
    const float kind = float(int(rec.head[0] + 0.00002f));
    std::fprintf(stderr, "[material]   packed kind %.0f bits 0x%04x glow 0x%05x glow2 0x%03x", double(kind), unsigned((rec.head[0] - kind) * 16384.0f + 0.5f),
                 unsigned(rec.emis2_t[3] + 0.5f), unsigned(rec.emis2[3] + 0.5f));
    trace_row("anim", anim);
    trace_row("fresnel", rec.team_emissive);
    trace_row("map", rec.mask2_lv);
    trace_row("shift", rec.emis_uv);
    trace_row("second", rec.emis2);
    trace_row("clamp", rec.uv_clamp);
    trace_row("specular", rec.p0);
    trace_row("environment", rec.p1);
    std::fprintf(stderr, "\n");
}

}
