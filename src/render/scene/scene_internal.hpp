#pragma once

#include <cstring>

#include "omc/render/scene_renderer.hpp"

namespace omc::render {

inline std::uint32_t float_bits(float f) {
    std::uint32_t u = 0;
    std::memcpy(&u, &f, 4);
    return u;
}

inline Vec3 mul_point(const Mat4& m, const Vec3& p) {
    return {m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
            m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
            m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}

struct TonemapPC {
    float exposure;
    int32_t curve;
    int32_t keep_alpha;
    float white_point;
    float col_blend, col_contrast, col_hue, col_saturation, col_lightness;
    float bloom_threshold, bloom_gain, bloom_scale;
    int32_t hdr_operator;
    int32_t fog_on;
    int32_t pad_[2];
    float fog_from_ndc[16];
};

inline bool material_hidden(const formats::Model& m, int mi) {
    if (mi < 0 || std::size_t(mi) >= m.materials.size()) return false;
    static const char* kHide = std::getenv("OMC_HIDE_MATERIAL");
    if (!kHide) return false;
    const std::string& nm = m.materials[std::size_t(mi)].name;
    const std::string list = std::string(",") + kHide + ",";
    return list.find("," + nm + ",") != std::string::npos;
}

inline bool fog_in_scene() {
    static const bool on = std::getenv("OMC_FOG_IN_SCENE") != nullptr;
    return on;
}
bool invert4(const float* m, float* out);
static_assert(sizeof(TonemapPC) == 128 && offsetof(TonemapPC, fog_from_ndc) == 64, "tonemap.frag push-constant block");
constexpr std::size_t kMaxFrameLights = 64;
constexpr std::size_t kMaxLampShadows = 4;

struct GlobalsUBO {
    float viewProj[16];
    float lightVP[16];
    float shadowParams[4];
    float eyePos[4];
    float lightDir[4];
    float terrainExtent[4];
    float rigAmbient[4];
    float rigDir[3][4];
    float rigColor[3][4];
    float rigParams[4];
    float fogExtent[4];
    float lightPos[kMaxFrameLights][4];
    float lightCol[kMaxFrameLights][4];
    float lightMeta[4];
    float screen[4];
    float shadowExtra[4];
    float heightFog[4];
    float heightFogColor[4];
    float creepParams[4];
    float terrainColorize[4];
    float terrainColorize2[4];
    float keySpec[4];
    float lightSpot[kMaxFrameLights][4];
    float lightCone[kMaxFrameLights][4];
    float terrainHeight[8][4];
    float rigSpec[3][4];
    float lampVP[kMaxLampShadows][16];
    float lampLight[4];
    float lampMeta[4];
    std::uint32_t lampKinds[4];
    std::uint32_t lampShade[4];
};

std::vector<Mat4> instance_bones_world(const SceneInstance& inst, const std::vector<Mat4>& bw);
void instance_bones_world_into(const SceneInstance& inst, const std::vector<Mat4>& bw, std::vector<Mat4>& out);

inline bool color_sync_old() {
    static const bool old = std::getenv("OMC_SCENE_COLOR_SYNC_OLD") != nullptr;
    return old;
}

inline bool depth_sync_old() {
    static const bool old = std::getenv("OMC_SCENE_DEPTH_SYNC_OLD") != nullptr;
    return old;
}

struct ModelTexReq {
    std::string key, path;
    bool normal = false, tri = false, env = false;
};

std::vector<ModelTexReq> model_texture_reqs(const formats::Model& m, uint32_t max_dim, int top_off);
std::vector<std::string> model_texture_keys(const formats::Model& m, uint32_t max_dim, int top_off);
float diffuse_layer_packed(const formats::Model& m, int mi, float mult);

inline const ClipLayers* glayers(const SceneInstance& inst) {
    static const bool kOff = std::getenv("OMC_NO_GLOBAL_LAYER_EXTRAS") != nullptr;
    return kOff || inst.global_layers.empty() ? nullptr : &inst.global_layers;
}

inline bool changes_surface(std::uint32_t op) { return op == 0 || op == 1 || op == 3; }
const formats::M3Layer* occlusion_layer(const formats::Model& m, int mi);
const char* second_mask_usage(const formats::Model& m, int mi);
bool planar_map_old();
int glow_plane(const formats::M3Layer& L);
bool emis_op_old();
bool lacks_diffuse(const formats::M3Material& mat);
bool black_base(const formats::Model& m, int mi, bool diffuse_gone = false);
bool weighted_glow(const formats::M3Material& mat);
bool glow_on_surface(const formats::M3Material& mat);
bool has_second_glow(const formats::M3Material& mat);
bool zero_mask_hidden(const SceneInstance& inst, int mi);
void material_anim(const formats::Model& m, int mi, int seq, float time_ms, float out[4], const ClipLayers* gl = nullptr);
bool layer_uv_centred();
void layer_uv_shift(const float til[2], float angle, const float off[2], float out[2]);
void layer_uv_place(const float til[2], float angle, const float off[2], float out[2]);
bool diffuse_uv_centred(const formats::M3Layer& L);
std::uint32_t decal_rules(const formats::Model& m, int mi);
bool decal_changes(const formats::M3Layer& L);
void decal_bake(const formats::M3Layer& L, std::vector<std::uint8_t>& rgba);
bool material_uv_xform(const formats::Model& m, int mi, int seq, float time_ms, float out[3], const ClipLayers* gl = nullptr);
static constexpr float kTerrainBumpGain = 1.0f;
float cutout_threshold(const formats::M3Material& mm, const SceneInstance* inst = nullptr);
bool material_cutout_without_team(const formats::M3Material& mm);
int cutout_mask_channel(const formats::M3Material& mm);

struct FaceWorn;

struct BoneAsk {
    bool blending = false, second = false, billboarded = false, shareable = false;
    const ClipLayers *global = nullptr, *prev_layers = nullptr, *prev2_layers = nullptr;
    const LookAims* look = nullptr;
};

BoneAsk bone_ask(const SceneInstance& inst);

struct BoneWorlds {
    const std::vector<Mat4>*main = nullptr, *plain = nullptr, *reach = nullptr, *prev = nullptr, *prev2 = nullptr;
};

void skin_instance(const SceneInstance& inst, const Camera& cam, const BoneAsk& ask, const BoneWorlds& w, std::vector<Mat4>& bone_mats, const FaceWorn* face = nullptr);

inline bool bone_upload_old() {
    static const bool old = std::getenv("OMC_BONE_UPLOAD_OLD") != nullptr;
    return old || frame_pose_old();
}

}
